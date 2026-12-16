/* Single cooperative RAM receiver. Caller owns attempt correlation, time and OM exclusion. */
#include "config_rx.h"
#include "rtl837x_common.h"
#include "machine.h"
#include "om_gen.h"
#include "om_strict.h"
#include "crypto/digest.h"
#if CONFIG_LEN > DIGEST_LIMIT
#error "Receiver exceeds digest limit"
#endif

enum { IDLE, RECEIVE, HASH_START, HASHING, CHECK, DRAIN, VALID };
static __xdata uint8_t phase, next, mode;
static __xdata uint16_t total, used, last_start, merged;
static __xdata uint8_t expected[32], actual[32];

uint8_t cfg_rx_begin(const __xdata struct cfg_rx_offer *offer) __banked
{
	if (phase || (offer->mode != CFG_RX_ETH && offer->mode != CFG_RX_TFTP) ||
	    offer->length <= 8 || offer->length > CONFIG_LEN)
		return 0;
	mode = offer->mode;
	next = mode == CFG_RX_TFTP;
	total = offer->length;
	used = 0;
	memcpy(expected, offer->digest, sizeof(expected));
	phase = RECEIVE;
	return 1;
}

__xdata struct cfg_rx_block cfg_rx_in;

uint8_t cfg_rx_data(void) __banked
{
	static __xdata uint16_t n;
	if (!phase || phase == DRAIN || mode != cfg_rx_in.mode)
		return 0;
	n = cfg_rx_in.length;
	if (mode == CFG_RX_TFTP && used && cfg_rx_in.number == next - 1) {
		if (n != used - last_start || (n && !cfg_rx_in.data))
			return 0;
		if (n && memcmp(om_input + last_start, cfg_rx_in.data, n))
			return 0;
		return 1;
	}
	if (phase != RECEIVE || cfg_rx_in.number != next)
		return 0;

	/* used <= total. Only TFTP can reach RECEIVE with no bytes left. */
	if (n != (total - used > 512 ? 512 : total - used) || (n && !cfg_rx_in.data)) {
		phase = IDLE;
		return 0;
	}
	if (n)
		memcpy(om_input + used, cfg_rx_in.data, n);
	last_start = used;
	used += n;
	next++;
	if (n < 512 || (mode == CFG_RX_ETH && used == total))
		phase = HASH_START;
	return 1;
}

void cfg_rx_cancel(void) __banked
{
	/* Once strict work starts, its cursors must run to completion. */
	phase = (phase == CHECK && om_phase) || phase == DRAIN ? DRAIN : IDLE;
}

uint16_t cfg_rx_step(void) __banked
{
	switch (phase) {
	case RECEIVE:
		return OM_MORE;
	case HASH_START:
		if (!digest_begin(om_input, total))
			break;
		phase = HASHING;
		return OM_MORE;
	case HASHING:
		if (digest_step(actual)) {
			if (memcmp(expected, actual, sizeof(actual)))
				break;
			phase = CHECK;
		}
		return OM_MORE;
	case CHECK:
	case DRAIN:
		merged = om_strict_step(total);
		if (merged == OM_MORE)
			return OM_MORE;
		if (!merged || phase == DRAIN)
			break;
		phase = VALID;
		return merged;
	case VALID:
		return merged;
	}
	phase = IDLE;
	return OM_REJECT;
}
