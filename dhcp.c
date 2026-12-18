/*
 * This is a DHCP client implementation for the RTL837x-based switches
 */

// #define REGDBG
// #define DEBUG

#include <stdint.h>
#include <stddef.h>
#include "rtl837x_sfr.h"
#include "rtl837x_common.h"
#include "debug.h"
#include "dhcp.h"
#include "uip.h"
#include "uip/uip.h"
#include "timer.h"
#include "om_gen.h"
#include "agent.h"

__xdata struct dhcp_state dhcp_state;
static __xdata struct timer dhcp_second;
__xdata uip_ipaddr_t server;

#define DHCP_HW_TYPE_ETH	1

#define DHCP_SUBNET_MASK 	1
#define DHCP_SUBNET_MASK_LEN 	4
#define DHCP_ROUTER	 	3
#define DHCP_ROUTER_LEN 	4
#define DHCP_DNS	 	6
#define DHCP_DNS_LEN	 	4
#define DHCP_BROADCAST 		28
#define DHCP_BROADCAST_LEN	4
#define DHCP_SERVER_ID		54
#define DHCP_SERVER_ID_LEN	4
#define DHCP_MESSAGE_TYPE 	53
#define DHCP_MESSAGE_TYPE_LEN	1
#define DHCP_MESSAGE_DISCOVER	1
#define DHCP_MESSAGE_OFFER	2
#define DHCP_MESSAGE_REQUEST	3
#define DHCP_MESSAGE_ACK	5
#define DHCP_LEASE 		51
#define DHCP_LEASE_LEN		4
#define DHCP_RENEWAL 		58
#define DHCP_RENEWAL_LEN	4
#define DHCP_REBIND 		59
#define DHCP_REBIND_LEN		4
#define DHCP_CLIENT_ID		61
#define DHCP_CLIENT_ID_LEN	7
#define DHCP_HOSTNAME		12
#define DHCP_REQUEST_IP		50
#define DHCP_REQUEST_IP_LEN	4
#define DHCP_VENDOR_INFO 43
#define DHCP_VENDOR_CLASS 60
#define DHCP_PARAMS		55
#define DHCP_PARAM_SUBNET	1
#define DHCP_PARAM_ROUTER	3
#define DHCP_PARAM_DNS		6
#define DHCP_END		255


struct dhcp_pkt {
	uint8_t type;
	uint8_t hw;
	uint8_t hw_len;
	uint8_t hops;
	uint8_t tid[4];
	uint16_t delay;
	uint16_t flags;
	uint8_t client_ip[4];
	uint8_t your_ip[4];
	uint8_t next_server_ip[4];
	uint8_t relay_ip[4];
	uint8_t client_addr[6];
	uint8_t client_pad[10];
	uint8_t server_name[64];
	uint8_t file[128];
	uint8_t cookie[4];
};

#define DHCP_P ((__xdata struct dhcp_pkt *)uip_appdata)
#define DHCP_OPT ((__xdata uint8_t *)(uip_appdata) + sizeof (struct dhcp_pkt))

__xdata uint32_t long_value;


void dhcp_print_ip(__xdata uint8_t *a)
{
	itoa(a[0]); write_char('.');
	itoa(a[1]); write_char('.');
	itoa(a[2]); write_char('.');
	itoa(a[3]);
}


void dhcp_prepare_request(void)
{
	DHCP_P->type = 1;
	DHCP_P->hw = DHCP_HW_TYPE_ETH;
	DHCP_P->hw_len = 6;
	DHCP_P->hops = 0;

	memcpy(DHCP_P->tid, &dhcp_state.transaction_id, 4);
	DHCP_P->delay = HTONS(0);
	DHCP_P->flags = 0;
	// Clear fields client_ip to bootp_file
	memset(DHCP_P->client_ip, 0, 224);
	memcpy(DHCP_P->client_addr, uip_ethaddr.addr, 6);
	DHCP_P->cookie[0] = 0x63;
	DHCP_P->cookie[1] = 0x82;
	DHCP_P->cookie[2] = 0x53;
	DHCP_P->cookie[3] = 0x63;
}


void dhcp_addopt_client_id(void)
{
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_CLIENT_ID;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_CLIENT_ID_LEN;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_HW_TYPE_ETH;
	memcpy(&DHCP_OPT[dhcp_state.opt_ptr], uip_ethaddr.addr, 6);
	dhcp_state.opt_ptr += 6;
}


void dhcp_addopt_hostname(void)
{
	uint8_t len = 0;
	while (hostname[len])
		len++;
	if (!len)
		return;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_HOSTNAME;
	DHCP_OPT[dhcp_state.opt_ptr++] = len;
	memcpy(&DHCP_OPT[dhcp_state.opt_ptr], hostname, len);
	dhcp_state.opt_ptr += len;
}


void dhcp_addopt_request_ip(void)
{
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_REQUEST_IP;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_REQUEST_IP_LEN;
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.current_ip[0];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.current_ip[1];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.current_ip[2];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.current_ip[3];
}


void dhcp_addopt_server_id(void)
{
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_SERVER_ID;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_SERVER_ID_LEN;
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.server[0];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.server[1];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.server[2];
	DHCP_OPT[dhcp_state.opt_ptr++] = dhcp_state.server[3];
}


static void dhcp_finish(void)
{
#ifdef M4_LINK
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_PARAMS;
	DHCP_OPT[dhcp_state.opt_ptr++] = 3;
#else
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_VENDOR_CLASS;
	DHCP_OPT[dhcp_state.opt_ptr++] = sizeof(RC_VENDOR) - 1;
	for (uint8_t i = 0; i < sizeof(RC_VENDOR) - 1; i++)
		DHCP_OPT[dhcp_state.opt_ptr++] = RC_VENDOR[i];
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_PARAMS;
	DHCP_OPT[dhcp_state.opt_ptr++] = 4;
#endif
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_PARAM_SUBNET;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_PARAM_ROUTER;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_PARAM_DNS;
#ifndef M4_LINK
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_VENDOR_INFO;
#endif
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_END;
	while (dhcp_state.opt_ptr < 300 - sizeof(struct dhcp_pkt))
		DHCP_OPT[dhcp_state.opt_ptr++] = 0;
	uip_udp_send(sizeof(struct dhcp_pkt) + dhcp_state.opt_ptr);
}

void dhcp_send_discover(void)
{
	dhcp_prepare_request();

	dhcp_state.opt_ptr = 0;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_TYPE;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_TYPE_LEN;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_DISCOVER;

	dhcp_addopt_client_id();
	dhcp_addopt_request_ip();
	dhcp_addopt_hostname();

	dhcp_finish();
	dhcp_state.state = DHCP_DISCOVER_SENT;
	timer_set(&dhcp_second, SYS_TICK_HZ);
	dhcp_state.dhcp_timer = 30; // Timeout for discover
}


void dhcp_send_request(void)
{
	dhcp_prepare_request();

	dhcp_state.opt_ptr = 0;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_TYPE;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_TYPE_LEN;
	DHCP_OPT[dhcp_state.opt_ptr++] = DHCP_MESSAGE_REQUEST;

	dhcp_addopt_client_id();
	dhcp_addopt_request_ip();
	dhcp_addopt_server_id();
	dhcp_addopt_hostname();

	dhcp_finish();
	dhcp_state.state = DHCP_REQUEST_SENT;
	timer_set(&dhcp_second, SYS_TICK_HZ);
	dhcp_state.dhcp_timer = 30; // Timeout for request
}


/* Validate the whole option envelope before changing any lease fields. */
static uint8_t valid_opts(void)
{
	uint16_t n = uip_len - sizeof(struct dhcp_pkt);
	uint16_t i = 3;
	while (i < n) {
		uint8_t type = DHCP_OPT[i++];
		if (type == DHCP_END)
			return 1;
		if (!type)
			continue;
		if (i == n)
			return 0;
		uint8_t len = DHCP_OPT[i++];
		if (len > n - i)
			return 0;
		i += len;
	}
	return 0;
}

#ifndef M4_LINK
static __xdata uint16_t vendor;
static __xdata uint8_t vendor_size;
#endif

static void parse_opts(void)
{
	uint16_t i = 3;
#ifndef M4_LINK
	vendor = vendor_size = 0;
#endif
	while (DHCP_OPT[i] != DHCP_END) {
		uint8_t type = DHCP_OPT[i++];
		if (!type)
			continue;
		uint8_t len = DHCP_OPT[i++];
		__xdata uint8_t *v = DHCP_OPT + i;
#ifndef M4_LINK
		if (type == DHCP_VENDOR_INFO) {
			vendor_size = vendor ? 0 : len;
			vendor = i;
		} else
#endif
		if (len >= 4) {
			switch (type) {
			case DHCP_SUBNET_MASK: memcpy(dhcp_state.subnet, v, 4); break;
			case DHCP_ROUTER: memcpy(dhcp_state.router, v, 4); break;
			case DHCP_DNS: memcpy(dhcp_state.dns, v, 4); break;
			case DHCP_SERVER_ID: memcpy(dhcp_state.server, v, 4); break;
			case DHCP_BROADCAST: memcpy(dhcp_state.broadcast, v, 4); break;
			case DHCP_LEASE:
			case DHCP_REBIND:
			case DHCP_RENEWAL:
				long_value = 0;
				for (uint8_t k = 0; k < 4; k++)
					long_value = (long_value << 8) | v[k];
				if (type == DHCP_LEASE)
					dhcp_state.lease = long_value;
				else if (type == DHCP_REBIND)
					dhcp_state.rebind = long_value;
				else
					dhcp_state.renewal = long_value;
				break;
			}
		}
		i += len;
	}
}

static void reset_lease_timing(void)
{
	dhcp_state.lease = 0;
	dhcp_state.renewal = 0;
	dhcp_state.rebind = 0;
	dhcp_state.dhcp_timer = 0;
}

void parse_dhcp(void)
{
	/* uIP derives uip_len from the IP header. Require UDP to cover
	 * exactly that payload before consuming any DHCP fields. */
	__xdata struct uip_udpip_hdr *h = (__xdata struct uip_udpip_hdr *)&uip_buf[UIP_LLH_LEN];
	if (h->udplen != HTONS(uip_len + UIP_UDPH_LEN) ||
	    uip_len < sizeof(struct dhcp_pkt) + 4 ||
	    DHCP_P->type != 2 || DHCP_P->hw != DHCP_HW_TYPE_ETH || DHCP_P->hw_len != 6 ||
	    memcmp(DHCP_P->client_addr, uip_ethaddr.addr, 6) ||
	    memcmp(DHCP_P->tid, &dhcp_state.transaction_id, 4) || !valid_opts())
		return;
	if (DHCP_P->cookie[0] != 0x63 || DHCP_P->cookie[1] != 0x82 || DHCP_P->cookie[2] != 0x53 || DHCP_P->cookie[3] != 0x63)
		return;

	dhcp_state.opt_ptr = 0;
	if (DHCP_OPT[dhcp_state.opt_ptr++] != DHCP_MESSAGE_TYPE || DHCP_OPT[dhcp_state.opt_ptr++] != DHCP_MESSAGE_TYPE_LEN)
		return;
	if (dhcp_state.state == DHCP_DISCOVER_SENT && DHCP_OPT[dhcp_state.opt_ptr] == DHCP_MESSAGE_OFFER) {
		dhcp_state.opt_ptr++;
		dhcp_state.current_ip[0] = DHCP_P->your_ip[0];
		dhcp_state.current_ip[1] = DHCP_P->your_ip[1];
		dhcp_state.current_ip[2] = DHCP_P->your_ip[2];
		dhcp_state.current_ip[3] = DHCP_P->your_ip[3];
		parse_opts();
		print_string("DHCP offer received for IP "); dhcp_print_ip(dhcp_state.current_ip);
		write_char('\n');
		dhcp_send_request();
	} else if (dhcp_state.state == DHCP_REQUEST_SENT && DHCP_OPT[dhcp_state.opt_ptr++] == DHCP_MESSAGE_ACK) {
		/* Only this ACK supplies lease times, never an earlier offer or ACK. */
		reset_lease_timing();
		parse_opts();
#ifndef M4_LINK
		controller_hint(DHCP_OPT + vendor, vendor_size);
#endif
		print_string("DHCP ACK, our IP is "); dhcp_print_ip(dhcp_state.current_ip);
		write_char('\n');
		print_string("DHCP netmask "); dhcp_print_ip(dhcp_state.subnet);
		write_char('\n');
		print_string("DHCP gateway "); dhcp_print_ip(dhcp_state.router);
		write_char('\n');
		print_string("DHCP lease-time ");
		print_long(dhcp_state.lease);
		write_char('\n');
		uip_ipaddr(&uip_hostaddr, dhcp_state.current_ip[0], dhcp_state.current_ip[1], dhcp_state.current_ip[2], dhcp_state.current_ip[3]);
		uip_ipaddr(&uip_draddr, dhcp_state.router[0], dhcp_state.router[1], dhcp_state.router[2], dhcp_state.router[3]);
		uip_ipaddr(&uip_netmask, dhcp_state.subnet[0], dhcp_state.subnet[1], dhcp_state.subnet[2], dhcp_state.subnet[3]);
		/* T1 is optional. Without it the renewal time stays zero, which
		 * makes dhcp_timer zero, and the callback then sends a REQUEST on
		 * every pass through LEASING: client and server trade REQUEST and
		 * ACK as fast as the round trip allows. RFC 2131 has the client
		 * renew at half the lease when the server does not say, and if
		 * there is no lease either, pick something rather than zero. Only
		 * filled in when absent, so a server that asks for a short renewal
		 * still gets it. */
		if (!dhcp_state.renewal)
			dhcp_state.renewal = dhcp_state.lease / 2;
		if (!dhcp_state.renewal)
			dhcp_state.renewal = 60;
		/* REQUEST_SENT also covers T1 retries. Keep using the leased
		 * source for them until a new acquisition starts. */
		dhcp_state.conn->zero_src = 0;
		dhcp_state.state = DHCP_LEASING;
		timer_set(&dhcp_second, SYS_TICK_HZ);
		dhcp_state.dhcp_timer = dhcp_state.renewal > 0xffff ? 0xffff : dhcp_state.renewal;
	}
}


void dhcp_start(void) __banked
{
	/* Starting twice would leave the first socket bound: uip_udp_new() takes
	 * the next free slot while the old one keeps port 68, and dhcp_callback()
	 * matches on that port rather than on the connection, so every leftover
	 * runs the state machine too and the timers count down once per socket. */
	if (dhcp_state.state != DHCP_OFF)
		dhcp_stop();
	reset_lease_timing();
	uip_ipaddr(server, 255,255,255,255);
	dhcp_state.conn = uip_udp_new(&server, HTONS(DHCPC_SERVER_PORT));
	dhcp_state.current_ip[0] = dhcp_state.current_ip[1] = dhcp_state.current_ip[2] = dhcp_state.current_ip[3] = 0;
	if(dhcp_state.conn) {
		dhcp_state.conn->zero_src = 1;
		uip_udp_bind(dhcp_state.conn, HTONS(DHCPC_CLIENT_PORT));
	} else {
		dbg_string("dhcp_start failed to set up socket\n");
		return;
	}
	get_random_32();
	// Workaround SDCC bug 4070: dhcp_state.transaction_id = SFR_DATA_U32;
	__xdata uint8_t *tid = (__xdata uint8_t *)&dhcp_state.transaction_id;
	*tid++ = SFR_DATA_24;
	*tid++ = SFR_DATA_16;
	*tid++ = SFR_DATA_8;
	*tid = SFR_DATA_0;
	dhcp_state.state = DHCP_START;
}


void dhcp_stop(void) __banked
{
#ifndef M4_LINK
	controller_hint(NULL, 0);
#endif
	uip_udp_remove(dhcp_state.conn);
	dhcp_state.state = DHCP_OFF;
}


void dhcp_callback(uint16_t lport) __banked
{
	if (lport != HTONS(DHCPC_CLIENT_PORT)) // Is this call for us? If not, ignore it
		return;
	if (!dhcp_state.state)
		return;
	if (uip_closed()) {
		print_string("Closed\n");
		return;
	} else if (uip_newdata()) {
		parse_dhcp();
	} else {
		if (dhcp_state.state == DHCP_START) {
			dhcp_send_discover();
		} else if (timer_expired(&dhcp_second)) {
			timer_reset(&dhcp_second);
			dhcp_state.dhcp_timer--;
		}
		if (!dhcp_state.dhcp_timer) {
			switch (dhcp_state.state) {
			case DHCP_DISCOVER_SENT:
				dhcp_send_discover();
				break;
			case DHCP_LEASING:
			case DHCP_REQUEST_SENT:
				dhcp_send_request();
				break;
			default:
				print_string("UNKNOWN STATE\n");
			}
		}
	}

	// By default we do not send anything out
	uip_len = 0;
}


/* state.mgmt (schema/state_mgmt.py): the address in use, and DHCP's */
#define M	om_st.mgmt
/* state.mgmt.dhcp.state's words are the DHCP_* states (a negative size if not) */
typedef char dhcpst_is_state[E_DHCPST_OFF == DHCP_OFF && E_DHCPST_START == DHCP_START &&
			     E_DHCPST_DISCOVER == DHCP_DISCOVER_SENT && E_DHCPST_REQUEST == DHCP_REQUEST_SENT &&
			     E_DHCPST_LEASING == DHCP_LEASING ? 1 : -1];

uint8_t om_get_mgmt(uint8_t idx) __banked
{
	(void)idx;
	memcpy(M.ip, uip_hostaddr, 4);
	memcpy(M.netmask, uip_netmask, 4);
	memcpy(M.gateway, uip_draddr, 4);
	M.dhcp_state = dhcp_state.state;
	M.dhcp_renew_s = dhcp_state.state ? dhcp_state.dhcp_timer : 0;
	memcpy(M.dhcp_server, dhcp_state.server, 4);
	return OM_OK;
}
