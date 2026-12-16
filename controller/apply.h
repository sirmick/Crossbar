#ifndef RTLPG_APPLY_H
#define RTLPG_APPLY_H
#include <stdbool.h>
#include "publication.h"

enum apply_path { APPLY_OFFLINE, APPLY_L2, APPLY_IP };
enum apply_status {
	APPLY_IDLE, APPLY_PENDING, APPLY_CONFIRMING,
	APPLY_EXPIRED, APPLY_FAILED, APPLY_UNCERTAIN, APPLY_FAULT,
	APPLY_RAM, APPLY_PERSISTED
};

/* One zero-initialized object per enrollment, owned by the event loop.
 * Restore logical state (including id) and call apply_interrupt on restart.
 * No raw struct disk format. confirmed is historical evidence, never a
 * claim about current startup. revision zero means no snapshot yet. */
struct apply {
	struct publication desired, confirmed;
	uint64_t id, attempted_revision, deadline_ms;
	enum apply_path path;
	enum apply_status status;
};

/* Supply publication_load output for this enrollment. Refresh only when
 * settled. An external replacement/revocation must interrupt a live trial. */
bool apply_publish(struct apply *a, const struct publication *p);

/* Sole operator entry point. Pass the selected revision and an eligible
 * path only for a compatible, online, opted-in, idle and fault-free peer.
 * Otherwise pass APPLY_OFFLINE, even if an old response claimed success.
 * After expiry require fresh inspection of trial settlement before retry.
 * After uncertainty also inspect startup. A timeout cannot prove undo.
 * Checkpoint before sending. Zero means don't send. Times are monotonic ms. */
uint64_t apply_start(struct apply *a, uint64_t revision, enum apply_path path,
                     uint64_t now, bool inspected);
void apply_tick(struct apply *a, uint64_t now);
/* Also on reboot, lost eligibility or peer change. Fault requires recovery. */
void apply_interrupt(struct apply *a);

/* Only a fresh post-apply path response qualifies. True authorizes sending
 * confirmation once. Never feed heartbeats here. */
bool apply_response(struct apply *a, uint64_t id, enum apply_path path, uint64_t now);
/* Final evidence for this attempt. FAILED requires known rejection/undo,
 * FAULT failed undo, RAM confirmed without save, PERSISTED verified readback,
 * UNCERTAIN ambiguous outcome. Returns true only for an accepted result. */
bool apply_result(struct apply *a, uint64_t id, enum apply_path path,
                  uint64_t now, enum apply_status result);
#endif
