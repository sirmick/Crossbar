#ifndef RTLPG_COMPILE_H
#define RTLPG_COMPILE_H
#include <stdint.h>
#include <stdio.h>

/* Single-shot compiler. The returned image has process lifetime. */
const uint8_t *compile_config(const char *machine, FILE *in, size_t *size);
#endif
