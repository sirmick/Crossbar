/* Host only. Include the shim for its reset jump target and httpd for
 * the private page state. No connection or scheduler is involved. */
#include <assert.h>
#include "test/update_shim.c"

static unsigned empty_calls;
static void observe_write(uint8_t *data)
{
	if (!flash_region.len)
		empty_calls++;
	flash_write_bytes(data);
}

#define flash_write_bytes observe_write
#include "httpd/httpd.c"
#undef flash_write_bytes
#include "machine.h"

const struct machine machine = {0};
uint32_t fl_addr;

uint16_t strtox(uint8_t *dst, const char *s)
{
	memcpy(dst, s, strlen(s) + 1);
	return strlen(s);
}

static void check_tail(void)
{
	upload_end = LDR_STAGE + LDR_LOADER_LEN;
	verify_crc = 1;
	for (unsigned n = 1; n < FLASH_PAGE_SIZE; n++) {
		uptr = upload_end - FLASH_PAGE_SIZE;
		memset(g_flash.mem + uptr, 0xff, FLASH_PAGE_SIZE);
		up_r = UP_END;
		write_len = n;
		memset(flash_buf, 0x55, write_len);
		assert(upload_prog() == UP_VERIFY);
		assert(uptr == upload_end - FLASH_PAGE_SIZE + n);
		assert(g_flash.mem[uptr - 1] == 0x55 && g_flash.mem[uptr] == 0xff);
		assert(!g_flash.erases);
	}

	/* Empty final fragment after a complete last page. The shim issues
	 * no NOR ops for zero bytes. Observe the firmware call separately. */
	uptr = upload_end;
	up_r = UP_END;
	flash_region.addr = 0;
	unsigned writes = g_flash.writes;
	empty_calls = 0;
	assert(upload_prog() == UP_VERIFY);
	assert(empty_calls == 1 && flash_region.addr == upload_end && !flash_region.len);
	assert(g_flash.writes == writes && !g_flash.erases);
}

static void check_conversion(uint32_t size)
{
	fd_init(&g_flash, size);
	uint8_t *mem = g_flash.mem;
	uint8_t *progress = mem + UPDATE_PROGRESS;
	uint8_t *stage = mem + LDR_STAGE;
	uint32_t scratch = size == 0x80000 ? UPDATE_PROGRESS : 0x100000;
	memset(mem + CONFIG_START, 0xa5, FD_SECTOR_SIZE);
	memset(mem + scratch, 0x33, FD_SECTOR_SIZE);
	check_tail();
	assert(mem[scratch] == 0x33);

	/* Synthetic layout-correct loader, no executable code. */
	memset(stage, 0x66, LDR_LOADER_LEN);
	stage[0] = 0;
	stage[1] = 0x40;
	memcpy(stage + LDR_LOADER_LEN - 6, "LDR", 3);
	stage[LDR_LOADER_LEN - 3] = LDR_LAYOUT;
	uint16_t crc = crc16_host_buf(stage, LDR_LOADER_LEN - 2) ^ 0xffff;
	stage[LDR_LOADER_LEN - 2] = crc;
	stage[LDR_LOADER_LEN - 1] = crc >> 8;
	loader_convert_arm();
	assert(!memcmp(progress, "CNV1", 4) && progress[FD_SECTOR_SIZE - 1] == 0xff);

	/* Cut just before first loader sector erase. Four slot erases,
	 * slot programs, slot mark, two erases, seven metadata bytes, mark. */
	unsigned erases_before = g_flash.erases;
	fd_fail_after(&g_flash, 4 + (LDR_HOME_LEN + 3) / 4 + 1 + 2 + 2 + 1);
	if (!setjmp(reset_jmp)) {
		loader_convert();
		assert(0);
	}
	assert(g_flash.erases == erases_before + 6);  /* no resident sector erased */
	assert(g_flash.powercut && loader_present() && progress[5] == 0);
	assert(mem[0] == 0xff && !memcmp(progress, "CNV1", 4));
	fd_fail_after(&g_flash, -1);
	if (!setjmp(reset_jmp)) {
		loader_convert();
		assert(0);
	}
	assert(!g_flash.powercut && loader_present() && mem[0] == 0);
	assert(crc16_host_buf(mem, LDR_LOADER_LEN) == 0xb001);
	for (unsigned i = 0; i < FD_SECTOR_SIZE; i++) {
		assert(progress[i] == 0xff);
		assert(mem[CONFIG_START + i] == 0xa5);
		assert(mem[scratch + i] == (scratch == UPDATE_PROGRESS ? 0xff : 0x33));
	}
	assert(!g_flash.wrapped_ops && !g_flash.page_wraps && !g_flash.wrote_without_erase);
	fd_free(&g_flash);
}

int main(void)
{
	check_conversion(512 << 10);
	check_conversion(2 << 20);
	puts("PASS compact upload tail and CNV1 interruption/resume on both sizes");
	return 0;
}
