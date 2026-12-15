#include "trial.h"

#include <stdlib.h>
#include <string.h>

enum phase { IDLE, OFFERED, GRANTED, AUTHORIZED, PROBING, FAILED };
enum {
	CHECKIN_MS = 75000, FETCH_MS = 15000, READY_MS = 5000,
	UNDO_MS = 30000, LIVE_MS = 50000, STATUS_MS = 5000
};

struct trial {
	struct ledger *ledger;
	trial_sample sample;
	void *context;
	enum phase phase;
	struct trial_peer peer;
	uint64_t now, started, ready, granted;
	uint64_t publication, query_id, durable;
	struct ledger_ticket ticket;
	struct trial_nonce nonce;
};

void trial_cancel(struct trial *s)
{
	ledger_retire(s->ledger);
	if (s->phase != FAILED) s->phase = IDLE;
}

struct trial *trial_start(struct ledger *ledger, trial_sample sample, void *context)
{
	struct ledger_view v;
	if (!ledger || !sample || ledger_view(ledger, &v) != LEDGER_OK) return NULL;
	struct trial *s = calloc(1, sizeof *s);
	if (s) {
		s->ledger = ledger;
		s->sample = sample;
		s->context = context;
		trial_cancel(s);
	}
	return s;
}

void trial_stop(struct trial *s)
{
	if (s) trial_cancel(s);
	free(s);
}

static enum trial_action fail(struct trial *s)
{
	trial_cancel(s);
	s->phase = FAILED;
	return TRIAL_ERROR;
}

static int same_peer(struct trial_peer a, struct trial_peer b)
{
	return a.path == b.path && a.binding == b.binding;
}

static int valid(const struct ledger_ticket *t)
{
	return t && t->revision && t->length && t->length <= LEDGER_PUBLIC_MAX;
}

static int matches(const struct trial *s, const struct ledger_ticket *t)
{
	return valid(t) && t->revision == s->ticket.revision &&
	       t->length == s->ticket.length &&
	       !memcmp(t->bytes, s->ticket.bytes, t->length);
}

/* Unsigned elapsed intervals after checking the clock. Expire before
 * packet matching, including on the second sample after synchronous I/O. */
static int observe(struct trial *s, struct trial_observation *o)
{
	if (s->phase == FAILED) return 0;
	*o = s->sample(s->context);
	if (o->now_ms < s->now) {
		fail(s);
		return 0;
	}
	s->now = o->now_ms;
	if (!o->eligible || !o->peer.path || !o->peer.binding ||
	    o->checkin_ms > s->now || s->now - o->checkin_ms >= CHECKIN_MS) {
		trial_cancel(s);
		return 0;
	}
	if (s->phase == IDLE) return 1;
	uint64_t age = s->now - s->started;
	int expired;
	if (s->phase == PROBING) {
		expired = age >= STATUS_MS;
	} else {
		expired = age >= LIVE_MS || o->publication != s->publication ||
		          o->revision != s->ticket.revision;
		if (s->phase == OFFERED)
			expired |= age >= FETCH_MS + READY_MS;
		else
			expired |= s->now - s->granted >= UNDO_MS;
	}
	if (expired || !same_peer(s->peer, o->peer)) trial_cancel(s);
	return 1;
}

static enum trial_action silent(const struct trial *s)
{
	return s->phase == FAILED ? TRIAL_ERROR : TRIAL_NONE;
}

enum trial_action trial_tick(struct trial *s)
{
	struct trial_observation o;
	observe(s, &o);
	return silent(s);
}

enum trial_action trial_offer(struct trial *s, struct trial_peer peer,
                             uint64_t publication, uint64_t query_id,
                             const struct ledger_ticket *t, uint64_t durable)
{
	struct trial_observation o;
	struct ledger_view v;
	if (!observe(s, &o) || !same_peer(peer, o.peer) || !valid(t) ||
	    !publication || publication != o.publication || t->revision != o.revision)
		return silent(s);
	if (s->phase == OFFERED && query_id == s->query_id &&
	    s->now - s->started < FETCH_MS && durable == s->durable && matches(s, t))
		return TRIAL_OFFER;
	if (s->phase != IDLE || query_id <= s->query_id) return TRIAL_NONE;
	s->query_id = query_id;
	s->durable = durable;
	s->peer = peer;
	s->publication = publication;
	s->ticket.revision = t->revision;
	s->ticket.length = t->length;
	memcpy(s->ticket.bytes, t->bytes, t->length);
	s->started = s->now;
	if (ledger_raise_floor(s->ledger, durable) != LEDGER_OK ||
	    ledger_view(s->ledger, &v) != LEDGER_OK) return fail(s);
	if (v.count == LEDGER_CAPACITY || v.high >= t->revision) return TRIAL_NONE;
	s->phase = OFFERED;
	if (!observe(s, &o) || s->phase != OFFERED || s->now - s->started >= FETCH_MS) {
		trial_cancel(s);
		return silent(s);
	}
	return TRIAL_OFFER;
}

static int ready_window(const struct trial *s)
{
	return s->now - s->started < FETCH_MS + READY_MS && s->now - s->ready < READY_MS;
}

enum trial_action trial_ready(struct trial *s, struct trial_peer peer,
                             const struct ledger_ticket *t)
{
	struct trial_observation o;
	if (!observe(s, &o) || !same_peer(peer, o.peer) || !matches(s, t))
		return silent(s);
	if (s->phase == GRANTED) return ready_window(s) ? TRIAL_GRANT : TRIAL_NONE;
	if (s->phase != OFFERED) return TRIAL_NONE;
	s->ready = s->now;
	if (ledger_grant(s->ledger, &s->ticket) != LEDGER_OK) return fail(s);
	if (!observe(s, &o) || s->phase != OFFERED || !ready_window(s)) {
		trial_cancel(s);
		return silent(s);
	}
	s->phase = GRANTED;
	s->granted = s->now;
	return TRIAL_GRANT;
}

enum trial_action trial_applied(struct trial *s, struct trial_peer peer,
                               const struct ledger_ticket *t)
{
	struct trial_observation o;
	if (!observe(s, &o) || !same_peer(peer, o.peer) || !matches(s, t))
		return silent(s);
	if (s->phase == AUTHORIZED) return TRIAL_CONFIRM;
	if (s->phase != GRANTED) return TRIAL_NONE;
	if (ledger_authorize(s->ledger, &s->ticket) != LEDGER_OK) return fail(s);
	s->phase = AUTHORIZED;
	if (!observe(s, &o) || s->phase != AUTHORIZED) return silent(s);
	return TRIAL_CONFIRM;
}

enum trial_action trial_result(struct trial *s, struct trial_peer peer,
                              const struct ledger_ticket *t,
                              enum ledger_evidence outcome)
{
	struct trial_observation o;
	if (!observe(s, &o) || !same_peer(peer, o.peer)) return silent(s);
	int rc = ledger_result(s->ledger, t, outcome);
	if (rc == LEDGER_ERROR) return fail(s);
	if (rc != LEDGER_OK) return TRIAL_NONE;
	if ((s->phase == GRANTED || s->phase == AUTHORIZED) && matches(s, t))
		trial_cancel(s);
	if (!observe(s, &o) || !same_peer(peer, o.peer)) return silent(s);
	return TRIAL_ACK;
}

enum trial_action trial_challenge(struct trial *s, struct trial_peer peer,
                                 struct trial_nonce nonce)
{
	struct trial_observation o;
	if (!observe(s, &o) || !same_peer(peer, o.peer) || s->phase != IDLE)
		return silent(s);
	s->phase = PROBING;
	s->peer = peer;
	s->nonce = nonce;
	s->started = s->now;
	return TRIAL_CHALLENGE;
}

enum trial_action trial_status(struct trial *s, struct trial_peer peer,
                              struct trial_nonce echo,
                              const struct ledger_ticket *startup,
                              uint64_t durable)
{
	struct trial_observation o;
	if (!observe(s, &o) || !same_peer(peer, o.peer) || s->phase != PROBING ||
	    memcmp(echo.bytes, s->nonce.bytes, sizeof echo.bytes) ||
	    (startup && !valid(startup))) return silent(s);
	trial_cancel(s);
	if (ledger_status(s->ledger, startup, durable) != LEDGER_OK) return fail(s);
	return TRIAL_RECORDED;
}
