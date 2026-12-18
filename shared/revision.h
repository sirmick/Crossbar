#ifndef RTLPG_REVISION_H
#define RTLPG_REVISION_H
#include "controller.h"

/* Optional requests follow an ordinary UDP enrollment and ACK. The magic,
 * version and sequence have the M2 encoding. All integers here are big endian.
 * Names are case sensitive, NUL terminated and zero padded. */
#define RC_QUERY 6
#define RC_REVISION 7
/* An ordinary read-only publisher must never answer an Apply request. */
#define RC_APPLIED 10
#define RC_CONFIRM 11
#define RC_DEPLOY_QUERY 12
#define RC_MACHINE_LEN 32
#define RC_BUILD_LEN 32
struct rc_query {
	struct rc_datagram control;
	uint8_t machine[RC_MACHINE_LEN];
	uint8_t build[RC_BUILD_LEN];
	uint8_t revision[8];
};
struct rc_revision {
	struct rc_query offer;
	uint8_t length[2];
	uint8_t port[2];
	uint8_t digest[32]; /* SHA-256 over the entire bare RC1 file */
};
_Static_assert(sizeof(struct rc_query) == 124, "revision query size");
_Static_assert(sizeof(struct rc_revision) == 160, "revision answer size");
#endif
