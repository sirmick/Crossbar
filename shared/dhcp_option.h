#ifndef RTLPG_DHCP_OPTION_H
#define RTLPG_DHCP_OPTION_H
#include <stddef.h>
#include "controller.h"

/* Option 43 value only. IPv4 in wire order, port in host order. */
#define RC_OPTION_LEN 13
struct rc_endpoint {
	uint8_t ip[4];
	uint16_t port;
};

#ifdef __SDCC
#define RC_MEM __xdata
#define RC_INLINE
#else
#define RC_MEM
#define RC_INLINE inline
#endif

static inline uint8_t rc_ip_valid(const RC_MEM uint8_t *ip)
{
	if (!ip[0] || ip[0] == 127 || ip[0] >= 224)
		return 0;
	return 1;
}

/* Caller supplies at least RC_OPTION_LEN bytes. */
static inline uint8_t rc_option_encode(RC_MEM uint8_t *out, const RC_MEM struct rc_endpoint *ep)
{
	if (!rc_ip_valid(ep->ip) || !ep->port)
		return 0;
	out[0] = 1;
	out[1] = 4;
	for (uint8_t i = 0; i < 4; i++)
		out[2+i] = ep->ip[i];
	out[6] = 2;
	out[7] = 2;
	out[8] = ep->port >> 8;
	out[9] = (uint8_t)ep->port;
	out[10] = 3;
	out[11] = 1;
	out[12] = RC_VERSION;
	return RC_OPTION_LEN;
}

/* Only consume ep on success. Unknown suboptions are length-delimited. */
static RC_INLINE uint8_t rc_option_decode(const RC_MEM uint8_t *in, RC_MEM size_t len,
				       RC_MEM struct rc_endpoint * RC_MEM ep)
{
	uint8_t seen = 0;
	ep->port = RC_PORT;
	while (len) {
		uint8_t tag = *in++;
		len--;
		if (!tag)
			continue;
		if (tag == 255)
			break;
		if (!len)
			return 0;
		uint8_t n = *in++;
		if (--len < n)
			return 0;
		switch (tag) {
		case 1:
			if ((seen & 1) || n != 4 || !rc_ip_valid(in))
				return 0;
			seen |= 1;
			for (uint8_t i = 0; i < 4; i++)
				ep->ip[i] = in[i];
			break;
		case 2:
			if ((seen & 2) || n != 2)
				return 0;
			seen |= 2;
			ep->port = ((uint16_t)in[0] << 8) | in[1];
			break;
		case 3:
			if ((seen & 4) || n != 1 || *in != RC_VERSION)
				return 0;
			seen |= 4;
			break;
		}
		in += n;
		len -= n;
	}
	if (!(seen & 1) || !ep->port)
		return 0;
	return 1;
}
#undef RC_MEM
#undef RC_INLINE
#endif
