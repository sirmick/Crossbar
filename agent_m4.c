/* Simulator only. Timing samples can repeat across cold starts. */
#ifndef M4_LINK
#error "M4 link experiment only"
#endif
#include "rtl837x_sfr.h"
#include "rtl837x_common.h"
#include "uip/uip.h"
#include "agent.h"
#include "om_gen.h"
#include "om_strict.h"
#include "shared/dhcp_option.h"
#include "shared/revision.h"
#include "config_rx.h"
#include "crypto/record.h"
#include "version.h"
#include "sched.h"

#define RUN cfg_run.controller
#define CAND cfg_cand.controller
#define BODY (record_frame + RECORD_HEADER)
#include "shared/m4_link.h"
enum { IDLE, HELLO_TX, HELLO_WAIT, KEYING, SEALING, SENDING,
       WAITING, OPENING, VALIDATING, CHECK_TARGET, APPLYING, DRAIN };
_Static_assert(sizeof(RX_MACHINE) <= 32 && sizeof(VERSION_SW) <= 32, "target");
_Static_assert(14 + RECORD_EXTRA + M4_HEADER + 64 <= CTL_FRAME_MAX, "control TX");

extern __xdata struct uip_eth_addr uip_ethaddr;
extern __xdata struct dhcp_state dhcp_state;
static __xdata struct uip_udp_conn * __xdata conn;
static __xdata uint8_t phase, kind, block, alive, due, session, sent;
static __xdata uint8_t echo[4], revision[8], zero[16], i;
static __xdata uint16_t acks, deadline, received, n;
static __xdata struct cfg_rx_offer snapshot;
__xdata uint8_t deploy_job, om_trial_lost;
__xdata uint16_t deploy_result;
/* Public hello contribution only. Timer 2 already runs at clk/12.
 * Keep xorshift16 state across reconnects. Samples can repeat on reboot. */
static void hello_salt(void)
{
	static __xdata uint16_t stream;
	if (!stream) stream = ((uint16_t)TH2 << 8) | TL2 | 1;
	for (i = 0; i < 16; i += 4) {
		get_random_32();
		stream ^= stream << 7;
		stream ^= stream >> 9;
		stream ^= stream << 8;
		record_salt[i] = SFR_DATA_0 ^ TL2;
		record_salt[i+1] = SFR_DATA_8 ^ TH2;
		record_salt[i+2] = SFR_DATA_16 ^ (uint8_t)stream;
		record_salt[i+3] = SFR_DATA_24 ^ (uint8_t)(stream >> 8);
	}
}

static uint8_t hex(uint8_t c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	return 255;
}

uint8_t om_check_controller(uint8_t idx) __banked
{
	(void)idx;
	/* Preserve an old binding as inert local data until explicit release. */
	if (CAND.passkey[0]) {
		if (!CAND.switch_key[0] && !memcmp(&CAND, &RUN, sizeof CAND)) return OM_OK;
		if (om_booting && !CAND.switch_key[0]) return OM_OK;
		goto bad;
	}
	if (!CAND.switch_key[0]) {
		if (!memcmp(CAND.peer, zero, 6) && !memcmp(CAND.address, zero, 4)) return OM_OK;
		goto bad;
	}
	for (i = 0; i < RC_KEY; ++i)
		if (hex(CAND.switch_key[i]) == 255) goto bad;
	if (CAND.address[0]) {
		if (rc_ip_valid(CAND.address) && CAND.port && !memcmp(CAND.peer, zero, 6)) return OM_OK;
	} else if (!memcmp(CAND.address, zero, 4) && !(CAND.peer[0] & 1) &&
	           memcmp(CAND.peer, zero, 6)) return OM_OK;
bad:
	om_fail(OM_E_CTRL_PAIR);
	return OM_ERR;
}

static void disconnect(void)
{
	if (conn) uip_udp_remove(conn);
	conn = NULL;
	session = alive = phase = 0;
	due = 3;
	record_forget();
}

void controller_init(void) __banked
{
	conn = NULL;
	disconnect();
}

uint8_t om_apply_controller(uint8_t idx) __banked
{
	(void)idx;
	disconnect();
	acks = 0;
	return OM_OK;
}

uint8_t om_do_controller_release(uint8_t idx) __banked
{
	(void)idx;
	if (!RUN.switch_key[0] && !RUN.passkey[0]) {
		om_fail(OM_E_CTRL_STATE);
		return OM_ERR;
	}
	if (om_stage_controller()) return OM_ERR;
	memset(&CAND, 0, sizeof CAND);
	CAND.port = RC_PORT;
	return OM_OK;
}

uint8_t om_get_controller(uint8_t idx) __banked
{
	(void)idx;
	om_st.controller.status = RUN.switch_key[0] ?
		(alive ? E_CTRLSTATUS_ONLINE : acks ? E_CTRLSTATUS_OFFLINE : E_CTRLSTATUS_CONNECTING) :
		E_CTRLSTATUS_SEARCHING;
	memcpy(om_st.controller.peer, RUN.peer, 6);
	memcpy(om_st.controller.address, RUN.address, 4);
	om_st.controller.port = RUN.port;
	om_st.controller.acks = acks;
	return OM_OK;
}

static void ethernet(uint8_t broadcast)
{
	__xdata uint8_t *eth = ctl_buf + RTL_FRAME_DESC_SIZE;
	if (broadcast) memset(eth, 255, 6);
	else memcpy(eth, RUN.peer, 6);
	memcpy(eth + 6, uip_ethaddr.addr, 6);
	eth[12] = RC_TYPE >> 8;
	eth[13] = (uint8_t)RC_TYPE;
	memcpy(eth + 14, record_frame, record_len);
	ctl_len = 14 + record_len;
	ctl_output();
}

static void transmitted(void)
{
	if (phase == HELLO_TX) {
		/* A cold ARP cache can consume the first UDP transmission. */
		due = 1;
		phase = HELLO_WAIT;
	} else phase = WAITING;
}

static uint8_t changing(void)
{
	if (om_apply_st == E_CFGAPPLY_RUNNING || om_apply_st == E_CFGAPPLY_UNDO) return 1;
	return 0;
}

/* Receive callbacks only take a bounded copy. One outstanding request. */
static void receive(__xdata uint8_t *data)
{
	if (phase == HELLO_WAIT) {
		if (n != 46 || data[4] != 2 || memcmp(data,record_frame,4) ||
		    memcmp(data+5,record_frame+5,22) || !memcmp(data+27,zero,16)) return;
		memcpy(record_salt+16,data+27,16);
		for (i = 0; i < 16; ++i)
			record_root[i] = (hex(RUN.switch_key[2*i]) << 4) | hex(RUN.switch_key[2*i+1]);
		record_job = RECORD_START;
		phase = KEYING;
	} else if (phase == WAITING && n >= 46 && n <= sizeof record_frame) {
		memcpy(record_frame, data, n);
		record_len = n;
		record_job = RECORD_OPEN;
		phase = OPENING;
	}
}

void controller_rx(void) __banked
{
	if (changing() || RUN.address[0] || uip_len < 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE ||
	    memcmp(uip_buf, uip_ethaddr.addr, 6) || memcmp(uip_buf+6,RUN.peer,6)) return;
	n = uip_len - (14 + RTL_TAG_SIZE + VLAN_TAG_SIZE);
	receive(uip_buf + 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE);
}

void controller_udp(void) __banked
{
	__xdata struct uip_udpip_hdr *h = (__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN];
	if (!conn || uip_udp_conn != conn || changing() ||
	    !(uip_hostaddr[0] | uip_hostaddr[1]) ||
	    (dhcp_state.state != DHCP_OFF ? dhcp_state.conn->zero_src :
	     cfg_run.mgmt.mode == E_MGMTMODE_DHCP)) return;
	if (uip_newdata()) {
		if (h->udplen != HTONS(uip_len + UIP_UDPH_LEN) ||
		    memcmp(h->destipaddr, uip_hostaddr, 4)) return;
		n = uip_len;
		receive(uip_appdata);
	} else if (uip_poll() && (phase == HELLO_TX || phase == SENDING)) {
		memcpy(uip_appdata,record_frame,record_len);
		uip_udp_send(record_len);
		transmitted();
	}
}

static void hello(void)
{
	memset(record_frame,0,46);
	memcpyc(record_frame,(__code const uint8_t *)"RTM4",4);
	memcpy(record_frame+5,uip_ethaddr.addr,6);
	record_len = 46;
}

static void request(uint8_t op)
{
	kind = op;
	memset(BODY,0,M4_HEADER);
	BODY[0] = op;
	record_len = M4_HEADER;
	if (op == M4_QUERY) {
		memset(BODY+M4_HEADER,0,64);
		memcpyc(BODY+M4_HEADER,(__code const uint8_t *)RX_MACHINE,sizeof RX_MACHINE);
		memcpyc(BODY+M4_HEADER+32,(__code const uint8_t *)VERSION_SW,sizeof VERSION_SW);
		record_len += 64;
	} else if (op != M4_PING) {
		BODY[1] = block;
		memcpy(BODY+6,revision,8);
	}
	record_job = RECORD_SEAL;
	phase = SEALING;
}

static void abort_trial(void)
{
	cfg_rx_cancel();
	phase = DRAIN;
}

/* Authenticated, correlated replies only. The METADATA digest and strict
 * decoder retain the M3 snapshot checks on both paths. */
static void reply(void)
{
	phase = WAITING;
	if (record_len < M4_HEADER || BODY[0] != (kind | 128) ||
	    memcmp(BODY+2,echo,4) || memcmp(BODY+16,zero,6)) return;
	if (kind == M4_PING) {
		if (record_len != M4_HEADER || BODY[1] || memcmp(BODY+6,zero,10)) return;
		if (acks != 0xffff) acks++;
		alive = 75;
		due = 30;
		phase = IDLE;
		return;
	}
	if (kind == M4_QUERY) {
		if (BODY[1] || record_len != M4_HEADER+32 || !memcmp(BODY+6,zero,8)) return;
		memcpy(revision,BODY+6,8);
		snapshot.mode = CFG_RX_ETH; /* same numbered blocks over L2 and UDP */
		snapshot.length = ((uint16_t)BODY[14] << 8) | BODY[15];
		memcpy(snapshot.digest,BODY+M4_HEADER,32);
		if (!cfg_rx_begin(&snapshot)) goto bad;
		received = block = 0;
		request(M4_GET);
		return;
	}
	if (BODY[14] || BODY[15] || BODY[1] != block || memcmp(BODY+6,revision,8)) return;
	if (kind == M4_GET) {
		cfg_rx_in.mode = CFG_RX_ETH;
		cfg_rx_in.number = block++;
		cfg_rx_in.data = BODY+M4_HEADER;
		cfg_rx_in.length = record_len - M4_HEADER;
		if (!cfg_rx_data()) goto bad;
		received += cfg_rx_in.length;
		if (received == snapshot.length) phase = VALIDATING;
		else request(M4_GET);
		return;
	}
	if (record_len == M4_HEADER && !om_trial_lost && alive && om_apply_st == E_CFGAPPLY_CONFIRM &&
	    (int16_t)(sched_ticks()-om_deadline) < 0) {
		om_confirmed = 1;
		om_job_wake();
		phase = APPLYING;
	}
	return;
bad:
	abort_trial();
}

void controller_tick(void) __banked
{
	if (alive && !--alive) {
		if (om_trial == TRIAL_ACTIVE) {
			om_trial_lost = 1;
			if (om_apply_st == E_CFGAPPLY_CONFIRM) {
				om_confirmed = 0;
				om_job_wake();
			}
		}
	}
	if (due) --due;
}

void receipt_tick(void) __banked
{
	static __xdata uint16_t result;
	if (phase == DRAIN) {
		if (cfg_rx_step()) return;
		om_trial = TRIAL_IDLE;
		deploy_job = 10;
		deploy_result = 0;
		phase = IDLE;
		return;
	}
	if (deploy_job == 6) {
		if (!alive || phase != IDLE) {
			om_trial = TRIAL_IDLE;
			deploy_job = 10;
			return;
		}
		deploy_job = 2;
		deadline = sched_ticks() + 3000;
		request(M4_QUERY);
	}
	if (deploy_job == 7 || phase == APPLYING) {
		if (om_trial != TRIAL_ACTIVE) {
			if (om_apply_st == E_CFGAPPLY_DONE) {
				deploy_job = om_trial_save();
				if (deploy_job == 7) return;
			} else deploy_job = om_trial == TRIAL_FAULT ? 11 : 10;
			if (om_trial == TRIAL_SETTLED) om_trial = TRIAL_IDLE;
			phase = IDLE;
			return;
		}
		if (phase == APPLYING && !sent && om_apply_st == E_CFGAPPLY_CONFIRM &&
		    !om_trial_lost && alive) {
			deploy_job = 7;
			sent = 1;
			request(M4_APPLIED);
		}
	} else if (phase != IDLE && (int16_t)(sched_ticks()-deadline) >= 0) {
		if (deploy_job == 2) abort_trial();
		else disconnect();
		return;
	}
	if (deploy_job == 2 && phase != APPLYING && (!alive || !receipt_ready())) {
		abort_trial();
		return;
	}
	switch (phase) {
	case IDLE:
		if (changing()) return;
		if (session && memcmp(record_context,uip_ethaddr.addr,6)) disconnect();
		if (due) return;
		if (!RUN.switch_key[0]) {
			hello();
			ethernet(1);
			due = 15;
			return;
		}
		deadline = sched_ticks() + 1000;
		if (session && alive) {
			request(M4_PING);
			return;
		}
		if (session) disconnect();
		if (RUN.address[0] && !conn) {
			conn = uip_udp_new(NULL,HTONS(RUN.port));
			if (!conn) return;
			memcpy(conn->ripaddr,RUN.address,4);
			uip_udp_bind(conn,HTONS(RC_CLIENT_PORT));
		}
		hello();
		record_frame[4] = 1;
		memcpy(record_context,uip_ethaddr.addr,6);
		record_context[6] = conn ? 2 : 1;
		hello_salt();
		memcpy(record_frame+11,record_salt,16);
		phase = HELLO_TX;
		return;
	case HELLO_WAIT:
		if (!due) phase = HELLO_TX;
		return;
	case HELLO_TX: case SENDING:
		if (!conn) {
			ethernet(0);
			transmitted();
		}
		return;
	case KEYING: case SEALING: case OPENING:
		record_step();
		if (record_job == RECORD_BUSY) return;
		if (record_job != RECORD_DONE) {
			if (phase == OPENING) phase = WAITING;
			else if (deploy_job == 2) abort_trial();
			else if (deploy_job == 7) phase = APPLYING;
			else disconnect();
			return;
		}
		if (phase == KEYING) {
			session = 1;
			request(M4_PING);
		} else if (phase == SEALING) {
			memcpy(echo,record_frame+4,4);
			phase = SENDING;
		} else reply();
		return;
	case VALIDATING:
		result = cfg_rx_step();
		if (result == OM_MORE) return;
		if (!result) {
			abort_trial();
			return;
		}
		cfg_rx_cancel();
		deploy_result = result;
		phase = CHECK_TARGET;
		return;
	case CHECK_TARGET:
		result = om_trial_step();
		if (result == TRIAL_REJECT) abort_trial();
		if (result == TRIAL_STARTED) {
			sent = 0;
			phase = APPLYING;
		}
	}
}
