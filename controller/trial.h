#ifndef RTLPG_TRIAL_H
#define RTLPG_TRIAL_H

#include "ledger.h"

/* Opaque nonzero caller identities. Path includes transport, interface,
 * VLAN and both endpoints. Binding covers enrollment and eligibility
 * generation. Rotate it on interrupted eligibility, even between samples. */
struct trial_peer {
	uint64_t path, binding;
};

struct trial_observation {
	uint64_t now_ms, checkin_ms; /* monotonic, ordinary liveness only */
	struct trial_peer peer;
	int eligible; /* current registry, opt-in, successful checkin */
	uint64_t publication, revision; /* zero when activation unavailable */
};

/* Sample independently of the incoming packet. Never reenter the driver. */
typedef struct trial_observation (*trial_sample)(void *context);

struct trial;
enum trial_action {
	TRIAL_ERROR = -1, TRIAL_NONE, TRIAL_OFFER, TRIAL_GRANT,
	TRIAL_CONFIRM, TRIAL_ACK, TRIAL_CHALLENGE, TRIAL_RECORDED
};

/* Borrow one exclusive ledger. Starting or stopping drops live authority.
 * Compare actions explicitly. ERROR disables this instance. Hold external
 * writer exclusion through immediate send. Never queue a returned action. */
struct trial *trial_start(struct ledger *ledger, trial_sample sample, void *context);
void trial_stop(struct trial *s);
void trial_cancel(struct trial *s);
enum trial_action trial_tick(struct trial *s);

/* Offer only from a validated fresh QUERY. query_id is the caller's
 * increasing replay-filter serial, stable on duplicates within this run.
 * A duplicate may repeat the same offer within the original fetch window. */
enum trial_action trial_offer(struct trial *s, struct trial_peer peer,
                             uint64_t publication, uint64_t query_id,
                             const struct ledger_ticket *ticket, uint64_t durable);
enum trial_action trial_ready(struct trial *s, struct trial_peer peer,
                             const struct ledger_ticket *ticket);
enum trial_action trial_applied(struct trial *s, struct trial_peer peer,
                               const struct ledger_ticket *ticket);
enum trial_action trial_result(struct trial *s, struct trial_peer peer,
                              const struct ledger_ticket *ticket,
                              enum ledger_evidence outcome);

/* Caller generates a unique nonce across restarts. A future compact
 * adapter must first resolve validated evidence to an exact full ticket
 * in retained history. NULL represents a cleared managed association. */
struct trial_nonce { uint8_t bytes[16]; };
enum trial_action trial_challenge(struct trial *s, struct trial_peer peer,
                                 struct trial_nonce nonce);
enum trial_action trial_status(struct trial *s, struct trial_peer peer,
                              struct trial_nonce echo,
                              const struct ledger_ticket *startup,
                              uint64_t durable);
#endif
