/* M1 local adoption, on the management VLAN. The RX path never sends or
 * writes flash. One task tick sends at most one control frame. */
#include <stdint.h>
#include "rtl837x_common.h"
#include "uip/uip.h"
#include "om_gen.h"
#include "agent.h"

extern __xdata struct uip_eth_addr uip_ethaddr;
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

void controller_init(void) __banked
{
	memset(zero_mac, 0, 6);
	clear_offer();
	sequence = acks = 0;
	alive = waiting = 0;
	due = 3;
}

uint8_t om_check_controller(uint8_t idx) __banked
{
	(void)idx;
	if (!memcmp(cfg_cand.controller.peer, zero_mac, 6)) {
		if (!cfg_cand.controller.passkey[0])
			return OM_OK;
	} else if (!(cfg_cand.controller.peer[0] & 1) &&
		    key_valid((__xdata uint8_t *)cfg_cand.controller.passkey))
		return OM_OK;
	om_fail(OM_E_CTRL_PAIR);
	return OM_ERR;
}

uint8_t om_apply_controller(uint8_t idx) __banked
{
	(void)idx;
	controller_init();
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
	if (!ttl || cfg_run.controller.passkey[0])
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
	if (!cfg_run.controller.passkey[0])
		return wrong_state();
	if (om_stage_controller())
		return OM_ERR;
	memset(&cfg_cand.controller, 0, sizeof(offer));
	return OM_OK;
}

uint8_t om_get_controller(uint8_t idx) __banked
{
	(void)idx;
	om_st.controller.status = cfg_run.controller.passkey[0] ?
		(alive ? E_CTRLSTATUS_ONLINE : acks ? E_CTRLSTATUS_OFFLINE : E_CTRLSTATUS_CONNECTING) :
		(ttl ? E_CTRLSTATUS_PENDING : E_CTRLSTATUS_SEARCHING);
	memcpy(om_st.controller.peer, ttl ? offer.peer : cfg_run.controller.peer, 6);
	om_st.controller.acks = acks;
	return OM_OK;
}

void controller_rx(void) __banked
{
	/* CPU and 802.1Q tags precede the EtherType on RX. */
	__xdata struct rc_packet *p = (__xdata struct rc_packet *)(uip_buf + 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE);
	if (uip_len < 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE + sizeof(*p) ||
	    !waiting || !RC_VALID(p) || p->seq[0] != sequence >> 8 || p->seq[1] != (uint8_t)sequence ||
	    (uip_buf[6] & 1) || memcmp(uip_buf, uip_ethaddr.addr, 6))
		return;
	if (cfg_run.controller.passkey[0]) {
		if (p->kind == RC_ACK && !memcmp(uip_buf+6, cfg_run.controller.peer, 6)) {
			alive = 75;
			waiting = 0;
			due = 30;
			if (acks != 0xffff)
				acks++;
		}
	} else if (!ttl && p->kind == RC_OFFER && key_valid(p->key) && memcmp(uip_buf+6, zero_mac, 6)) {
		memcpy(offer.peer, uip_buf+6, 6);
		memcpy(offer.passkey, p->key, RC_KEY);
		ttl = 60;
		waiting = 0;
	}
}

void controller_tick(void) __banked
{
	__xdata uint8_t *eth = ctl_buf + RTL_FRAME_DESC_SIZE;
	__xdata struct rc_packet *p = (__xdata struct rc_packet *)(eth + 14);
	if (alive)
		alive--;
	if (ttl) {
		if (!--ttl)
			clear_offer();
		return;
	}
	if (due && --due)
		return;
	memset(eth, 0, 14 + sizeof(*p));
	memcpy(eth + 6, uip_ethaddr.addr, 6);
	eth[12] = RC_TYPE >> 8;
	eth[13] = (uint8_t)RC_TYPE;
	p->magic[0]='R'; p->magic[1]='T'; p->magic[2]='L'; p->magic[3]='C';
	p->version = RC_VERSION;
	sequence++;
	p->seq[0] = sequence >> 8;
	p->seq[1] = sequence;
	if (cfg_run.controller.passkey[0]) {
		memcpy(eth, cfg_run.controller.peer, 6);
		p->kind = alive ? RC_HEARTBEAT : RC_REGISTER;
		memcpy(p->key, cfg_run.controller.passkey, RC_KEY);
		due = 5;
	} else {
		memset(eth, 0xff, 6);
		p->kind = RC_DISCOVER;
		due = 15;
	}
	waiting = 1;
	ctl_len = 14 + sizeof(*p);
	ctl_output();
}
