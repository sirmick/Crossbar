#define _POSIX_C_SOURCE 200809L
#include "ledger.h"

#ifdef NDEBUG
#error assertions required
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fail_sync, fail_rename, short_write;
int __real_fsync(int);
int __real_renameat(int, const char *, int, const char *);
ssize_t __real_write(int, const void *, size_t);

int __wrap_fsync(int fd)
{
	if (fail_sync && !--fail_sync) {
		errno = EIO;
		return -1;
	}
	return __real_fsync(fd);
}

int __wrap_renameat(int from, const char *src, int to, const char *dst)
{
	if (fail_rename) {
		fail_rename = 0;
		errno = EIO;
		return -1;
	}
	return __real_renameat(from, src, to, dst);
}

ssize_t __wrap_write(int fd, const void *p, size_t n)
{
	if (short_write) {
		short_write = 0;
		return __real_write(fd, p, n/2);
	}
	return __real_write(fd, p, n);
}

static const uint8_t mac[6] = {2,0,0,0,0,1};
static int parent;
static char path[64];

static void setup(void)
{
	strcpy(path, "/tmp/rtlpg-ledger-XXXXXX");
	assert(mkdtemp(path));
	parent = open(path, O_DIRECTORY|O_RDONLY);
	assert(parent >= 0);
}

static void remove_if_present(const char *name)
{
	assert(!unlinkat(parent, name, 0) || errno == ENOENT);
}

static void teardown(void)
{
	remove_if_present("attempts/state");
	remove_if_present("attempts/next");
	remove_if_present("attempts/pending");
	assert(!unlinkat(parent, "attempts", AT_REMOVEDIR));
	assert(!close(parent));
	assert(!rmdir(path));
}

static struct ledger *restart(struct ledger *l)
{
	ledger_close(l);
	l = ledger_open(parent, mac);
	assert(l);
	return l;
}

static void check(struct ledger *l, size_t count, uint64_t high, uint64_t observed)
{
	struct ledger_view v;
	assert(ledger_view(l, &v) == LEDGER_OK);
	assert(v.count == count && v.high == high && v.observed == observed);
}

static void history(void)
{
	setup();
	struct ledger_ticket a = {6, LEDGER_PUBLIC_MAX, {1,0,2}};
	struct ledger_ticket b = {7, 3, {2,0,2}}, c = {8, 3, {2,0,3}};
	struct ledger_ticket mismatch = a;
	mismatch.bytes[LEDGER_PUBLIC_MAX-1] = 1;
	struct ledger_entry e;
	assert(!ledger_open(parent, mac));
	struct ledger *l = ledger_init(parent, mac, 5);
	assert(l && !ledger_open(parent, mac) && !ledger_init(parent, mac, 0));
	check(l, 0, 5, 0);
	assert(ledger_get(l, 0, &e) == LEDGER_DENIED);
	struct ledger_ticket bad = {0, 1, {1}};
	assert(ledger_grant(l, &bad) == LEDGER_DENIED);
	bad.revision = 5;
	assert(ledger_grant(l, &bad) == LEDGER_DENIED);
	bad.revision = 10;
	bad.length = 0;
	assert(ledger_grant(l, &bad) == LEDGER_DENIED);
	bad.length = LEDGER_PUBLIC_MAX + 1;
	assert(ledger_grant(l, &bad) == LEDGER_DENIED);
	assert(ledger_grant(l, &a) == LEDGER_OK);
	assert(ledger_grant(l, &a) == LEDGER_OK);
	assert(ledger_grant(l, &b) == LEDGER_DENIED);
	assert(ledger_status(l, NULL, 0) == LEDGER_DENIED);
	assert(ledger_grant(l, &mismatch) == LEDGER_DENIED);
	assert(ledger_authorize(l, &mismatch) == LEDGER_DENIED);
	assert(ledger_result(l, &a, LEDGER_VERIFIED) == LEDGER_DENIED);
	assert(ledger_authorize(l, &a) == LEDGER_OK);
	assert(ledger_authorize(l, &a) == LEDGER_OK);
	assert(ledger_grant(l, &a) == LEDGER_DENIED);
	l = restart(l);
	assert(ledger_authorize(l, &a) == LEDGER_DENIED);
	assert(ledger_grant(l, &a) == LEDGER_DENIED);
	assert(ledger_grant(l, &b) == LEDGER_OK);
	l = restart(l);
	assert(ledger_authorize(l, &b) == LEDGER_DENIED);
	assert(ledger_grant(l, &b) == LEDGER_DENIED);
	assert(ledger_result(l, &b, LEDGER_VERIFIED) == LEDGER_DENIED);
	assert(ledger_status(l, &a, 6) == LEDGER_OK);
	l = restart(l);
	check(l, 2, 7, 6);
	assert(ledger_status(l, &mismatch, 6) == LEDGER_OK);
	check(l, 2, 7, 0);
	assert(ledger_status(l, &b, 7) == LEDGER_OK);
	check(l, 2, 7, 0);
	assert(ledger_grant(l, &c) == LEDGER_OK);
	assert(ledger_result(l, &mismatch, LEDGER_VERIFIED) == LEDGER_DENIED);
	assert(ledger_result(l, &b, LEDGER_ROLLED_BACK) == LEDGER_OK);
	assert(ledger_authorize(l, &c) == LEDGER_OK);
	assert(ledger_result(l, &c, LEDGER_UNKNOWN) == LEDGER_OK);
	assert(ledger_authorize(l, &c) == LEDGER_DENIED);
	assert(ledger_status(l, &c, 8) == LEDGER_OK);
	assert(ledger_result(l, &a, LEDGER_VERIFIED) == LEDGER_OK);
	assert(ledger_result(l, &a, LEDGER_FAULT) == LEDGER_OK);
	assert(ledger_result(l, &a, LEDGER_FAULT) == LEDGER_OK);
	assert(ledger_result(l, &a, 3) == LEDGER_DENIED);
	l = restart(l);
	check(l, 3, 8, 8);
	assert(ledger_get(l, 0, &e) == LEDGER_OK);
	assert(e.authorized && e.evidence == (LEDGER_VERIFIED|LEDGER_FAULT));
	assert(e.ticket.length == a.length && !memcmp(e.ticket.bytes, a.bytes, a.length));
	assert(ledger_get(l, 1, &e) == LEDGER_OK);
	assert(!e.authorized && e.evidence == LEDGER_ROLLED_BACK);
	assert(ledger_get(l, 2, &e) == LEDGER_OK);
	assert(e.authorized && e.evidence == (LEDGER_UNKNOWN|LEDGER_VERIFIED));
	assert(ledger_raise_floor(l, UINT64_MAX-1) == LEDGER_OK);
	assert(ledger_raise_floor(l, 0) == LEDGER_OK);
	l = restart(l);
	check(l, 3, UINT64_MAX-1, 8);
	assert(ledger_status(l, NULL, 0) == LEDGER_OK);
	l = restart(l);
	check(l, 3, UINT64_MAX-1, 0);
	c.revision = UINT64_MAX-1;
	assert(ledger_grant(l, &c) == LEDGER_DENIED);
	c.revision++;
	assert(ledger_grant(l, &c) == LEDGER_OK);
	ledger_retire(l);
	assert(ledger_authorize(l, &c) == LEDGER_DENIED);
	l = restart(l);
	check(l, 4, UINT64_MAX, 0);
	assert(ledger_grant(l, &c) == LEDGER_DENIED);
	assert(ledger_grant(l, &a) == LEDGER_DENIED);
	ledger_close(l);
	teardown();
}

/* First evidence for the older ticket arrives after observing a newer one. */
static void late_result(void)
{
	setup();
	struct ledger_ticket a = {1, 1, {1}}, b = {2, 1, {2}};
	struct ledger_entry e;
	struct ledger *l = ledger_init(parent, mac, 0);
	assert(l);
	assert(ledger_grant(l, &a) == LEDGER_OK);
	assert(ledger_authorize(l, &a) == LEDGER_OK);
	l = restart(l);
	assert(ledger_grant(l, &b) == LEDGER_OK);
	assert(ledger_authorize(l, &b) == LEDGER_OK);
	ledger_retire(l);
	assert(ledger_status(l, &b, 2) == LEDGER_OK);
	assert(ledger_get(l, 0, &e) == LEDGER_OK && !e.evidence);
	assert(ledger_result(l, &a, LEDGER_VERIFIED) == LEDGER_OK);
	l = restart(l);
	check(l, 2, 2, 2);
	assert(ledger_get(l, 0, &e) == LEDGER_OK && e.evidence == LEDGER_VERIFIED);
	ledger_close(l);
	teardown();
}

static void capacity(void)
{
	setup();
	struct ledger *l = ledger_init(parent, mac, 0);
	assert(l);
	struct ledger_ticket first = {1, 1, {4}}, t = first;
	for (; t.revision <= LEDGER_CAPACITY; t.revision++) {
		assert(ledger_grant(l, &t) == LEDGER_OK);
		assert(ledger_authorize(l, &t) == LEDGER_OK);
		ledger_retire(l);
	}
	l = restart(l);
	assert(ledger_grant(l, &t) == LEDGER_DENIED);
	assert(ledger_result(l, &first, LEDGER_VERIFIED) == LEDGER_OK);
	l = restart(l);
	check(l, LEDGER_CAPACITY, LEDGER_CAPACITY, 0);
	struct ledger_entry e;
	assert(ledger_get(l, 0, &e) == LEDGER_OK && e.evidence == LEDGER_VERIFIED);
	assert(ledger_grant(l, &t) == LEDGER_DENIED);
	ledger_close(l);
	teardown();
}

static void failures(void)
{
	for (int i = 1; i <= 6; i++) {
		setup();
		struct ledger *l = ledger_init(parent, mac, 0);
		assert(l);
		struct ledger_ticket t = {1, 2, {1,2}};
		if (i <= 4) fail_sync = i;
		if (i == 5) fail_rename = 1;
		if (i == 6) short_write = 1;
		assert(ledger_grant(l, &t) == LEDGER_ERROR);
		assert(!fail_sync && !fail_rename && !short_write);
		assert(ledger_grant(l, &t) == LEDGER_ERROR);
		assert(ledger_authorize(l, &t) == LEDGER_ERROR);
		assert(ledger_result(l, &t, LEDGER_UNKNOWN) == LEDGER_ERROR);
		assert(ledger_status(l, NULL, 0) == LEDGER_ERROR);
		struct ledger_view v;
		assert(ledger_view(l, &v) == LEDGER_ERROR);
		ledger_close(l);
		if (i == 4) {
			/* Marker cleanup failed to sync after durable replacement. */
			l = ledger_open(parent, mac);
			assert(l);
			check(l, 1, 1, 0);
			assert(ledger_grant(l, &t) == LEDGER_DENIED);
			ledger_close(l);
		} else assert(!ledger_open(parent, mac));
		assert(!ledger_init(parent, mac, 0));
		teardown();
	}
}

static void decision_failures(void)
{
	struct ledger_ticket t = {1, 2, {1,2}};
	for (int stage = 0; stage < 3; stage++) {
		setup();
		struct ledger *l = ledger_init(parent, mac, 0);
		assert(l && ledger_grant(l, &t) == LEDGER_OK);
		if (stage) assert(ledger_authorize(l, &t) == LEDGER_OK);
		fail_sync = 3; /* replacement visible, directory sync uncertain */
		if (!stage) assert(ledger_authorize(l, &t) == LEDGER_ERROR);
		if (stage == 1) assert(ledger_result(l, &t, LEDGER_VERIFIED) == LEDGER_ERROR);
		if (stage == 2) {
			ledger_retire(l);
			assert(ledger_status(l, &t, 1) == LEDGER_ERROR);
		}
		assert(!fail_sync && ledger_authorize(l, &t) == LEDGER_ERROR);
		ledger_close(l);
		assert(!ledger_open(parent, mac));
		teardown();
	}
}

static void damaged(void)
{
	setup();
	struct ledger *l = ledger_init(parent, mac, 0);
	assert(l);
	ledger_close(l);
	assert(!ledger_open(parent, (uint8_t[6]){2,0,0,0,0,2}));
	int fd = openat(parent, "attempts/state", O_RDWR);
	assert(fd >= 0);
	assert(!fchmod(fd, 0644));
	assert(!ledger_open(parent, mac));
	assert(!fchmod(fd, 0600));
	off_t size = lseek(fd, 0, SEEK_END);
	assert(size > 0 && write(fd, "x", 1) == 1);
	assert(!ledger_open(parent, mac));
	assert(!ftruncate(fd, size));
	assert(pwrite(fd, "x", 1, 10) == 1);
	assert(!ledger_open(parent, mac));
	assert(!ftruncate(fd, size-1));
	assert(!close(fd));
	assert(!ledger_open(parent, mac));
	assert(!unlinkat(parent, "attempts/state", 0));
	assert(!ledger_open(parent, mac) && !ledger_init(parent, mac, 0));
	assert(!symlinkat("missing", parent, "attempts/state"));
	assert(!ledger_open(parent, mac));
	teardown();
}

int main(void)
{
	history();
	late_result();
	capacity();
	failures();
	decision_failures();
	damaged();
	puts("ledger tests passed");
	return 0;
}
