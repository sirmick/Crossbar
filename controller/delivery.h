#ifndef RTLPG_DELIVERY_H
#define RTLPG_DELIVERY_H
#include "publication.h"
#include "../shared/l2_config.h"

#if defined(SIM_L2_RAM) || defined(MANAGED_APPLY)
#define WITH_L2_APPLY
#endif
#if defined(SIM_ROUTED_RAM) || defined(MANAGED_APPLY)
#define WITH_ROUTED_APPLY
#endif
#if defined(WITH_L2_APPLY) || defined(WITH_ROUTED_APPLY)
#define WITH_APPLY
#include "apply.h"
#endif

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
#ifdef WITH_APPLY
	struct apply trial;
#ifdef WITH_ROUTED_APPLY
	bool transferred;
#endif
#endif
};

struct l2_block {
	struct rc_l2_data header;
	uint8_t bytes[RC_L2_BLOCK];
};
union l2_reply {
	struct rc_revision revision;
	struct l2_block data;
#ifdef WITH_L2_APPLY
	struct rc_l2_get confirm;
#endif
};
#ifdef WITH_APPLY
#ifdef WITH_ROUTED_APPLY
void delivery_applied(struct delivery *d, int udp, const struct sockaddr_in *source,
                      const void *payload, bool transfer_ready);
#endif
#ifdef MANAGED_APPLY
bool delivery_arm_revision(struct delivery *d, uint64_t revision, bool inspected);
#else
bool delivery_arm(struct delivery *d);
#endif
bool delivery_m1_reply(struct delivery *d, const struct rc_packet *p, bool throttled);
void delivery_send_failed(struct delivery *d);
#endif
size_t delivery_l2(struct delivery *d, const void *payload, size_t length,
                   union l2_reply *reply);
void delivery_checkin(struct delivery *d, struct in_addr peer, const uint8_t *identity,
                      int provisioned, uint64_t expires);
void delivery_query(struct delivery *d, int udp, const struct sockaddr_in *source,
                    const struct rc_query *query);
int delivery_prepare(struct delivery *d, struct pollfd slots[2]);
void delivery_step(struct delivery *d);
#endif
