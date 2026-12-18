#ifndef RTLPG_RECORD_H
#define RTLPG_RECORD_H
#include "probe.h"
#ifndef M4_RECORD
#error "Only build the record experiment with M4_RECORD"
#endif

/* Isolated measurement, never a wire command dispatcher. One owner,
 * one bootstrap per fresh instance. Treat the mailbox as immutable until
 * DONE or FAIL. No delivery, entropy or persistence in this layer. */
enum { RECORD_IDLE, RECORD_START, RECORD_SEAL, RECORD_OPEN, RECORD_BUSY,
       RECORD_DONE, RECORD_FAIL };
#define RECORD_HEADER 8
#define RECORD_TAG 16
#define RECORD_EXTRA (RECORD_HEADER + RECORD_TAG)
extern volatile DIGEST_RAM uint8_t record_job;
/* Local bootstrap inputs only. role 0 switch, 1 controller. Fresh salt
 * = switch random || controller random, 16 bytes each. Context = switch
 * MAC || transport (1 Ethernet, 2 UDP). Never repeat a salt with a key. */
extern DIGEST_RAM uint8_t record_root[16], record_salt[32], record_context[7], record_role;
/* Seal: plaintext at +8 and plaintext length. Open: entire frame and
 * frame length. Success reverses the layout. Failure leaves input intact. */
extern DIGEST_RAM uint8_t record_frame[PROBE_LIMIT + RECORD_EXTRA];
extern DIGEST_RAM uint16_t record_len;
#ifdef M4_LINK
/* Caller must supply new local freshness before starting again. */
void record_forget(void) DIGEST_CALL;
#endif
void record_step(void) DIGEST_CALL;
#endif
