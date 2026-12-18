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

#ifdef CONFIG_RX_L2
static void l2_receive(__xdata uint8_t *payload, uint16_t len);
#endif

void controller_rx(void) __banked
{
	/* CPU and 802.1Q tags precede the EtherType on RX. */
	__xdata struct rc_packet *p = (__xdata struct rc_packet *)(uip_buf + 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE);
	if (changing() || conn ||
	    (uip_buf[6] & 1) || memcmp(uip_buf, uip_ethaddr.addr, 6))
		return;
	if (uip_len == 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE + sizeof(*p))
		receive(p, uip_buf + 6);
#ifdef CONFIG_RX_L2
	else if (uip_len >= 14 + RTL_TAG_SIZE + VLAN_TAG_SIZE && !memcmp(uip_buf + 6, RUN.peer, 6))
		l2_receive((__xdata uint8_t *)p, uip_len - (14 + RTL_TAG_SIZE + VLAN_TAG_SIZE));
#endif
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

#ifdef CONFIG_RX_NETWORK
#include "config_rx.h"
#include "shared/revision.h"
#if defined(CONFIG_RX_L2) || defined(CONFIG_RX_NETRAM)
#include "shared/l2_config.h"
#endif
#ifdef CONFIG_RX_ROUTED
#include "shared/tftp.h"
#endif
#include "version.h"
#include "sched.h"

_Static_assert(sizeof(RX_MACHINE) <= RC_MACHINE_LEN && sizeof(VERSION_SW) <= RC_BUILD_LEN,
               "M3D target too long");

#ifdef CONFIG_RX_MANAGED
#define REQUEST_KIND RC_DEPLOY_QUERY
__xdata uint8_t deploy_job;
#else
#define REQUEST_KIND RC_QUERY
#define deploy_job sim_job
#define deploy_result sim_result
volatile __xdata uint8_t sim_job;
#endif
__xdata uint16_t deploy_result;
static __xdata struct rc_query query;
static __xdata struct cfg_rx_offer snapshot;
static __xdata uint8_t phase, retries;
/* 200 Hz modulo time. Both intervals are below the signed half range. */
#if !defined(CONFIG_RX_NETRAM) || defined(CONFIG_RX_MANAGED)
static __xdata uint16_t attempt;
#endif
static __xdata uint16_t deadline, retry_at;
enum { IDLE, QUERY, OFFER, GET, RRQ, FIRST, DATA, VALIDATE, DRAIN };
#ifdef CONFIG_RX_L2
static __xdata uint8_t l2_peer[6];
_Static_assert(14 + sizeof(struct rc_query) <= CTL_FRAME_MAX, "L2 query too large");
#endif
#ifdef CONFIG_RX_ROUTED
__xdata struct uip_udp_conn * __xdata transfer;
__xdata uint8_t rrq_sent;
static __xdata uint8_t ack_budget;
static __xdata uint16_t listener;
static __xdata uip_ipaddr_t local;
static __code const uint8_t rrq[] = "\0\1" TFTP_NAME "\0octet";
#endif

#ifdef CONFIG_RX_NETRAM
enum { CHECK_TARGET = DRAIN + 1, APPLYING_TARGET, WAIT_CONFIRM, FINISHED };
static __xdata uint8_t outcome;
__xdata uint8_t om_trial_lost;
#endif
#if defined(CONFIG_RX_L2) || defined(CONFIG_RX_NETRAM)
static __xdata struct rc_l2_get expected;
#endif

static uint8_t eligible(void)
{
#ifdef CONFIG_RX_NETRAM
	if (om_trial_lost)
		return 0;
#endif
	if (deploy_job != 2 || !alive || changing() || !RUN.passkey[0] ||
	    !receipt_ready() || (int16_t)(sched_ticks() - deadline) >= 0)
		return 0;
#ifdef CONFIG_RX_L2
	if (snapshot.mode == CFG_RX_ETH) {
		/* Explicit returns avoid an SDCC bit-addressable temporary. */
		if (conn || RUN.address[0] || memcmp(l2_peer, RUN.peer, 6))
			return 0;
		return 1;
	}
#endif
#ifdef CONFIG_RX_ROUTED
	if (!conn || !RUN.address[0] || !(local[0] | local[1]) ||
	    (dhcp_state.state != DHCP_OFF ? dhcp_state.conn->zero_src :
	     cfg_run.mgmt.mode == E_MGMTMODE_DHCP) ||
	    memcmp(local, uip_hostaddr, 4))
		return 0;
	return 1;
#else
	return 0;
#endif
}

static void revision(__xdata struct rc_revision *r)
{
	/* Match the complete zero-padded echo including MAC, controller ID,
	 * sequence, all-zero key and both target fields. Current revision = 0. */
#if defined(CONFIG_RX_NETRAM) && !defined(CONFIG_RX_MANAGED)
	/* The query is sent once. Expect revision 1 on the fresh fixture. */
	query.revision[7] = 1;
	if (memcmp(r, &query, sizeof(query)))
		return;
#else
	if (memcmp(r, &query, sizeof(query) - 8) ||
	    !memcmp(r->offer.revision, query.revision, 8))
		return;
#endif
#ifdef CONFIG_RX_L2
	if (snapshot.mode == CFG_RX_ETH && (r->port[0] || r->port[1]))
		return;
#endif
#ifdef CONFIG_RX_ROUTED
	if (snapshot.mode == CFG_RX_TFTP) {
		listener = ((uint16_t)r->port[0] << 8) | r->port[1];
		if (listener < 1024 || listener == RC_PORT || listener == RC_CLIENT_PORT)
			return;
	}
#endif
	snapshot.length = ((uint16_t)r->length[0] << 8) | r->length[1];
	memcpy(snapshot.digest, r->digest, sizeof(snapshot.digest));
	if (!cfg_rx_begin(&snapshot))
		return;
	cfg_rx_in.mode = snapshot.mode;
#if defined(CONFIG_RX_L2) || defined(CONFIG_RX_NETRAM)
	memcpy(&expected.control, &query.control, sizeof(expected.control));
	memcpy(expected.revision, r->offer.revision, 8);
	expected.block = 0;
#endif
#ifdef CONFIG_RX_L2
	if (snapshot.mode == CFG_RX_ETH) {
		expected.control.p.kind = RC_L2_DATA;
		phase = GET;
		return;
	}
#endif
#ifdef CONFIG_RX_ROUTED
	phase = RRQ;
	retries = 2;
	ack_budget = 45; /* nine blocks, each with up to four retransmits */
#endif
}

#ifdef CONFIG_RX_NETRAM
static void confirm_trial(__xdata uint8_t *payload)
{
	if (phase == WAIT_CONFIRM && !om_trial_lost &&
	    !memcmp(payload, &expected, sizeof(expected)) &&
	    om_apply_st == E_CFGAPPLY_CONFIRM && !om_confirmed && alive &&
#ifdef CONFIG_RX_L2
	    (snapshot.mode != CFG_RX_ETH || !memcmp(l2_peer, RUN.peer, 6)) &&
#endif
	    (int16_t)(sched_ticks() - om_deadline) < 0) {
		om_confirmed = 1;
		om_job_wake();
	}
}
#endif

#ifdef CONFIG_RX_L2
/* Keep the expected echo credential-free. M1 has independent sequencing,
 * and reapplying the binding clears alive before a new check-in. */
static void l2_send(uint8_t kind)
{
	__xdata uint8_t *eth = ctl_buf + RTL_FRAME_DESC_SIZE;
	__xdata struct rc_datagram *d = (__xdata struct rc_datagram *)(eth + 14);
	memcpy(eth, RUN.peer, 6);
	memcpy(eth + 6, uip_ethaddr.addr, 6);
	eth[12] = RC_TYPE >> 8;
	eth[13] = (uint8_t)RC_TYPE;
	if (kind == REQUEST_KIND) {
		memcpy(d, &query, sizeof(query));
		memcpy(d->p.key, RUN.passkey, RC_KEY);
		ctl_len = 14 + sizeof(query);
	} else {
		memcpy(d, &expected, sizeof(expected));
		ctl_len = 14 + sizeof(expected);
	}
	d->p.kind = kind;
	ctl_output();
}

static void l2_receive(__xdata uint8_t *payload, uint16_t len)
{
	__xdata struct rc_l2_data *d = (__xdata struct rc_l2_data *)payload;
#ifdef CONFIG_RX_NETRAM
	if (snapshot.mode != CFG_RX_ETH)
		return;
	if (len == sizeof(expected))
		confirm_trial(payload);
#endif
	if (phase == OFFER && len == sizeof(struct rc_revision) && eligible()) {
		revision((__xdata struct rc_revision *)payload);
		return;
	}
	if (phase != DATA || len <= sizeof(*d) || len > sizeof(*d) + RC_L2_BLOCK ||
	    memcmp(&d->header, &expected, sizeof(expected)) || !eligible())
		return;
	cfg_rx_in.length = len - sizeof(*d);
	if (cfg_rx_in.length != (((uint16_t)d->length[0] << 8) | d->length[1]))
		return;
	cfg_rx_in.number = expected.block;
	cfg_rx_in.data = payload + sizeof(*d);
	if (cfg_rx_data()) {
		expected.block++;
		phase = expected.block * RC_L2_BLOCK >= snapshot.length ? VALIDATE : GET;
	}
}
#endif
#ifdef CONFIG_RX_ROUTED
static void routed_udp(void)
{
	__xdata uint8_t *p = uip_appdata;
	__xdata struct uip_udpip_hdr *h = (__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN];
#ifdef CONFIG_RX_NETRAM
	if (snapshot.mode != CFG_RX_TFTP)
		return;
	/* The TFTP socket is closed before comparison. Only the pinned
	 * M2 connection can reach the trial window. */
	if (phase >= APPLYING_TARGET) {
		if (memcmp(local, uip_hostaddr, 4))
			return;
		if (uip_poll() && phase == APPLYING_TARGET && alive && !om_trial_lost &&
		    om_apply_st == E_CFGAPPLY_CONFIRM && (int16_t)(sched_ticks() - om_deadline) < 0) {
			expected.control.p.kind = RC_APPLIED;
			memcpy(p, &expected, sizeof(expected));
			expected.control.p.kind = RC_CONFIRM;
			uip_udp_send(sizeof(expected));
			phase = WAIT_CONFIRM;
		} else if (uip_newdata() && uip_len == sizeof(expected))
			confirm_trial(p);
		return;
	}
#endif
	if (!phase || phase == DRAIN ||
	    (uip_poll() && phase != QUERY && phase != RRQ) || !eligible())
		return;
	if (uip_poll()) {
		if (uip_udp_conn == conn && phase == QUERY) {
			memcpy(p, &query, sizeof(query));
			__xdata struct rc_packet *q = &((__xdata struct rc_query *)p)->control.p;
			q->kind = REQUEST_KIND;
			memcpy(q->key, RUN.passkey, RC_KEY);
			uip_udp_send(sizeof(query));
			phase = OFFER;
		} else if (uip_udp_conn == transfer && phase == RRQ) {
			transfer->rport = HTONS(listener);
			memcpyc(p, rrq, sizeof(rrq));
			uip_udp_send(sizeof(rrq));
			rrq_sent = 1;
			retry_at = sched_ticks() + 200;
			phase = FIRST;
		}
		return;
	}
	if (!uip_newdata())
		return;
	if (uip_udp_conn == conn) {
		if (phase == OFFER && uip_len == sizeof(struct rc_revision))
			revision((__xdata struct rc_revision *)p);
		return;
	}
	/* uIP matches the server IP and, after DATA 1, the pinned TID.
	 * cfg_rx permits only an identical last block during validation. */
	if (phase < FIRST || !ack_budget || uip_len < 4 || uip_len > 4 + TFTP_BLOCK ||
	    p[0] || p[1] != 3 || p[2])
		return;
	cfg_rx_in.number = p[3];
	cfg_rx_in.length = uip_len - 4;
	cfg_rx_in.data = p + 4;
	if (!cfg_rx_data())
		return;
	transfer->rport = h->srcport;
	if (cfg_rx_in.length < TFTP_BLOCK) {
		/* Dally through the daemon's first one-second retransmit,
		 * concurrently with validation. Repeats never extend time. */
		if (phase != VALIDATE)
			retry_at = sched_ticks() + 240;
		phase = VALIDATE;
	} else
		phase = DATA;
	ack_budget--;
	p[1] = 4;
	uip_udp_send(4);
}
#endif

void receipt_tick(void) __banked
{
	static __xdata uint16_t result;
#ifdef CONFIG_RX_NETRAM
	if (phase == FINISHED) {
#ifdef CONFIG_RX_MANAGED
		if (deploy_job != 6)
			return;
		phase = IDLE;
#else
		deploy_job = outcome;
		return;
#endif
	}
	/* Once started, OM owns undo and the absolute 60 s deadline. Never
	 * use a mailbox value (including 8) to acknowledge this window. */
	if (phase == APPLYING_TARGET || phase == WAIT_CONFIRM) {
		if (om_trial != TRIAL_ACTIVE) {
			if (om_apply_st == E_CFGAPPLY_DONE) {
#if defined(CONFIG_RX_SAVE_SIM) || defined(CONFIG_RX_MANAGED)
				deploy_job = outcome = om_trial_save();
				if (outcome == 7)
					return;
#else
				deploy_job = outcome = 9;
#endif
			} else {
				deploy_result = 0;
				deploy_job = outcome = om_trial == TRIAL_FAULT ? 11 : 10;
			}
			if (om_trial == TRIAL_SETTLED)
				om_trial = TRIAL_IDLE;
			phase = FINISHED;
		} else if (om_apply_st == E_CFGAPPLY_CONFIRM) {
			deploy_job = 7;
#ifdef CONFIG_RX_L2
			if (snapshot.mode == CFG_RX_ETH && phase == APPLYING_TARGET && !om_trial_lost && alive &&
			    (int16_t)(sched_ticks() - om_deadline) < 0) {
				expected.block = 0;
				expected.control.p.kind = RC_CONFIRM;
				l2_send(RC_APPLIED);
				phase = WAIT_CONFIRM;
			}
#endif
		}
		return;
	}
#endif
	if (!phase) {
#ifdef CONFIG_RX_NETRAM
		if (deploy_job != 6)
			return;
#ifdef CONFIG_RX_MANAGED
		if (!alive || attempt == 0xffff)
			goto failed;
#else
		if (!om_trial_begin())
			goto rejected;
#endif
#else
		if (deploy_job != 1)
			return;
#endif
		deploy_job = 2;
		deploy_result = 0;
		deadline = sched_ticks() + 15u * 200;
		/* Pin one transport from the binding before any packet is sent.
		 * A missing routed socket must never fall back to Ethernet. */
#if defined(CONFIG_RX_L2) && defined(CONFIG_RX_ROUTED)
		snapshot.mode = RUN.address[0] ? CFG_RX_TFTP : CFG_RX_ETH;
#elif defined(CONFIG_RX_L2)
		snapshot.mode = CFG_RX_ETH;
#else
		snapshot.mode = CFG_RX_TFTP;
#endif
#ifdef CONFIG_RX_L2
		memcpy(l2_peer, RUN.peer, 6);
#endif
#ifdef CONFIG_RX_ROUTED
		uip_ipaddr_copy(local, uip_hostaddr);
#endif
		if (!eligible())
			goto failed;
		memset(&query, 0, sizeof(query));
		memcpy(query.control.mac, uip_ethaddr.addr, 6);
		memcpyc(query.control.p.magic, (const __code uint8_t *)"RTLC", 4);
		query.control.p.version = RC_VERSION;
		query.control.p.kind = RC_REVISION;
#if defined(CONFIG_RX_NETRAM) && !defined(CONFIG_RX_MANAGED)
		query.control.p.seq[1] = 1;
#else
		query.control.p.seq[0] = ++attempt >> 8;
		query.control.p.seq[1] = attempt;
#endif
		memcpyc(query.machine, (const __code uint8_t *)RX_MACHINE, sizeof(RX_MACHINE));
		memcpyc(query.build, (const __code uint8_t *)VERSION_SW, sizeof(VERSION_SW));
#ifdef CONFIG_RX_L2
		if (snapshot.mode == CFG_RX_ETH) {
			l2_send(REQUEST_KIND);
			phase = OFFER;
			return;
		}
#endif
#ifdef CONFIG_RX_ROUTED
		memcpy(query.control.p.reserved, RUN.peer, 6);
		phase = QUERY;
#endif
		return;
	}
	if (phase == DRAIN || !eligible())
		goto failed;
#ifdef CONFIG_RX_NETRAM
	if (phase == CHECK_TARGET) {
		switch (om_trial_step()) {
		case TRIAL_REJECT:
			goto failed;
		case TRIAL_STARTED:
			phase = APPLYING_TARGET;
		}
		return;
	}
#endif
#ifdef CONFIG_RX_L2
	if (snapshot.mode == CFG_RX_ETH) {
		if (phase == OFFER)
			return;
		if (phase == GET)
			retries = 2;
		else if (phase == DATA && (int16_t)(sched_ticks() - retry_at) >= 0) {
			if (!retries)
				goto failed;
			retries--;
			phase = GET;
		}
		if (phase == GET) {
			l2_send(RC_L2_GET);
			retry_at = sched_ticks() + 200;
			phase = DATA;
		}
	}
#endif
#ifdef CONFIG_RX_ROUTED
	if (snapshot.mode == CFG_RX_TFTP) {
		if (phase < RRQ)
			return;
		if (!transfer) {
			transfer = uip_udp_new(&conn->ripaddr, 0);
			if (!transfer)
				goto failed;
		}
		if (phase == FIRST && retries && (int16_t)(sched_ticks() - retry_at) >= 0) {
			retries--;
			phase = RRQ;
		}
	}
#endif
	result = cfg_rx_step();
	if (!result)
		goto failed;
#ifdef CONFIG_RX_ROUTED
	if (snapshot.mode == CFG_RX_TFTP && (int16_t)(sched_ticks() - retry_at) < 0)
		return;
#endif
	if (result == 1)
		return;
	if (phase != VALIDATE || !eligible())
		goto failed;
	deploy_result = result;
	goto release;
failed:
	deploy_result = 0;
release:
#ifdef CONFIG_RX_ROUTED
	if (transfer) {
		uip_udp_remove(transfer);
		transfer = NULL;
	}
#endif
#ifdef CONFIG_RX_NETRAM
	if (deploy_result) {
		cfg_rx_cancel();
		phase = CHECK_TARGET;
		return;
	}
#endif
	if (phase != DRAIN) {
		cfg_rx_cancel();
		phase = DRAIN;
	}
	if (cfg_rx_step())
		return;
#ifdef CONFIG_RX_NETRAM
	om_trial = TRIAL_IDLE;
#ifndef CONFIG_RX_MANAGED
rejected:
#endif
	phase = FINISHED;
	deploy_job = outcome = 10;
#else
	phase = IDLE;
	deploy_job = deploy_result ? 4 : 5;
#endif
}
#endif

void controller_udp(void) __banked
{
	__xdata struct rc_datagram *d = uip_appdata;
	__xdata struct uip_udpip_hdr *h = (__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN];
#ifdef CONFIG_RX_ROUTED
	/* Reject broadcast and inconsistent lengths on both sockets.
	 * eligible() and the trial window also pin the receipt address. */
	if (uip_newdata() && (!h->srcport || h->udplen != HTONS(uip_len + UIP_UDPH_LEN) ||
	    memcmp(h->destipaddr, uip_hostaddr, 4)))
		return;
	if (uip_udp_conn == transfer || (uip_udp_conn == conn &&
	    ((uip_poll() && !queued) || (uip_newdata() && uip_len != sizeof(*d))))) {
		routed_udp();
		return;
	}
#endif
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
		if (uip_len == sizeof(*d) &&
#ifndef CONFIG_RX_ROUTED
		    h->udplen == HTONS(sizeof(*d) + UIP_UDPH_LEN) &&
		    uip_ipaddr_cmpx(h->destipaddr, uip_hostaddr) &&
#endif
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
	if (alive) {
		alive--;
#ifdef CONFIG_RX_NETRAM
		/* Latch the edge here, before a REGISTER ACK can restore alive.
		 * A new operator request clears the latch. */
		if (!alive && om_trial == TRIAL_ACTIVE) {
			om_trial_lost = 1;
			if (om_apply_st == E_CFGAPPLY_CONFIRM) {
				om_confirmed = 0;
				om_job_wake();
			}
		}
#endif
	}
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
