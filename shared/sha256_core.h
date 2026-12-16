/* Private SHA-256 core. Include in each adapter so the firmware can
 * keep its round and constants in one bank, with no generic pointers. */
#ifndef RTLPG_SHA256_CORE_H
#define RTLPG_SHA256_CORE_H

#include <stdint.h>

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

static uint32_t ror(uint32_t v, uint8_t n)
{
#ifdef __SDCC
	while (n--)
		v = (v >> 1) | (v << 31);
	return v;
#else
	return (v >> n) | (v << (32 - n));
#endif
}

static uint32_t sigma(uint32_t value, uint8_t p, uint8_t q, uint8_t r)
#ifdef __SDCC
__reentrant
#endif
{
	return ror(value,p) ^ ror(value,q) ^ (r ? ror(value,r) : 0);
}

/* The sliced adapter provides persistent XDATA w, v, t, x, y and
 * round_no, and input_word() supplies padded input on demand. The
 * synchronous adapter passes automatic arrays and a padded block.
 * Use stack spills for SDCC rounds and unsigned indices to avoid
 * sign extension on the 8051. The sliced state remains single-job. */
#ifdef SHA256_SLICED
static void compress_round(void)
#ifdef __SDCC
__reentrant
#endif
#else
static void compress_round(uint32_t w[16], uint32_t v[8],
                           uint8_t round_no, const uint8_t block[64])
#endif
{
#ifndef SHA256_SLICED
	uint32_t t, x, y;
#endif
	uint8_t i = round_no, j = i & 15u;
	if (i < 16) {
#ifdef SHA256_SLICED
		w[j] = input_word();
#else
		const uint8_t *p = block + 4 * i;
		w[j] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
		       (uint32_t)p[2] << 8 | p[3];
#endif
	} else {
		x = w[(i-15u)&15u];
		y = w[(i-2u)&15u];
		t = sigma(x,7,18,0) ^ (x>>3);
		t += sigma(y,17,19,0) ^ (y>>10);
		t += w[(i-7u)&15u];
		w[j] += t;
	}
	t = sigma(v[4],6,11,25);
	t += v[6]^(v[4]&(v[5]^v[6]));
	t += v[7];
	t += k[i];
	t += w[j];
	x = sigma(v[0],2,13,22);
	x += (v[0]&v[1])^(v[2]&(v[0]^v[1]));
	for (j = 7; j; --j)
		v[j] = v[j-1u];
	v[4] += t;
	v[0] = t+x;
}

#endif
