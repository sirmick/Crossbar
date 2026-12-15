#ifndef RTLPG_DELIVERY_H
#define RTLPG_DELIVERY_H
#include "publication.h"

/* Single enrolled peer. A zero port disables all delivery work. */
struct delivery {
	const char *iface, *registry_path, *device;
	int registry, dir;
	uint16_t port;
	struct in_addr local, peer;
	const uint8_t *mac, *key, *identity;
	int provisioned;
	uint64_t expires, next_query, deadline;
	struct publication snapshot;
	struct tftp *service;
};

void delivery_checkin(struct delivery *d, struct in_addr peer, const uint8_t *identity,
                      int provisioned, uint64_t expires);
void delivery_query(struct delivery *d, int udp, const struct sockaddr_in *source,
                    const struct rc_query *query);
int delivery_prepare(struct delivery *d, struct pollfd slots[2]);
void delivery_step(struct delivery *d);
#endif
