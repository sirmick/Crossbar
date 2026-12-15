/* SHA-256 over a bounded RAM snapshot. Constants from controller/sha256.c.
 * The rolling schedule and working state survive scheduler yields. */
#include "digest.h"

static const uint32_t iv[8] = {
	0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
	0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19
};
static const uint32_t k[64]={
	0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,
	0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
	0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
	0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
	0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,
	0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
	0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,
	0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
	0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
	0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
	0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,
	0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
	0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,
	0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
	0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
	0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static const DIGEST_RAM uint8_t * DIGEST_RAM src;
static DIGEST_RAM uint16_t length, pos, end;
static DIGEST_RAM uint8_t round_no;
static DIGEST_RAM uint32_t state[8], w[16], v[8], t,x,y;
#define A v[0]
#define B v[1]
#define C v[2]
#define D v[3]
#define E v[4]
#define F v[5]
#define G v[6]
#define H v[7]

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

static uint32_t ror(uint32_t v, uint8_t n)
{
	while (n--)
		v = (v >> 1) | (v << 31);
	return v;
}

static uint32_t sigma(uint32_t value, uint8_t p, uint8_t q, uint8_t r)
#ifdef __SDCC
__reentrant
#endif
{
	return ror(value,p) ^ ror(value,q) ^ (r ? ror(value,r) : 0);
}

static void compress_round(void)
{
	uint8_t i = round_no, j = i & 15;
	if (i < 16) {
		x = next_byte();
		x = (x << 8) | next_byte();
		x = (x << 8) | next_byte();
		w[j] = (x << 8) | next_byte();
	} else {
		x = w[(i-15)&15];
		y = w[(i-2)&15];
		t = sigma(x,7,18,0) ^ (x>>3);
		t += sigma(y,17,19,0) ^ (y>>10);
		w[j] += t + w[(i-7)&15];
	}
	t = sigma(E,6,11,25);
	t += H + (G^(E&(F^G)));
	t += k[i] + w[j];
	x = sigma(A,2,13,22);
	x += (A&B)^(C&(A^B));
	for (j = 7; j; --j)
		v[j] = v[j-1];
	E += t;
	A = t+x;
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
