#ifndef RTLPG_AGENT_H
#define RTLPG_AGENT_H
#include "shared/controller.h"
void controller_init(void) __banked;
void controller_rx(void) __banked;
void controller_tick(void) __banked;
uint8_t om_stage_controller(void) __banked;
#endif
