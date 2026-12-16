#ifndef RTLPG_DELIVERY_H
#define RTLPG_DELIVERY_H
#include "publication.h"
#include "../shared/l2_config.h"

/* Single enrolled peer. L2 and a nonzero TFTP port are mutually exclusive. */
struct delivery {
	const char *iface, *registry_path, *device;
	int registry, dir;
	uint16_t port;
	struct in_addr local, peer;
	const uint8_t *mac, *key, *identity;
	int provisioned, l2;
	struct rc_l2_get expected;
	unsigned repeats;
	uint64_t expires, next_query, deadline;
	struct publication snapshot;
	struct tftp *service;
};

struct l2_block {
	struct rc_l2_data header;
	uint8_t bytes[RC_L2_BLOCK];
};
union l2_reply {
	struct rc_revision revision;
	struct l2_block data;
};
size_t delivery_l2(struct delivery *d, const void *payload, size_t length,
                   union l2_reply *reply);
void delivery_checkin(struct delivery *d, struct in_addr peer, const uint8_t *identity,
                      int provisioned, uint64_t expires);
void delivery_query(struct delivery *d, int udp, const struct sockaddr_in *source,
                    const struct rc_query *query);
int delivery_prepare(struct delivery *d, struct pollfd slots[2]);
void delivery_step(struct delivery *d);
#endif
