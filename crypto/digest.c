/* SHA-256 over a bounded RAM snapshot. The rolling schedule and
 * working state survive scheduler yields. */
#include "digest.h"

static const DIGEST_RAM uint8_t * DIGEST_RAM src;
static DIGEST_RAM uint16_t length, pos, end;
static DIGEST_RAM uint8_t round_no;
static DIGEST_RAM uint32_t state[8], w[16], v[8], t,x,y;

#define SHA256_SLICED
static uint8_t next_byte(void);
#include "../shared/sha256_core.h"

uint8_t digest_begin(const DIGEST_RAM uint8_t *data, uint16_t size) DIGEST_CALL
{
	uint8_t i;
	end = 0;
	if (size > DIGEST_LIMIT || (!data && size))
		return 0;
	src = data;
	length = size;
	pos = round_no = 0;
	end = (size + 72) & ~63u;
	for (i = 0; i < 8; ++i)
		state[i] = iv[i];
	return 1;
}

/* At most 32768 bits, so the upper six length bytes are zero. */
static uint8_t next_byte(void)
{
	uint16_t n = pos++;
	if (n < length) return src[n];
	if (n == length) return 0x80;
	if (n == end - 2) return length >> 5;
	if (n == end - 1) return length << 3;
	return 0;
}

uint8_t digest_step(DIGEST_RAM uint8_t *out) DIGEST_CALL
{
	uint8_t i;
	if (!end) return 0;
	if (!round_no) {
		for (i = 0; i < 8; ++i)
			v[i] = state[i];
	}
	for (i = 0; i < DIGEST_ROUNDS; ++i) {
		compress_round();
		++round_no;
	}
	if (round_no != 64) return 0;
	round_no = 0;
	for (i = 0; i < 8; ++i)
		state[i] += v[i];
	if (pos != end) return 0;
	end = 0;
	for (i = 0; i < 8; ++i) {
		x = state[i];
		*out++ = x >> 24;
		*out++ = x >> 16;
		*out++ = x >> 8;
		*out++ = x;
	}
	return 1;
}
