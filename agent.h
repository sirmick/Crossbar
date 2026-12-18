#ifndef RTLPG_AGENT_H
#define RTLPG_AGENT_H
#include "shared/controller.h"
#ifdef CONFIG_RX_NETWORK
void receipt_tick(void) __banked;
uint8_t receipt_ready(void) __banked;
#endif
#if defined(CONFIG_RX_ROUTED) && !defined(M4_LINK)
extern __xdata struct uip_udp_conn * __xdata transfer;
extern __xdata uint8_t rrq_sent;
#endif
void controller_init(void) __banked;
void controller_udp(void) __banked;
void controller_hint(const __xdata uint8_t *data, uint8_t len) __banked;
void controller_rx(void) __banked;
void controller_tick(void) __banked;
uint8_t om_stage_controller(void) __banked;
#endif
