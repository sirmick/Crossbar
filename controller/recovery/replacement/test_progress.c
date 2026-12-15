/* Host only. Exercise real compact boot0 and update_apply with synthetic NOR. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "layout.h"
#include "update_apply.h"
#include "update_shim.h"

_Static_assert(UPDATE_PROGRESS == 0x7e000, "audit address changed");
_Static_assert(UPLOAD_START + IMAGE_SIZE == LDR_STAGE, "compact staging");
_Static_assert(LDR_STAGE + LDR_LOADER_LEN == UPDATE_PROGRESS, "loader end");
_Static_assert(UPDATE_PROGRESS + FD_SECTOR_SIZE == CONFIG_START, "home");

/* During either a torn program from blank or a torn erase to blank,
 * every one bit of the final programmed value must still be a one. */
static int reachable(const char *programmed, const char *observed)
{
	for (unsigned i = 0; i < 4; i++)
		if ((programmed[i] & observed[i]) != programmed[i])
			return 0;
	return 1;
}

static void check_markers(void)
{
	const char *rc = "\0RC1";
	const char *legacy[] = {"UPD1", "CNV1"};
	for (unsigned i = 0; i < 2; i++) {
		assert(!reachable(rc, legacy[i]));
		assert(!reachable(legacy[i], rc));
		assert(reachable("\0\0\0\0", legacy[i]));
	}
	/* With RTLB absent a false UPD1 would reach boot_copy's first erase. */
	fd_init(&g_flash, 0x80000);
	fd_fail_after(&g_flash, 1);
	for (unsigned b = 0; b < 256; b++) {
		if ((b & 'R') != 'R')
			continue;
		memcpy(g_flash.mem + UPDATE_PROGRESS, "UPD1", 4);
		g_flash.mem[UPDATE_PROGRESS + 1] = b;
		assert(b != 'P' && b != 'N');
		assert(!resume_run() && !g_flash.powercut);
	}
	assert(!g_flash.erases && !g_flash.writes);
	fd_free(&g_flash);
}

static void check_update(uint32_t size)
{
	fd_init(&g_flash, size);
	uint8_t *p = g_flash.mem + UPDATE_PROGRESS;
	uint8_t *meta = g_flash.mem + LDR_META;
	uint8_t *image = g_flash.mem + UPLOAD_START;
	static uint8_t expected[IMAGE_SIZE], startup[FD_SECTOR_SIZE];
	for (unsigned i = 0; i < sizeof startup; ++i)
		startup[i] = (uint8_t)(i ^ (i >> 8));
	fd_load(&g_flash, CONFIG_START, startup, sizeof startup);
	for (unsigned i = 0; i < IMAGE_SIZE; i += FD_SECTOR_SIZE)
		image[i + 7] = (uint8_t)(i / FD_SECTOR_SIZE);
	image[0] = 0;
	image[1] = 0x40;
	uint16_t crc = crc16_host_buf(image, IMAGE_SIZE - 2) ^ 0xffff;
	image[IMAGE_SIZE - 2] = (uint8_t)crc;
	image[IMAGE_SIZE - 1] = crc >> 8;
	assert(crc16_host_buf(image, IMAGE_SIZE) == 0xb001);

	memcpy(expected, image, sizeof expected);

	/* Only the metadata prefix exists. Loader, slot and layout are blank. */
	memcpy(meta, "RTLB", 4);
	memcpy(p, "UPD1", 4);
	assert(!resume_run());
	memcpy(p, "\0RC1", 4);
	p[FD_SECTOR_SIZE - 1] = 0;
	assert(!update_run() && has_loader);
	assert(!g_flash.erases && !g_flash.writes);

	/* Without the prefix, an accepted loaderless update erases scratch
	 * and arms UPD1. Interrupt before the first destination erase. */
	memset(meta, 0xff, 4);
	fd_fail_after(&g_flash, 2);
	assert(!update_run() && g_flash.powercut && !has_loader);
	assert(!memcmp(p, "UPD1", 4) && p[FD_SECTOR_SIZE - 1] == 0xff);
	assert(g_flash.erases == 1 && g_flash.writes == 1);
	fd_fail_after(&g_flash, -1);
	assert(resume_run());
	assert(!memcmp(g_flash.mem, expected, sizeof expected));
	assert(!memcmp(g_flash.mem + CONFIG_START, startup, sizeof startup));
	assert(!g_flash.wrapped_ops && !g_flash.wrote_without_erase);
	for (unsigned i = 0; i < FD_SECTOR_SIZE; i++)
		assert(p[i] == 0xff);
	fd_free(&g_flash);
}

int main(void)
{
	check_markers();
	check_update(0x80000);
	check_update(0x200000);
	puts("PASS compact markers, RTLB shortcut, loaderless arm and resume");
	return 0;
}
