#ifndef CONFIG_RX_H
#define CONFIG_RX_H
#include <stdint.h>

/* Host-order synthetic inputs, never cast from wire bytes. */
#define CFG_RX_ETH 1
#define CFG_RX_TFTP 2
struct cfg_rx_offer {
	uint8_t mode;
	uint16_t length;
	uint8_t digest[32];
};
struct cfg_rx_block {
	uint8_t mode;
	uint16_t number, length;
	const __xdata uint8_t *data;
};

uint8_t cfg_rx_begin(const __xdata struct cfg_rx_offer *offer) __banked;
/* One means accepted (ACK for TFTP), including an identical TFTP repeat.
 * Zero means ignore or failed transfer. Poll cfg_rx_step for completion. */
extern __xdata struct cfg_rx_block cfg_rx_in;
uint8_t cfg_rx_data(void) __banked;
void cfg_rx_cancel(void) __banked;
/* As om_strict_step: 0 failed/idle, 1 pending, >=8 merged size.
 * Cancel even a success to release it. Drain pending cancellation to 0. */
uint16_t cfg_rx_step(void) __banked;
#endif
