#ifndef RTLPG_LEDGER_H
#define RTLPG_LEDGER_H

#include <stddef.h>
#include <stdint.h>

#define LEDGER_CAPACITY 32
#define LEDGER_PUBLIC_MAX 256

/* Caller supplies canonical public identity including enrollment generation,
 * challenge, path and complete target. Never pass a request or a key. */
struct ledger_ticket {
	uint64_t revision;
	size_t length;
	uint8_t bytes[LEDGER_PUBLIC_MAX];
};

enum ledger_evidence {
	LEDGER_VERIFIED = 1,
	LEDGER_ROLLED_BACK = 2,
	LEDGER_UNKNOWN = 4,
	LEDGER_FAULT = 8
};

struct ledger_entry {
	struct ledger_ticket ticket;
	int authorized;
	unsigned evidence; /* cumulative, VERIFIED is never revoked */
};

struct ledger;
enum ledger_rc { LEDGER_ERROR = -1, LEDGER_DENIED = 0, LEDGER_OK = 1 };

/* Trusted private persistent parent fd for one MAC across all enrollments.
 * Initialize exactly once after establishing a trusted upper bound. Never
 * call init as fallback on open failure. Both return NULL on failure.
 * Exclusive, single-threaded handle. Close on ERROR and reconcile storage. */
struct ledger *ledger_init(int parent, const uint8_t mac[6], uint64_t floor);
struct ledger *ledger_open(int parent, const uint8_t mac[6]);
void ledger_close(struct ledger *l);

struct ledger_view {
	uint64_t high;     /* maximum consumed revision or trusted floor */
	uint64_t observed; /* last STATUS match, zero if unmanaged/unknown */
	size_t count;
};
int ledger_view(const struct ledger *l, struct ledger_view *out);
int ledger_get(const struct ledger *l, size_t index, struct ledger_entry *out);

/* Caller serializes eligibility, phase, publication and expiry. Retire on
 * any invalidation. Only OK permits the corresponding reply. */
void ledger_retire(struct ledger *l);
/* At idle, persist the eligible QUERY's known durable revision before
 * considering an offer. Does not change the STATUS observation. */
int ledger_raise_floor(struct ledger *l, uint64_t known_durable);
int ledger_grant(struct ledger *l, const struct ledger_ticket *t);
int ledger_authorize(struct ledger *l, const struct ledger_ticket *t);
int ledger_result(struct ledger *l, const struct ledger_ticket *t,
                  enum ledger_evidence outcome);
/* Only after a fresh eligible STATUS at idle. NULL clears observation.
 * Consume any known durable revision even without an authorized match. */
int ledger_status(struct ledger *l, const struct ledger_ticket *startup,
                  uint64_t known_durable);
#endif
