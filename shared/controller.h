#ifndef RTLPG_CONTROLLER_H
#define RTLPG_CONTROLLER_H
#include <stdint.h>

/* Local experimental EtherType. Byte arrays only, including the sequence
 * number, so SDCC and big-endian Linux agree without packed casts. */
#define RC_TYPE 0x88b5
#define RC_VERSION 1
#define RC_KEY 32
enum { RC_DISCOVER = 1, RC_OFFER, RC_REGISTER, RC_HEARTBEAT, RC_ACK };
struct rc_packet {
	uint8_t magic[4], version, kind, seq[2];
	uint8_t key[RC_KEY]; /* lowercase hex, zero for DISCOVER and ACK */
	uint8_t reserved[6];
};
_Static_assert(sizeof(struct rc_packet) == 46, "Ethernet payload size");
#define RC_VALID(p) ((p)->magic[0]=='R' && (p)->magic[1]=='T' && \
	(p)->magic[2]=='L' && (p)->magic[3]=='C' && (p)->version==RC_VERSION)
#endif
