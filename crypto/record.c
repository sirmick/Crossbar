/* Isolated M4 record experiment. Use only synthetic bootstrap inputs.
 * Direction and path are bound to separate keys. A single outstanding
 * operation owns the scratch buffers and the cooperative digest engine. */
#include "record.h"
#ifdef __SDCC
#include "rtl837x_common.h"
#else
#include <string.h>
#endif
#define RAM DIGEST_RAM

volatile RAM uint8_t record_job;
RAM uint8_t record_root[16], record_salt[32], record_context[7], record_role;
RAM uint8_t record_frame[PROBE_LIMIT + RECORD_EXTRA];
RAM uint16_t record_len;

enum { EXTRACT, EXPAND_TX, EXPAND_RX, SEAL, OPEN };
static RAM uint8_t state, ready, tx_key[32], rx_key[32];
/* Named so the simulator can exercise the exhaustion boundary. */
RAM uint8_t record_tx[4];
static RAM uint8_t rx[4], i;
#define KDF_INPUT (probe_pad + 64)

/* HKDF-SHA256, one 32-byte expand block per direction. The fixed
 * label includes the protocol version and the suite (ChaCha20-Poly1305). */
static void expand(void)
{
	static const char label[] = "RTLPG-M4-CC";
	enum { PREFIX = sizeof label - 1, DIRECTION = PREFIX + 7, SIZE = DIRECTION + 2 };
#ifdef __SDCC
	memcpyc(KDF_INPUT, (const __code uint8_t *)label, PREFIX);
#else
	memcpy(KDF_INPUT, label, PREFIX);
#endif
	memcpy(KDF_INPUT + PREFIX, record_context, 7);
	KDF_INPUT[DIRECTION] = record_role ^ (state == EXPAND_RX);
	KDF_INPUT[DIRECTION + 1] = 1;
	probe_len = SIZE;
	probe_job = PROBE_HMAC;
}

static uint8_t begin(void)
{
	if (record_job == RECORD_START) {
		if (ready || record_role > 1 || record_context[6] < 1 || record_context[6] > 2)
			return 0;
		memcpy(probe_key, record_salt, 32);
		memcpy(KDF_INPUT, record_root, 16);
		memset(record_root, 0, 16);
		probe_len = 16;
		state = EXTRACT;
		probe_job = PROBE_HMAC;
		return 1;
	}
	if (!ready) return 0;
	if (record_job == RECORD_SEAL) {
		if (record_len > PROBE_LIMIT) return 0;
		/* Reserve before sealing. Refuse wrap without resetting tx. */
		i = 4;
		while (i && record_tx[i-1] == 255) --i;
		if (!i) return 0;
		++record_tx[i-1];
		while (i < 4) record_tx[i++] = 0;
		probe_len = record_len;
		record_frame[0] = 'R';
		record_frame[1] = 4;
		record_frame[2] = probe_len >> 8;
		record_frame[3] = probe_len;
		memcpy(record_frame + 4, record_tx, 4);
		memcpy(probe_key, tx_key, 32);
		state = SEAL;
		probe_job = PROBE_SEAL;
	} else if (record_job == RECORD_OPEN) {
		if (record_len < RECORD_EXTRA || record_len > PROBE_LIMIT + RECORD_EXTRA ||
		    record_frame[0] != 'R' || record_frame[1] != 4 ||
		    memcmp(record_frame + 4, rx, 4) <= 0)
			return 0;
		probe_len = record_len - RECORD_EXTRA;
		if (record_frame[2] != (probe_len >> 8) || record_frame[3] != (uint8_t)probe_len)
			return 0;
		memcpy(probe_tag, record_frame + RECORD_HEADER + probe_len, RECORD_TAG);
		memcpy(probe_key, rx_key, 32);
		state = OPEN;
		probe_job = PROBE_OPEN;
	} else return 0;
	memset(probe_nonce, 0, 8);
	memcpy(probe_nonce + 8, record_frame + 4, 4);
	return 1;
}

#ifdef M4_LINK
void record_forget(void) DIGEST_CALL
{
	ready = record_job = probe_job = 0;
	memset(record_root, 0, 16);
	memset(tx_key, 0, 32);
	memset(rx_key, 0, 32);
	memset(probe_key, 0, 32);
	memset(record_tx, 0, 4);
	memset(rx, 0, 4);
}
#endif

void record_step(void) DIGEST_CALL
{
	if (record_job != RECORD_BUSY) {
		if (!begin()) {
			record_job = RECORD_FAIL;
			return;
		}
		record_job = RECORD_BUSY;
	}
	probe_step();
	if (probe_job == PROBE_BUSY) return;
	if (probe_job != PROBE_DONE) {
		record_job = RECORD_FAIL;
		return;
	}
	switch (state) {
	case EXTRACT:
		memcpy(probe_key, probe_tag, 32);
		state = EXPAND_TX;
		expand();
		return;
	case EXPAND_TX:
		memcpy(tx_key, probe_tag, 32);
		state = EXPAND_RX;
		expand();
		return;
	case EXPAND_RX:
		memcpy(rx_key, probe_tag, 32);
		memset(probe_key, 0, 32);
		memset(probe_tag, 0, 32);
		ready = 1;
		break;
	case OPEN:
		/* No unauthenticated frame can move the receive high-water mark. */
		memcpy(rx, record_frame + 4, 4);
		record_len = probe_len;
		break;
	case SEAL:
		memcpy(record_frame + RECORD_HEADER + probe_len, probe_tag, RECORD_TAG);
		record_len = probe_len + RECORD_EXTRA;
		break;
	}
	record_job = RECORD_DONE;
}
