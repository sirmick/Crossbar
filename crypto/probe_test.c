/* Pipe adapter for synthetic cross-platform tests. No network or files. */
#include "probe.h"
#include <stdio.h>

static int read_bytes(uint8_t *p, size_t n)
{
	return fread(p, 1, n, stdin) == n;
}

int main(void)
{
	uint8_t header[3];
	for (;;) {
		int cmd = getchar();
		if (cmd == EOF) return ferror(stdin) ? 1 : 0;
		if (!read_bytes(header, 3) ||
		    !read_bytes(probe_key, sizeof probe_key) ||
		    !read_bytes(probe_nonce, sizeof probe_nonce) ||
		    !read_bytes(probe_aad, sizeof probe_aad) ||
		    !read_bytes(probe_body, sizeof probe_body) ||
		    !read_bytes(probe_tag, sizeof probe_tag)) return 1;
		probe_job = (uint8_t)cmd;
		probe_len = header[0] | ((uint16_t)header[1] << 8);
		probe_aad_len = header[2];
		for (int step = 0; step < 1024; step++) {
			probe_step();
			if (probe_job != PROBE_BUSY) break;
		}
		if (probe_job != PROBE_DONE && probe_job != PROBE_FAIL) return 1;
		if (putchar(probe_job) == EOF ||
		    fwrite(probe_body, 1, sizeof probe_body, stdout) != sizeof probe_body ||
		    fwrite(probe_tag, 1, sizeof probe_tag, stdout) != sizeof probe_tag ||
		    fflush(stdout)) return 1;
	}
}
