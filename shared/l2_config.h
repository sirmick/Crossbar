#ifndef RTLPG_L2_CONFIG_H
#define RTLPG_L2_CONFIG_H
#include "revision.h"

/* M3EL isolated lab. Unicast RC_TYPE frames. Preserve M1 unchanged.
 * Reuse rc_query and rc_revision as payloads with reserved and port
 * zero. MAC names the switch. Only QUERY carries the enrollment key.
 * Match both Ethernet endpoints and the outstanding sequence throughout.
 * GET and DATA echo the offered revision. All integers big endian. */
#define RC_L2_GET 8
#define RC_L2_DATA 9
#define RC_L2_BLOCK 512
struct rc_l2_get {
	struct rc_datagram control;
	uint8_t revision[8];
	uint8_t block; /* zero based, 0 through 7 */
};
struct rc_l2_data {
	struct rc_l2_get header; /* kind RC_L2_DATA */
	uint8_t length[2];
	/* Followed by exactly min(512, offered length - block * 512)
	 * bytes. Never send an empty terminator. */
};
_Static_assert(sizeof(struct rc_l2_get) == 61, "L2 GET size");
_Static_assert(sizeof(struct rc_l2_data) == 63, "L2 DATA header size");
#endif
