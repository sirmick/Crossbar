/* RFC 8439. Private to probe.c, so the 8051 can use direct calls. */
static RAM uint8_t block[16], r[16], s[16], h[17], product[34];
static RAM uint16_t carry;
#ifdef __SDCC
/* chacha_8051.asm pins DPTR's high byte. The working state and input
 * words occupy the first two 64-byte ranges of the same aligned page. */
__xdata uint8_t __at(0xbf00) chacha20[128];
void chacha_20(void);
void chacha_update(void);
#define stream chacha20
static void chacha_block(void)
{
	memcpy(chacha20, chacha20 + 64, 64);
	chacha_20();
	chacha_update();
}
#else
static uint8_t stream[64], input[64];

static uint32_t rol(uint32_t v, unsigned n)
{
	return (v << n) | (v >> (32 - n));
}

static void qr(uint32_t *v, int a, int b, int c, int d)
{
	v[a] += v[b]; v[d] = rol(v[d] ^ v[a], 16);
	v[c] += v[d]; v[b] = rol(v[b] ^ v[c], 12);
	v[a] += v[b]; v[d] = rol(v[d] ^ v[a], 8);
	v[c] += v[d]; v[b] = rol(v[b] ^ v[c], 7);
}

static void chacha_block(void)
{
	uint32_t x[16] = {0}, v[16];
	for (int n = 0; n < 64; n++)
		x[n/4] |= (uint32_t)input[n] << (8 * (n%4));
	memcpy(v, x, sizeof x);
	for (int round = 0; round < 10; round++) {
		for (int n = 0; n < 4; ++n) qr(v, n, n+4, n+8, n+12);
		for (int n = 0; n < 4; ++n)
			qr(v, n, 4+(n+1)%4, 8+(n+2)%4, 12+(n+3)%4);
	}
	for (int n = 0; n < 64; ++n)
		stream[n] = (uint8_t)((x[n/4]+v[n/4]) >> (8*(n%4)));
}
#endif

static void aead_init(void)
{
#ifdef __SDCC
	/* The existing assembly takes big-endian words and serializes LE. */
	memcpyc(chacha20 + 64, (const __code uint8_t *)"apxe3 dnyb-2k et", 16);
	for (i = 0; i < 32; ++i) chacha20[80+i] = probe_key[i^3];
	memset(chacha20 + 112, 0, 4);
	for (i = 0; i < 12; ++i) chacha20[116+i] = probe_nonce[i^3];
#else
	memcpy(input, "expand 32-byte k", 16);
	memcpy(input + 16, probe_key, 32);
	memset(input + 48, 0, 4);
	memcpy(input + 52, probe_nonce, 12);
#endif
	chacha_block();
	memcpy(r, stream, 16);
	memcpy(s, stream + 16, 16);
	for (i = 3; i < 16; i += 4) r[i] &= 15;
	for (i = 4; i < 16; i += 4) r[i] &= 252;
	memset(h, 0, sizeof h);
}

static void crypt_block(void)
{
	/* A bounded probe has at most eight payload blocks. */
#ifdef __SDCC
	++chacha20[115];
#else
	++input[48];
#endif
	chacha_block();
	for (i = 0; i < 64 && pos < probe_len; ++i) probe_body[pos++] ^= stream[i];
}

/* Radix 256. Every AEAD block, including each padded tail, is 16 bytes.
 * All partial products fit in 16 bits: 255*255 + 255 + 255 <= 65535. */
static void auth_block(void)
{
	carry = 0;
	for (i = 0; i < 16; ++i) {
		carry += (uint16_t)h[i] + block[i];
		h[i] = (uint8_t)carry;
		carry >>= 8;
	}
	h[16] += 1 + (uint8_t)carry;
	memset(product, 0, sizeof product);
	for (i = 0; i < 17; ++i) {
		carry = 0;
		for (j = 0; j < 16; ++j) {
			carry += (uint16_t)h[i] * r[j] + product[i+j];
			product[i+j] = (uint8_t)carry;
			carry >>= 8;
		}
		product[i+16] = (uint8_t)carry;
	}
	/* Fold the upper bits at bit 130 with 2^130 = 5 mod p.
	 * h before multiplication < 2^131, clamped r < 2^124.
	 * The first fold is < 2^131, so a second adds at most 5. */
	carry = 0;
	for (i = 0; i < 17; ++i) {
		uint8_t high = (product[16+i] >> 2) | (product[17+i] << 6);
		carry += (uint16_t)high * 5 + (i == 16 ? product[i] & 3 : product[i]);
		h[i] = (uint8_t)carry;
		carry >>= 8;
	}
	carry = (h[16] >> 2) * 5;
	h[16] &= 3;
	for (i = 0; i < 17; ++i) {
		carry += h[i];
		h[i] = (uint8_t)carry;
		carry >>= 8;
	}
}

static void length_block(void)
{
	memset(block, 0, sizeof block);
	block[0] = probe_aad_len;
	block[8] = (uint8_t)probe_len;
	block[9] = probe_len >> 8;
}

static void finish_tag(void)
{
	/* Adding 5 carries out of bit 129 exactly when h >= p.
	 * Only the low 128 bits of (h mod p) + s are needed. */
	carry = 5;
	for (i = 0; i < 16; ++i) carry = (carry + h[i]) >> 8;
	carry = (carry + h[16]) >> 2;
	carry *= 5;
	for (i = 0; i < 16; ++i) {
		carry += (uint16_t)h[i] + s[i];
		block[i] = (uint8_t)carry;
		carry >>= 8;
	}
}
