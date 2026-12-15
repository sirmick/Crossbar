/* Include after om_gen.h. Only check handlers use OM_CHECK_CFG. */
#ifndef OM_STRICT_H
#define OM_STRICT_H
#if OM_STRICT
#include "layout.h"
extern __xdata struct cfg om_stage;
extern __xdata uint8_t om_phase;
#define OM_CHECK_CFG (*(om_phase ? &om_stage : &cfg_cand))

/* Exclusive OM job, from idle through completion. Keep input and running
 * immutable. Pass the same total byte count on every step. Only a result
 * >= 8 makes om_stage valid and gives its merged startup size. */
extern __xdata uint8_t om_input[CONFIG_LEN];
#define OM_REJECT 0
#define OM_MORE 1
uint16_t om_strict_step(uint16_t total) __banked;
#else
#define OM_CHECK_CFG cfg_cand
#endif
#endif
