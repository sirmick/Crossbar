#define _POSIX_C_SOURCE 200809L
#include "ledger.h"
#include "sha256.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

/* Private experimental snapshot. Only octets, integers big endian. */
struct record {
	uint8_t revision[8], length[2], bytes[LEDGER_PUBLIC_MAX];
	uint8_t authorized, evidence;
};
struct snapshot {
	uint8_t magic[4], mac[6], high[8], observed[8], count;
	struct record entries[LEDGER_CAPACITY];
};
_Static_assert(sizeof(struct snapshot) == 27 + LEDGER_CAPACITY *
               (12 + LEDGER_PUBLIC_MAX), "unexpected padding");

struct ledger {
	int dir, failed, live; /* one-based volatile index, zero after restart */
	struct snapshot state;
};

static uint64_t number(const uint8_t *p, size_t n)
{
	uint64_t v = 0;
	while (n--) v = (v << 8) | *p++;
	return v;
}

static void put(uint8_t *p, size_t n, uint64_t v)
{
	while (n) {
		p[--n] = (uint8_t)v;
		v >>= 8;
	}
}

static int valid(const struct snapshot *s, const uint8_t mac[6])
{
	uint64_t previous = 0, observed = number(s->observed, 8);
	if (memcmp(s->magic, "LGR1", 4) || memcmp(s->mac, mac, 6) ||
	    s->count > LEDGER_CAPACITY) return 0;
	for (unsigned i = 0; i < s->count; i++) {
		const struct record *r = &s->entries[i];
		size_t n = number(r->length, 2);
		uint64_t rev = number(r->revision, 8);
		if (!n || n > LEDGER_PUBLIC_MAX || rev <= previous ||
		    r->authorized > 1 || r->evidence > 15 ||
		    ((r->evidence & LEDGER_VERIFIED) && !r->authorized)) return 0;
		if (rev == observed && (r->evidence & LEDGER_VERIFIED)) observed = 0;
		previous = rev;
	}
	return !observed && previous <= number(s->high, 8);
}

static int private_fd(int fd, int directory)
{
	struct stat st;
	return !fstat(fd, &st) && st.st_uid == geteuid() && !(st.st_mode & 077) &&
	       (directory ? S_ISDIR(st.st_mode) :
	        S_ISREG(st.st_mode) && st.st_nlink == 1);
}

static int absent(int dir, const char *name)
{
	struct stat st;
	return fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT;
}

static int load(struct ledger *l, const uint8_t mac[6])
{
	uint8_t digest[32], expected[32], extra;
	size_t n = sizeof l->state;
	int fd = openat(l->dir, "state", O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK);
	if (fd < 0) return 0;
	int ok = private_fd(fd, 0) &&
	         read(fd, &l->state, n) == (ssize_t)n &&
	         read(fd, digest, sizeof digest) == sizeof digest &&
	         read(fd, &extra, 1) == 0;
	if (close(fd) || !ok) return 0;
	sha256(&l->state, n, expected);
	return !memcmp(expected, digest, sizeof digest) && valid(&l->state, mac);
}

/* Persist the interlock before changing state. A cut may cost availability,
 * but neither side of an ambiguous rename is automatically trusted. */
static int commit(struct ledger *l)
{
	uint8_t digest[32];
	size_t n = sizeof l->state;
	int flags = O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC;
	int dir = l->dir;
	l->failed = 1;
	int fd = openat(dir, "pending", flags, 0600);
	if (fd < 0 || close(fd) || fsync(dir)) return LEDGER_ERROR;
	fd = openat(dir, "next", flags, 0600);
	if (fd < 0) return LEDGER_ERROR;
	sha256(&l->state, n, digest);
	int ok = write(fd, &l->state, n) == (ssize_t)n &&
	         write(fd, digest, sizeof digest) == sizeof digest && !fsync(fd);
	if (close(fd) || !ok || renameat(dir, "next", dir, "state") ||
	    fsync(dir) || unlinkat(dir, "pending", 0) || fsync(dir))
		return LEDGER_ERROR;
	l->failed = 0;
	return LEDGER_OK;
}

void ledger_close(struct ledger *l)
{
	if (l) {
		close(l->dir);
		free(l);
	}
}

static struct ledger *acquire(int parent, const uint8_t mac[6], int init,
                              uint64_t floor)
{
	if (!mac || !private_fd(parent, 1)) return NULL;
	struct ledger *l = calloc(1, sizeof *l);
	if (!l) return NULL;
	l->dir = -1;
	if (init && (mkdirat(parent, "attempts", 0700) || fsync(parent))) goto fail;
	l->dir = openat(parent, "attempts", O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
	if (l->dir < 0 || !private_fd(l->dir, 1) || flock(l->dir, LOCK_EX|LOCK_NB) ||
	    !absent(l->dir, "pending") || !absent(l->dir, "next")) goto fail;
	if (init) {
		memcpy(l->state.magic, "LGR1", 4);
		memcpy(l->state.mac, mac, 6);
		put(l->state.high, 8, floor);
		if (commit(l) != LEDGER_OK) goto fail;
	} else if (!load(l, mac)) goto fail;
	return l;
fail:
	ledger_close(l);
	return NULL;
}

struct ledger *ledger_open(int parent, const uint8_t mac[6])
{
	return acquire(parent, mac, 0, 0);
}

struct ledger *ledger_init(int parent, const uint8_t mac[6], uint64_t floor)
{
	return acquire(parent, mac, 1, floor);
}

int ledger_view(const struct ledger *l, struct ledger_view *out)
{
	if (l->failed) return LEDGER_ERROR;
	out->high = number(l->state.high, 8);
	out->observed = number(l->state.observed, 8);
	out->count = l->state.count;
	return LEDGER_OK;
}

int ledger_get(const struct ledger *l, size_t index, struct ledger_entry *out)
{
	if (l->failed) return LEDGER_ERROR;
	if (index >= l->state.count) return LEDGER_DENIED;
	const struct record *r = &l->state.entries[index];
	out->ticket.revision = number(r->revision, 8);
	out->ticket.length = number(r->length, 2);
	memcpy(out->ticket.bytes, r->bytes, sizeof r->bytes);
	out->authorized = r->authorized;
	out->evidence = r->evidence;
	return LEDGER_OK;
}

static int ticket_valid(const struct ledger_ticket *t)
{
	return t && t->revision && t->length && t->length <= LEDGER_PUBLIC_MAX;
}

static struct record *find(struct ledger *l, const struct ledger_ticket *t)
{
	if (!ticket_valid(t)) return NULL;
	for (unsigned i = 0; i < l->state.count; i++) {
		struct record *r = &l->state.entries[i];
		if (number(r->revision, 8) == t->revision &&
		    number(r->length, 2) == t->length &&
		    !memcmp(r->bytes, t->bytes, t->length)) return r;
	}
	return NULL;
}

void ledger_retire(struct ledger *l)
{
	l->live = 0;
}

static struct record *live(struct ledger *l)
{
	return l->live ? &l->state.entries[l->live - 1] : NULL;
}

int ledger_raise_floor(struct ledger *l, uint64_t known_durable)
{
	if (l->failed) return LEDGER_ERROR;
	if (l->live) return LEDGER_DENIED;
	if (known_durable <= number(l->state.high, 8)) return LEDGER_OK;
	put(l->state.high, 8, known_durable);
	return commit(l);
}

int ledger_grant(struct ledger *l, const struct ledger_ticket *t)
{
	struct snapshot *s = &l->state;
	if (l->failed) return LEDGER_ERROR;
	if (!ticket_valid(t)) return LEDGER_DENIED;
	if (l->live)
		return live(l) == find(l, t) && !live(l)->authorized ?
		       LEDGER_OK : LEDGER_DENIED;
	if (s->count == LEDGER_CAPACITY || t->revision <= number(s->high, 8))
		return LEDGER_DENIED;
	struct record *r = &s->entries[s->count++];
	put(s->high, 8, t->revision);
	put(r->revision, 8, t->revision);
	put(r->length, 2, t->length);
	memcpy(r->bytes, t->bytes, t->length);
	l->live = s->count;
	return commit(l);
}

int ledger_authorize(struct ledger *l, const struct ledger_ticket *t)
{
	if (l->failed) return LEDGER_ERROR;
	struct record *r = live(l);
	if (!r || r != find(l, t)) return LEDGER_DENIED;
	if (r->authorized) return LEDGER_OK;
	r->authorized = 1;
	return commit(l);
}

int ledger_result(struct ledger *l, const struct ledger_ticket *t,
                  enum ledger_evidence outcome)
{
	if (l->failed) return LEDGER_ERROR;
	struct record *r = find(l, t);
	if (!r || (outcome == LEDGER_VERIFIED && !r->authorized) ||
	    (outcome != LEDGER_VERIFIED && outcome != LEDGER_ROLLED_BACK &&
	     outcome != LEDGER_UNKNOWN && outcome != LEDGER_FAULT))
		return LEDGER_DENIED;
	if (r == live(l)) ledger_retire(l);
	if (r->evidence & outcome) return LEDGER_OK;
	r->evidence |= outcome;
	return commit(l);
}

int ledger_status(struct ledger *l, const struct ledger_ticket *startup,
                  uint64_t known_durable)
{
	if (l->failed) return LEDGER_ERROR;
	if (l->live || (startup && !ticket_valid(startup))) return LEDGER_DENIED;
	struct record *r = find(l, startup);
	struct snapshot *s = &l->state;
	uint64_t observed = 0;
	if (startup && startup->revision > known_durable)
		known_durable = startup->revision;
	if (r && r->authorized) {
		r->evidence |= LEDGER_VERIFIED;
		observed = startup->revision;
	}
	if (observed == number(s->observed, 8) && known_durable <= number(s->high, 8))
		return LEDGER_OK;
	if (known_durable > number(s->high, 8)) put(s->high, 8, known_durable);
	put(s->observed, 8, observed);
	return commit(l);
}
