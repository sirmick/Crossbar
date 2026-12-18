#ifndef RTLPG_CRYPTO_PROBE_H
#define RTLPG_CRYPTO_PROBE_H
#include "digest.h"

/* Offline known-answer tests only. One owner, including the digest engine.
 * Only the caller supplies the key and unique nonce. Do not change any
 * inputs or consume the result until DONE. Lengths are public. */
#define PROBE_LIMIT 512
#define PROBE_AAD 64
enum { PROBE_IDLE, PROBE_SEAL, PROBE_OPEN, PROBE_HMAC, PROBE_BUSY,
       PROBE_DONE, PROBE_FAIL };
extern volatile DIGEST_RAM uint8_t probe_job;
extern DIGEST_RAM uint8_t probe_key[32], probe_nonce[12], probe_tag[32];
#ifdef M4_RECORD
/* Space for the 64-byte HMAC pad and one short extract/expand input. */
extern DIGEST_RAM uint8_t probe_pad[96];
#else
extern DIGEST_RAM uint8_t probe_aad[PROBE_AAD], probe_aad_len, probe_body[PROBE_LIMIT];
#endif
extern DIGEST_RAM uint16_t probe_len;
void probe_step(void) DIGEST_CALL;
#endif
