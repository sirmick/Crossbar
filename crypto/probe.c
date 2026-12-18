/* M4 symmetric primitive size and timing probe. Never handles packets. */
#include "probe.h"
#ifdef __SDCC
#include "rtl837x_common.h"
#else
#include <string.h>
#endif
#define RAM DIGEST_RAM

volatile RAM uint8_t probe_job;
RAM uint8_t probe_key[32], probe_nonce[12], probe_tag[32];
#ifdef M4_RECORD
#include "record.h"
/* The record itself is the AEAD workspace. On open, none of its
 * ciphertext is modified until tag verification completes. */
#define probe_aad record_frame
#define probe_aad_len RECORD_HEADER
#define probe_body (record_frame + RECORD_HEADER)
RAM uint8_t probe_pad[96];
#define pad probe_pad
#else
RAM uint8_t probe_aad[PROBE_AAD], probe_aad_len, probe_body[PROBE_LIMIT];
static RAM uint8_t pad[64 + PROBE_LIMIT];
#endif
RAM uint16_t probe_len;

static RAM uint8_t phase, opening, i, j;
static RAM uint16_t pos;
enum { INNER, OUTER, ENCRYPT, AAD, DATA, LENGTHS, VERIFY, DECRYPT };
/* A fixed 32-byte HMAC key. Keys shorter than 32 bytes can be zero
 * padded by the caller. The digest engine processes eight rounds per step. */
static void hmac_step(void)
{
	if (!digest_step(pad + 64)) return;
	if (phase == INNER) {
		for (i = 0; i < 64; i++) pad[i] ^= 0x36 ^ 0x5c;
		phase = OUTER;
		digest_begin(pad, 96);
	} else {
		memcpy(probe_tag, pad + 64, 32);
		memset(pad, 0, 96);
		probe_job = PROBE_DONE;
	}
}

#ifndef M4_AES
#include "probe_chacha.h"
#else
#include "probe_aes.h"
#endif

void probe_step(void) DIGEST_CALL
{
	if (probe_job != PROBE_BUSY) {
#ifdef M4_RECORD
		if (probe_len > PROBE_LIMIT || (probe_job == PROBE_HMAC && probe_len > 32)) {
#else
		if (probe_len > PROBE_LIMIT || probe_aad_len > PROBE_AAD) {
#endif
			probe_job = PROBE_FAIL;
			return;
		}
		if (probe_job == PROBE_HMAC) {
			memset(pad, 0x36, 64);
			for (i = 0; i < 32; ++i) pad[i] ^= probe_key[i];
#ifndef M4_RECORD
			memcpy(pad + 64, probe_body, probe_len);
#endif
			digest_begin(pad, 64 + probe_len);
			phase = INNER;
		} else if (probe_job == PROBE_SEAL || probe_job == PROBE_OPEN) {
			opening = probe_job == PROBE_OPEN;
			pos = 0;
			aead_init();
			phase = opening ? AAD : ENCRYPT;
		} else return;
		probe_job = PROBE_BUSY;
		return;
	}
	switch (phase) {
	case INNER: case OUTER:
		hmac_step();
		break;
	case ENCRYPT: case DECRYPT:
		if (pos < probe_len) {
			crypt_block();
			break;
		}
		if (phase == DECRYPT) {
			probe_job = PROBE_DONE;
			break;
		}
		pos = 0;
		phase = AAD;
		break;
	case AAD: case DATA:
		if (pos < (phase == AAD ? probe_aad_len : probe_len)) {
			memset(block, 0, 16);
			for (i = 0; i < 16; i++) {
				if (phase == AAD) {
					if (pos == probe_aad_len) break;
					block[i] = probe_aad[pos++];
				} else {
					if (pos == probe_len) break;
					block[i] = probe_body[pos++];
				}
			}
			auth_block();
			break;
		}
		pos = 0;
		++phase;
		break;
	case LENGTHS:
		length_block();
		auth_block();
		phase = VERIFY;
		break;
	case VERIFY:
		finish_tag();
		if (!opening) {
			memcpy(probe_tag, block, 16);
			probe_job = PROBE_DONE;
			break;
		}
		/* No early exit, and no plaintext until the full tag matches. */
		j = 0;
		for (i = 0; i < 16; i++) j |= block[i] ^ probe_tag[i];
		if (j) probe_job = PROBE_FAIL;
		else phase = DECRYPT;
		break;
	}
}
