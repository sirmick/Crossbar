/* Compile-only cost probe. Host supplies one exclusive, writable sector
 * containing the validated merge padded with FF. No device addresses. */
#include "crypto/digest.h"

#define LIMIT 4063
#define BLOCK 64

/* Each I/O phase requests one operation at redo_offset. Programs and
 * compares use 64 bytes except the last scratch program (63) and the
 * separate marker (1). Erases request a whole sector. */
enum {
    IDLE, HASH, CHECK_EMPTY, STAGE, VERIFY_STAGE, MARK, VERIFY_MARKED,
    ERASE_HOME, CHECK_HOME_EMPTY, COPY_HOME, VERIFY_HOME, RETIRE,
    CHECK_RETIRED, DONE, FAULT
};
enum { OK, WAIT, ERROR };

extern DIGEST_RAM uint8_t image[4096];
DIGEST_RAM uint16_t redo_offset;
static DIGEST_RAM uint8_t phase;

/* Zero means denied. Only the synthetic caller can attest all premises. */
uint8_t redo_begin(uint16_t size, uint8_t qualified) DIGEST_CALL
{
    if ((phase != IDLE && phase != DONE) || qualified != 1 ||
        size < 8 || size > LIMIT || !digest_begin(image, LIMIT))
        return 0;
    redo_offset = 0;
    phase = HASH;
    return 1;
}

/* Return next request after consuming the result of the preceding one.
 * HASH is a CPU yield. FAULT latches until external reconciliation. */
uint8_t redo_step(uint8_t result) DIGEST_CALL
{
    if (phase == IDLE || phase >= DONE || result == WAIT)
        return phase;
    if (result != OK)
        return phase = FAULT;
    switch (phase) {
    case HASH:
        if (!digest_step(image + LIMIT))
            return HASH;
        break;
    case ERASE_HOME:
    case RETIRE:
    case MARK:
        break;
    default:
        redo_offset += BLOCK;
        if (redo_offset < 4096)
            return phase;
        if (phase == VERIFY_STAGE) {
            image[4095] = 0;
            redo_offset = 4095;
            return ++phase;
        }
        if (phase == VERIFY_MARKED) {
            uint8_t i;
            for (i = 0; i < 33; ++i)
                image[LIMIT + i] = 0xff;
        }
    }
    redo_offset = 0;
    return ++phase;
}
