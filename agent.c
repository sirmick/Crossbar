/* One outstanding request. The controller task owns retry timing, while
 * only the uIP poll callback can write a UDP packet into uip_buf. */
#include <stdint.h>
#include "rtl837x_common.h"
#include "uip/uip.h"
#include "om_gen.h"
#include "agent.h"
#include "shared/dhcp_option.h"

#define RUN cfg_run.controller
#define CAND cfg_cand.controller
static __xdata struct rc_endpoint hint;
static __xdata struct uip_udp_conn * __xdata conn;
static __xdata uint8_t queued;

extern __xdata struct uip_eth_addr uip_ethaddr;
extern __xdata struct dhcp_state dhcp_state;
static __xdata struct cfg_controller offer;
static __xdata uint8_t ttl, due, alive, waiting;
static __xdata uint16_t sequence, acks;
static __xdata uint8_t zero_mac[6];

static uint8_t key_valid(const __xdata uint8_t *key)
{
	for (uint8_t i = 0; i < RC_KEY; i++)
		if (!((key[i] >= '0' && key[i] <= '9') || (key[i] >= 'a' && key[i] <= 'f')))
			return 0;
	return 1;
}

static void clear_offer(void)
{
	ttl = 0;
	memset(&offer, 0, sizeof(offer));
}

/* OM copies running config in chunks before calling the apply hook.
 * Never combine a new key with the previous transport during that walk. */
static uint8_t changing(void)
{
	if (om_apply_st == E_CFGAPPLY_RUNNING || om_apply_st == E_CFGAPPLY_UNDO)
		return 1;
	return 0;
}

static void disconnect(void)
{
	if (conn)
		uip_udp_remove(conn);
	conn = NULL;
	queued = waiting = 0;
}

void controller_hint(const __xdata uint8_t *data, uint8_t len) __banked
{
	if (!rc_option_decode(data, len, &hint))
		hint.port = 0;
	/* Renewals may change the next discovery, never a pending offer
	 * or an applied owner. */
	if (!RUN.passkey[0] && !ttl) {
		if (conn && hint.port && conn->rport == HTONS(hint.port) &&
		    !memcmp(conn->ripaddr, hint.ip, 4))
			return;
		if (!conn && !hint.port)
			return;
		disconnect();
		if (due > 3)
			due = 3;
	}
}

void controller_init(void) __banked
{
	conn = NULL;
	hint.port = queued = 0;
	memset(zero_mac, 0, 6);
	clear_offer();
	sequence = acks = 0;
	alive = waiting = 0;
	due = 3;
}

uint8_t om_check_controller(uint8_t idx) __banked
{
	(void)idx;
	uint8_t peer = memcmp(CAND.peer, zero_mac, 6) != 0;
	uint8_t udp = memcmp(CAND.address, zero_mac, 4) != 0;
	if (!CAND.passkey[0]) {
		if (!peer && !udp)
			return OM_OK;
	} else if (key_valid((__xdata uint8_t *)CAND.passkey) &&
		   (udp ? CAND.port && rc_ip_valid(CAND.address) && (!peer || (CAND.peer[0] & 3) == 2)
		        : peer && !(CAND.peer[0] & 1)))
		return OM_OK;
	om_fail(OM_E_CTRL_PAIR);
	return OM_ERR;
}

uint8_t om_apply_controller(uint8_t idx) __banked
{
	(void)idx;
	disconnect();
	clear_offer();
	alive = acks = 0;
	due = 3;
	return OM_OK;
}

static uint8_t wrong_state(void)
{
	om_fail(OM_E_CTRL_STATE);
	return OM_ERR;
}

uint8_t om_do_controller_accept(uint8_t idx) __banked
{
	(void)idx;
	if (!ttl || RUN.passkey[0])
		return wrong_state();
	if (om_stage_controller())
		return OM_ERR;
	memcpy(&cfg_cand.controller, &offer, sizeof(offer));
	clear_offer();
	due = 10;
	return OM_OK;
}

uint8_t om_do_controller_reject(uint8_t idx) __banked
{
	(void)idx;
	if (!ttl)
		return wrong_state();
	clear_offer();
	due = 60;
	return OM_OK;
}

uint8_t om_do_controller_release(uint8_t idx) __banked
{
	(void)idx;
	if (!RUN.passkey[0])
		return wrong_state();
	if (om_stage_controller())
		return OM_ERR;
	memset(&cfg_cand.controller, 0, sizeof(offer));
	CAND.port = RC_PORT;
	return OM_OK;
}

uint8_t om_get_controller(uint8_t idx) __banked
{
	(void)idx;
	om_st.controller.status = RUN.passkey[0] ?
		(alive ? E_CTRLSTATUS_ONLINE : acks ? E_CTRLSTATUS_OFFLINE : E_CTRLSTATUS_CONNECTING) :
		(ttl ? E_CTRLSTATUS_PENDING : E_CTRLSTATUS_SEARCHING);
	memcpy(om_st.controller.peer, ttl ? offer.peer : RUN.peer, 6);
	memcpy(om_st.controller.address, ttl ? offer.address : RUN.address, 4);
	om_st.controller.port = ttl ? offer.port : RUN.port;
	om_st.controller.acks = acks;
	return OM_OK;
}

static void receive(const __xdata struct rc_packet *p, const __xdata uint8_t *peer)
{
	if (!waiting || !RC_VALID(p) || p->seq[0] != sequence >> 8 ||
	    p->seq[1] != (uint8_t)sequence)
		return;
	if (RUN.passkey[0]) {
		if (p->kind != RC_ACK || memcmp(peer, RUN.peer, 6))
			return;
		for (uint8_t i = 0; i < RC_KEY; i++)
			if (p->key[i])
				return;
		alive = 75;
		waiting = 0;
		due = 30;
		if (acks != 0xffff)
			acks++;
	} else if (p->kind == RC_OFFER && key_valid(p->key) &&
		   (conn ? (peer[0] & 3) == 2 : memcmp(peer, zero_mac, 6) != 0)) {
		memcpy(offer.peer, peer, 6);
		memcpy(offer.passkey, p->key, RC_KEY);
		if (conn)
			memcpy(offer.address, hint.ip, 4);
		offer.port = conn ? hint.port : RC_PORT;
		ttl = 60;
		disconnect();
	}
}

void controller_rx(void) __banked
{
	/* CPU and 802.1Q tags precede the EtherType on RX. */
	__xdata struct rc_packet *p = (__xdata struct rc_packet *)(uip_buf + 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE);
	if (changing() || conn || uip_len != 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE + sizeof(*p) ||
	    (uip_buf[6] & 1) || memcmp(uip_buf, uip_ethaddr.addr, 6))
		return;
	receive(p, uip_buf + 6);
}

static void packet(__xdata struct rc_packet *p)
{
	memset(p, 0, sizeof(*p));
	p->magic[0]='R'; p->magic[1]='T'; p->magic[2]='L'; p->magic[3]='C';
	p->version = RC_VERSION;
	sequence++;
	p->seq[0] = sequence >> 8;
	p->seq[1] = sequence;
	if (RUN.passkey[0]) {
		p->kind = alive ? RC_HEARTBEAT : RC_REGISTER;
		memcpy(p->key, RUN.passkey, RC_KEY);
		if (conn)
			memcpy(p->reserved, RUN.peer, 6);
	} else {
		p->kind = RC_DISCOVER;
	}
	waiting = 1;
}

void controller_udp(void) __banked
{
	__xdata struct rc_datagram *d = uip_appdata;
	__xdata struct uip_udpip_hdr *h = (__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN];
	if (changing() || !conn || conn != uip_udp_conn)
		return;
	/* A fallback address remains usable for local recovery. Check at
	 * poll time too, since DHCP can restart after a send was queued.
	 * Fail closed if DHCP was selected but could not allocate a socket. */
	if (dhcp_state.state != DHCP_OFF ? dhcp_state.conn->zero_src :
	    cfg_run.mgmt.mode == E_MGMTMODE_DHCP)
		return;
	if (uip_newdata()) {
		/* uIP demultiplexes on both ports and source IP. Also reject
		 * broadcast destinations and inconsistent UDP/IP lengths. */
		if (uip_len == sizeof(*d) && h->udplen == HTONS(sizeof(*d) + UIP_UDPH_LEN) &&
		    uip_ipaddr_cmpx(h->destipaddr, uip_hostaddr) &&
		    !memcmp(d->mac, uip_ethaddr.addr, 6))
			receive(&d->p, d->p.reserved);
	} else if (queued && uip_poll()) {
		queued = 0;
		if (!(uip_hostaddr[0] | uip_hostaddr[1]))
			return;
		/* Reject the management subnet's directed broadcast. */
		if ((conn->ripaddr[0] | uip_netmask[0]) == 0xffff &&
		    (conn->ripaddr[1] | uip_netmask[1]) == 0xffff &&
		    uip_ipaddr_maskcmp(conn->ripaddr, uip_hostaddr, uip_netmask))
			return;
		memcpy(d->mac, uip_ethaddr.addr, 6);
		packet(&d->p);
		uip_udp_send(sizeof(*d));
	}
}

void controller_tick(void) __banked
{
	__xdata uint8_t *eth = ctl_buf + RTL_FRAME_DESC_SIZE;
	if (alive)
		alive--;
	if (changing())
		return;
	if (ttl) {
		if (!--ttl)
			clear_offer();
		return;
	}
	if (due && --due)
		return;
	due = RUN.passkey[0] ? 5 : 15;
	waiting = 0;
	if (RUN.passkey[0] ? RUN.address[0] : hint.port) {
		if (!conn) {
			uint16_t port = RUN.passkey[0] ? RUN.port : hint.port;
			conn = uip_udp_new(NULL, HTONS(port));
			if (!conn)
				return;
			uip_udp_bind(conn, HTONS(RC_CLIENT_PORT));
			memcpy(conn->ripaddr, RUN.passkey[0] ? RUN.address : hint.ip, 4);
		}
		queued = 1;
		return;
	}
	disconnect();
	if (RUN.passkey[0])
		memcpy(eth, RUN.peer, 6);
	else
		memset(eth, 0xff, 6);
	memcpy(eth + 6, uip_ethaddr.addr, 6);
	eth[12] = RC_TYPE >> 8;
	eth[13] = (uint8_t)RC_TYPE;
	packet((__xdata struct rc_packet *)(eth + 14));
	ctl_len = 14 + sizeof(struct rc_packet);
	ctl_output();
}
