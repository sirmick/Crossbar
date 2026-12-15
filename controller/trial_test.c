#define _POSIX_C_SOURCE 200809L
#include "trial.h"

#ifdef NDEBUG
#error assertions required
#endif
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static const uint8_t mac[6] = {2,0,0,0,0,1};
static const struct trial_peer peer = {1, 11}, other = {2, 11};
static const struct ledger_ticket a = {1, 4, {1,2,0,3}};
static const struct ledger_ticket b = {2, 4, {1,2,0,4}};
static const struct ledger_ticket fake = {1, 4, {1,2,0,4}};
static const struct trial_nonce n1 = {{1}}, n2 = {{2}}, n3 = {{3}};
static struct trial_observation o;
static struct ledger *l;
static struct trial *s;
static char path[64];
static int parent;

static struct trial_observation sample(void *context)
{
	assert(context == &o);
	return o;
}

/* Change the independent eligibility source during actual ledger I/O. */
enum injection { NORMAL, REVOKE, MOVE, EXPIRE, REPLACE, IO_ERROR };
static enum injection inject;
int __real_fsync(int fd);
int __wrap_fsync(int fd)
{
	enum injection action = inject;
	inject = NORMAL;
	switch (action) {
	case NORMAL: break;
	case REVOKE: o.eligible = 0; break;
	case MOVE: o.peer.path++; break;
	case EXPIRE: o.now_ms += 5000; break;
	case REPLACE: o.publication++; break;
	case IO_ERROR: errno = EIO; return -1;
	}
	return __real_fsync(fd);
}

static void setup(void)
{
	strcpy(path, "/tmp/rtlpg-trial-XXXXXX");
	assert(mkdtemp(path));
	parent = open(path, O_DIRECTORY|O_RDONLY);
	assert(parent >= 0);
	o = (struct trial_observation){100, 0, peer, 1, 31, 1};
	l = ledger_init(parent, mac, 0);
	assert(l);
	s = trial_start(l, sample, &o);
	assert(s);
}

static void restart(void)
{
	trial_stop(s);
	ledger_close(l);
	l = ledger_open(parent, mac);
	assert(l);
	s = trial_start(l, sample, &o);
	assert(s);
}

static void teardown(void)
{
	assert(inject == NORMAL);
	trial_stop(s);
	ledger_close(l);
	assert(!unlinkat(parent, "attempts/state", 0));
	assert(!unlinkat(parent, "attempts/pending", 0) || errno == ENOENT);
	assert(!unlinkat(parent, "attempts", AT_REMOVEDIR));
	assert(!close(parent));
	assert(!rmdir(path));
}

static void check(uint64_t high, uint64_t observed, size_t count)
{
	struct ledger_view v;
	assert(ledger_view(l, &v) == LEDGER_OK);
	assert(v.high == high && v.observed == observed && v.count == count);
}

static struct ledger_entry entry(size_t index)
{
	struct ledger_entry e;
	assert(ledger_get(l, index, &e) == LEDGER_OK);
	return e;
}

static void offer(void)
{
	assert(trial_offer(s, peer, 31, 1, &a, 0) == TRIAL_OFFER);
}

static void loss(void)
{
	setup();
	offer();
	assert(trial_offer(s, peer, 31, 2, &fake, 0) == TRIAL_NONE);
	assert(trial_applied(s, peer, &a) == TRIAL_NONE);
	assert(trial_ready(s, other, &a) == TRIAL_NONE);
	assert(trial_ready(s, peer, &fake) == TRIAL_NONE);
	check(0, 0, 0);
	assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
	assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
	assert(trial_result(s, peer, &a, LEDGER_VERIFIED) == TRIAL_NONE);
	assert(trial_applied(s, other, &a) == TRIAL_NONE);
	assert(trial_applied(s, peer, &fake) == TRIAL_NONE);
	assert(!entry(0).authorized);
	assert(trial_applied(s, peer, &a) == TRIAL_CONFIRM);
	assert(trial_ready(s, peer, &a) == TRIAL_NONE);
	assert(trial_applied(s, peer, &a) == TRIAL_CONFIRM);
	assert(trial_challenge(s, peer, n1) == TRIAL_NONE);
	restart();
	assert(trial_applied(s, peer, &a) == TRIAL_NONE);
	assert(trial_ready(s, peer, &a) == TRIAL_NONE);
	assert(trial_offer(s, peer, 31, 2, &a, 0) == TRIAL_NONE);
	check(1, 0, 1);
	assert(entry(0).authorized && !entry(0).evidence);

	o.revision = 2;
	o.publication++;
	assert(trial_offer(s, peer, 32, 3, &b, 0) == TRIAL_OFFER);
	assert(trial_ready(s, peer, &b) == TRIAL_GRANT);
	assert(trial_result(s, other, &a, LEDGER_VERIFIED) == TRIAL_NONE);
	assert(trial_result(s, peer, &fake, LEDGER_VERIFIED) == TRIAL_NONE);
	assert(trial_result(s, peer, &a, LEDGER_VERIFIED) == TRIAL_ACK);
	assert(trial_applied(s, peer, &b) == TRIAL_CONFIRM);
	assert(trial_result(s, peer, &b, LEDGER_UNKNOWN) == TRIAL_ACK);
	assert(trial_applied(s, peer, &b) == TRIAL_NONE);
	check(2, 0, 2);
	o.publication = 0;
	assert(trial_challenge(s, peer, n1) == TRIAL_CHALLENGE);
	assert(trial_status(s, peer, n2, &b, 2) == TRIAL_NONE);
	assert(trial_status(s, other, n1, &b, 2) == TRIAL_NONE);
	assert(trial_status(s, peer, n1, &b, 2) == TRIAL_RECORDED);
	assert(trial_status(s, peer, n1, NULL, 0) == TRIAL_NONE);
	assert(trial_result(s, peer, &a, LEDGER_VERIFIED) == TRIAL_ACK);
	assert(trial_result(s, peer, &a, LEDGER_FAULT) == TRIAL_ACK);
	restart();
	check(2, 2, 2);
	assert(entry(0).evidence == (LEDGER_VERIFIED | LEDGER_FAULT));
	assert(entry(1).evidence == (LEDGER_VERIFIED | LEDGER_UNKNOWN));
	assert(trial_challenge(s, peer, n2) == TRIAL_CHALLENGE);
	assert(trial_status(s, peer, n2, &fake, 1) == TRIAL_RECORDED);
	check(2, 0, 2);
	assert(trial_challenge(s, peer, n3) == TRIAL_CHALLENGE);
	assert(trial_status(s, peer, n3, NULL, 7) == TRIAL_RECORDED);
	check(7, 0, 2);
	teardown();
}

static void reconcile_older(void)
{
	setup();
	offer();
	assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
	assert(trial_applied(s, peer, &a) == TRIAL_CONFIRM);
	/* RESULT lost, newer publication invalidates live authorization. */
	o.revision = 2;
	o.publication++;
	assert(trial_offer(s, peer, 32, 2, &b, 1) == TRIAL_OFFER);
	assert(trial_ready(s, peer, &b) == TRIAL_GRANT);
	o.now_ms += 30000;
	assert(trial_challenge(s, peer, n1) == TRIAL_CHALLENGE);
	o.peer.binding++;
	assert(trial_status(s, peer, n1, &a, 1) == TRIAL_NONE);
	o.peer = peer;
	assert(trial_status(s, peer, n1, &a, 1) == TRIAL_NONE);
	check(2, 0, 2);
	assert(trial_challenge(s, peer, n2) == TRIAL_CHALLENGE);
	assert(trial_status(s, peer, n2, &a, 1) == TRIAL_RECORDED);
	restart();
	check(2, 1, 2);
	assert(entry(0).evidence == LEDGER_VERIFIED);
	assert(!entry(1).evidence && !entry(1).authorized);
	assert(trial_challenge(s, peer, n3) == TRIAL_CHALLENGE);
	assert(trial_status(s, peer, n3, NULL, 0) == TRIAL_RECORDED);
	check(2, 0, 2);
	teardown();
}

static void deadlines(void)
{
	setup();
	offer();
	o.now_ms += 14999;
	offer();
	o.now_ms++;
	assert(trial_offer(s, peer, 31, 1, &a, 0) == TRIAL_NONE);
	o.now_ms += 5000;
	assert(trial_ready(s, peer, &a) == TRIAL_NONE);
	check(0, 0, 0);
	assert(trial_offer(s, peer, 31, 1, &a, 0) == TRIAL_NONE);
	assert(trial_offer(s, peer, 31, 2, &fake, 0) == TRIAL_OFFER);
	assert(trial_ready(s, peer, &fake) == TRIAL_GRANT);
	o.now_ms += 4999;
	assert(trial_ready(s, peer, &fake) == TRIAL_GRANT);
	o.now_ms++;
	assert(trial_ready(s, peer, &fake) == TRIAL_NONE);
	o.now_ms += 24999;
	assert(trial_applied(s, peer, &fake) == TRIAL_CONFIRM);
	o.now_ms++;
	assert(trial_applied(s, peer, &fake) == TRIAL_NONE);
	assert(trial_challenge(s, peer, n1) == TRIAL_CHALLENGE);
	o.now_ms += 5000;
	assert(trial_status(s, peer, n1, &fake, 1) == TRIAL_NONE);
	o.now_ms = 75000;
	assert(trial_result(s, peer, &fake, LEDGER_VERIFIED) == TRIAL_NONE);
	o.checkin_ms = o.now_ms;
	assert(trial_result(s, peer, &fake, LEDGER_VERIFIED) == TRIAL_ACK);
	o.now_ms--;
	assert(trial_tick(s) == TRIAL_ERROR);
	o.now_ms++;
	assert(trial_challenge(s, peer, n2) == TRIAL_ERROR);
	teardown();

	setup();
	o.now_ms = o.checkin_ms = UINT64_MAX - 20000;
	offer();
	o.now_ms = UINT64_MAX;
	assert(trial_ready(s, peer, &a) == TRIAL_NONE);
	teardown();
}

static void invalidation(void)
{
	for (unsigned i = 0; i < 5; i++) {
		setup();
		offer();
		assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
		struct trial_observation old = o;
		switch (i) {
		case 0: o.eligible = 0; break;
		case 1: o.peer.binding++; break;
		case 2: o.peer.path++; break;
		case 3: o.publication++; break;
		case 4: o.revision++; break;
		}
		assert(trial_tick(s) == TRIAL_NONE);
		o = old;
		assert(trial_applied(s, peer, &a) == TRIAL_NONE);
		assert(trial_ready(s, peer, &a) == TRIAL_NONE);
		assert(!entry(0).authorized);
		teardown();
	}
	setup();
	offer();
	assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
	restart();
	assert(trial_ready(s, peer, &a) == TRIAL_NONE);
	assert(trial_applied(s, peer, &a) == TRIAL_NONE);
	assert(trial_result(s, peer, &a, LEDGER_ROLLED_BACK) == TRIAL_ACK);
	teardown();
}

static void during_sync(void)
{
	setup();
	o.revision = 2;
	inject = REPLACE;
	assert(trial_offer(s, peer, 31, 1, &b, 1) == TRIAL_NONE);
	check(1, 0, 0);
	teardown();
	for (enum injection i = REVOKE; i <= REPLACE; i++) {
		setup();
		offer();
		inject = i;
		assert(trial_ready(s, peer, &a) == TRIAL_NONE);
		check(1, 0, 1);
		o.eligible = 1;
		o.peer = peer;
		o.publication = 31;
		assert(trial_applied(s, peer, &a) == TRIAL_NONE);
		teardown();
	}
	setup();
	offer();
	assert(trial_ready(s, peer, &a) == TRIAL_GRANT);
	inject = REVOKE;
	assert(trial_applied(s, peer, &a) == TRIAL_NONE);
	assert(entry(0).authorized);
	o.eligible = 1;
	assert(trial_applied(s, peer, &a) == TRIAL_NONE);
	inject = MOVE;
	assert(trial_result(s, peer, &a, LEDGER_VERIFIED) == TRIAL_NONE);
	assert(entry(0).evidence == LEDGER_VERIFIED);
	teardown();

	setup();
	offer();
	inject = IO_ERROR;
	assert(trial_ready(s, peer, &a) == TRIAL_ERROR);
	assert(trial_ready(s, peer, &a) == TRIAL_ERROR);
	assert(trial_tick(s) == TRIAL_ERROR);
	teardown();
}

int main(void)
{
	loss();
	reconcile_older();
	deadlines();
	invalidation();
	during_sync();
	puts("trial tests passed");
	return 0;
}
