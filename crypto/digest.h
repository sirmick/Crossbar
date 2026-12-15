#ifndef RTLPG_DIGEST_H
#define RTLPG_DIGEST_H

#include <stdint.h>

#ifdef __SDCC
#define DIGEST_RAM __xdata
#define DIGEST_CALL __banked
#else
#define DIGEST_RAM
#define DIGEST_CALL
#endif

/* One cooperative caller. Keep input stable until done. A new begin
 * cancels any pending job. Invalid input leaves the engine idle. */
#define DIGEST_LIMIT 4096
#define DIGEST_ROUNDS 8
uint8_t digest_begin(const DIGEST_RAM uint8_t *data, uint16_t size) DIGEST_CALL;

/* Returns 1 and writes 32 big-endian bytes only on the completing step.
 * Supply a valid output buffer on every call. */
uint8_t digest_step(DIGEST_RAM uint8_t *out) DIGEST_CALL;

#endif
