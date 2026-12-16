#ifndef RTLPG_PUBLICATION_H
#define RTLPG_PUBLICATION_H
#include "../shared/revision.h"
#include "../shared/tftp.h"
#include <sys/stat.h>

/* Host API. Load one compiler-produced publication from an open private
 * device directory. Return 0 on success, -1 on missing or invalid data. */
struct publication {
	uint8_t machine[RC_MACHINE_LEN], build[RC_BUILD_LEN];
	uint64_t revision;
	uint8_t digest[32], data[TFTP_LIMIT];
	size_t length;
	struct stat stamp;
};
int publication_load(int dir, const uint8_t mac[6], const uint8_t key[RC_KEY],
                     int l2, struct publication *out);
/* 1 only if the loaded private file is still current. Never reload in place. */
int publication_current(int dir, const struct publication *loaded);
#endif
