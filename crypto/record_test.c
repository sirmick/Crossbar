/* Offline pipe driver for host and big-endian QEMU tests. */
#include <stdio.h>
#include "record.h"

static int read_bytes(uint8_t *p, size_t n)
{
	return fread(p, 1, n, stdin) == n;
}

int main(void)
{
	uint8_t len[2];
	for (;;) {
		int cmd = getchar();
		if (cmd == EOF) return ferror(stdin) ? 1 : 0;
		if (cmd == RECORD_START) {
			if (!read_bytes(&record_role, 1) ||
			    !read_bytes(record_root, sizeof record_root) ||
			    !read_bytes(record_salt, sizeof record_salt) ||
			    !read_bytes(record_context, sizeof record_context)) return 1;
		}
		if (!read_bytes(len, 2) || !read_bytes(record_frame, sizeof record_frame)) return 1;
		record_len = len[0] | ((uint16_t)len[1] << 8);
		record_job = cmd;
		for (int i = 0; i < 1024; i++) {
			record_step();
			if (record_job != RECORD_BUSY) break;
		}
		len[0] = record_len;
		len[1] = record_len >> 8;
		if (putchar(record_job) == EOF || fwrite(len, 1, 2, stdout) != 2 ||
		    fwrite(record_frame, 1, sizeof record_frame, stdout) != sizeof record_frame ||
		    fflush(stdout)) return 1;
	}
}
