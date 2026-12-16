#ifndef RTLPG_PUBLISH_H
#define RTLPG_PUBLISH_H
#include "publication.h"

/* Private disk format. SHA-256 covers everything after checksum through
 * EOF. Length is implicit in file size. Revision is big endian. */
struct published {
	uint8_t checksum[32], magic[4], binding[32], revision[8];
	uint8_t machine[RC_MACHINE_LEN], build[RC_BUILD_LEN], data[TFTP_LIMIT];
};
#define HEADER_SIZE offsetof(struct published,data)
#define PUBLISHED "published"

size_t publication_pack(struct published *file, const uint8_t mac[6],
                        const uint8_t key[RC_KEY], int l2, uint64_t revision,
                        const char *machine, const char *build,
                        const uint8_t *data, size_t length);
int publication_newer(int dir, uint64_t revision);
#endif
