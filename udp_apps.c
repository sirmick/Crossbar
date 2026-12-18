
#include "uip/uip.h"
#include "udp_apps.h"
#include "agent.h"

void udp_callbacks(void)
{
	if (
#if defined(CONFIG_RX_ROUTED) && !defined(M4_LINK)
	    uip_udp_conn == transfer ||
#endif
	    uip_udp_conn->lport == HTONS(RC_CLIENT_PORT)) {
		controller_udp();
		return;
	}
	dhcp_callback(uip_udp_conn->lport); 	// let the application decide if this is for it or not
	syslog_callback(uip_udp_conn->lport);	// let the application decide if this is for it or not
	dns_callback(uip_udp_conn->lport);
	ntp_callback(uip_udp_conn->lport);
}