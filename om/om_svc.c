/*
 * om_svc.c - the management interface and the network services for the
 * object model (schema/mgmt.py, dns.py, ntp.py, syslog.py, web.py): apply
 * their config. What the old ip, gw, netmask, vlan N mgmt, dns server, ntp,
 * syslog, passwd and session commands did; ntp and syslog stop, take the
 * fields, start if enabled; a new password logs every session out.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "rtl837x_common.h"
#include "syslog.h"
#include "dns.h"
#include "ntp.h"
#include "httpd/sessions.h"
#include "dhcp.h"
#include "rtl837x_port.h"
#include "uip/uip.h"
#include "om_gen.h"
#include "om_strict.h"

extern __xdata char passwd[21];
extern __xdata uint16_t session_timeout;
extern __xdata uint16_t management_vlan;
extern __xdata struct dhcp_state dhcp_state;
extern __xdata struct uip_eth_addr uip_ethaddr;

/* mgmt: the L2 entry to the new VLAN; static: the addresses (DHCP stopped);
 * dhcp: (re)started when it comes on or the VLAN moves */
uint8_t om_apply_mgmt(uint8_t idx) __banked
{
	(void)idx;
	if (cfg_run.mgmt.vlan != management_vlan) {
		port_l2_static_mgmt(uip_ethaddr.addr, management_vlan, true);
		management_vlan = cfg_run.mgmt.vlan;
		port_l2_static_mgmt(uip_ethaddr.addr, management_vlan, false);
		if (cfg_run.mgmt.mode == E_MGMTMODE_DHCP)
			dhcp_start();
	}
	if (cfg_run.mgmt.mode == E_MGMTMODE_STATIC) {
		if (dhcp_state.state != DHCP_OFF)
			dhcp_stop();
		memcpy(uip_hostaddr, cfg_run.mgmt.ip, 4);
		memcpy(uip_netmask, cfg_run.mgmt.netmask, 4);
		memcpy(uip_draddr, cfg_run.mgmt.gateway, 4);
	} else if (dhcp_state.state == DHCP_OFF) {
		dhcp_start();
	}
	return OM_OK;
}

uint8_t om_check_mgmt(uint8_t idx) __banked
{
	(void)idx;
	if (!om_vlan_known(OM_CHECK_CFG.mgmt.vlan)) {
		if (om_booting) {	/* boot: answer on any VLAN rather than lose the address */
			OM_CHECK_CFG.mgmt.vlan = 0;
			om_boot_note(OM_E_MGMT_VLAN_ANY);
			return OM_OK;
		}
		om_fail(OM_E_MGMT_VLAN);
		return OM_ERR;
	}
	return OM_OK;
}

uint8_t om_do_mgmt_dhcp_renew(uint8_t idx) __banked
{
	(void)idx;
	if (cfg_run.mgmt.mode != E_MGMTMODE_DHCP) {
		om_fail(OM_E_MGMT_STATIC);
		return OM_ERR;
	}
	dhcp_start();
	return OM_OK;
}

uint8_t om_apply_syslog(uint8_t idx) __banked
{
	(void)idx;
	if (syslog_state.enabled)
		syslog_stop();
	memcpy(syslog_state.server_ip, cfg_run.syslog.server, 4);
	syslog_state.server_port = cfg_run.syslog.port;
	if (cfg_run.syslog.enabled)
		syslog_start();
	return OM_OK;
}

/* server1, server2: dns_state.server[2][4] (SDCC's _Static_assert only warns) */
typedef char dns_fits[offsetof(struct cfg_dns, server2) == 4 && sizeof(struct cfg_dns) == 8 ? 1 : -1];

uint8_t om_apply_dns(uint8_t idx) __banked
{
	(void)idx;
	memcpy(dns_state.server, &cfg_run.dns, 8);
	return OM_OK;
}

typedef char ntp_fits[sizeof(cfg_run.ntp.server) == sizeof(ntp_state.server) &&
		      E_DST_EU == NTP_DST_EU && E_DST_US == NTP_DST_US ? 1 : -1];

uint8_t om_apply_ntp(uint8_t idx) __banked
{
	(void)idx;
	ntp_stop();
	memcpy(ntp_state.server, cfg_run.ntp.server, sizeof(ntp_state.server));
	ntp_state.interval = cfg_run.ntp.interval_min;
	ntp_state.offset = cfg_run.ntp.timezone;
	ntp_state.dst = cfg_run.ntp.dst;
	if (cfg_run.ntp.enabled)
		ntp_start();
	return OM_OK;
}

uint8_t om_do_ntp_sync(uint8_t idx) __banked
{
	(void)idx;
	if (!cfg_run.ntp.enabled) {
		om_fail(OM_E_NTP_OFF);
		return OM_ERR;
	}
	ntp_start();
	return OM_OK;
}

typedef char web_fits[sizeof(cfg_run.web.password) == sizeof(passwd) ? 1 : -1];

uint8_t om_apply_web(uint8_t idx) __banked
{
	(void)idx;
	session_timeout = cfg_run.web.session_timeout_s;
	if (memcmp(passwd, cfg_run.web.password, sizeof(passwd))) {
		memcpy(passwd, cfg_run.web.password, sizeof(passwd));
		session_init();		/* the old password's logins end */
	}
	return OM_OK;
}
