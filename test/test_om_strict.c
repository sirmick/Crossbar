/* Synthetic RAM only. Read framed test vectors from the Python codec. */
#include "uip/uip.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "support.h"
#include "rtl837x_common.h"
#include "machine.h"
#include "om_gen.h"
#include "om_strict.h"
#ifdef TEST_CONFIG_RX
#include "config_rx.h"
#endif

const struct machine machine = {
#if MACHINE_MIN_PORT == 3
	.log_to_phys_port = {NOP, NOP, NOP, 6, 1, 2, 3, 4, 5},
	.sds_settings[0].usage = SDS_SFP,
#else
	.isRTL8373 = 1,
	.log_to_phys_port = {1, 2, 3, 4, 5, 6, 7, 8, 9},
#endif
	.sds_settings[1].usage = SDS_SFP,
};
uint8_t port_is_10g(uint8_t port) { return 0; }
uint8_t unexpected(uint8_t idx) { abort(); }
struct flash_region_t flash_region;
uint8_t cmd_words_b[15];
uint8_t flash_buf[FLASH_BUF_SIZE];
void flash_read_bulk(uint8_t *p) { abort(); }
void memcpyc(uint8_t *d, const uint8_t *s, uint16_t n) { memcpy(d, s, n); }
void itoa_short(uint16_t v)
{
	char s[6];
	snprintf(s, sizeof(s), "%u", v);
	print_string_x(s);
}
void print_byte(uint8_t b)
{
	char s[3];
	snprintf(s, sizeof(s), "%02x", b);
	print_string_x(s);
}

static unsigned fine_ticks;
#ifdef TEST_CONFIG_RX
void test_config_rx(unsigned n, unsigned expected);
uint16_t rx_tick(void)
{
	fine_ticks = 0;
	return cfg_rx_step();
}
#endif
uint16_t sched_step_fine(void) { return ++fine_ticks * 90; }
extern uint16_t crc_value;
uint8_t om_stage_controller(void);

int main(void)
{
	struct cfg run, cand, roll;
	unsigned n, expected, cases = 0;
	om_init();
	om_apply_st = E_CFGAPPLY_CONFIRM;
	assert(om_strict_step(32) == OM_REJECT && !om_phase);
	om_apply_st = E_CFGAPPLY_IDLE;
	assert(om_stage_controller() == OM_OK);
	for (unsigned i = 0; i < MAX_VLANS; i++)
		cfg_run.vlan[i].key = 1000 + i;
	memset(&cfg_cand, 0xa5, sizeof(cfg_cand));
	memset(&cfg_roll, 0x5a, sizeof(cfg_roll));
	memset(cfg_run.controller.passkey, 'a', 32);
	cfg_run.controller.peer[0] = 2;
	memset(cfg_run.web.password, 'b', 20);
	run = cfg_run;
	cand = cfg_cand;
	roll = cfg_roll;
	crc_value = 0x1234;
	while (scanf("%u %u:", &n, &expected) == 2) {
		unsigned count = 0;
		uint16_t result;
		assert(n > CONFIG_LEN || fread(om_input, 1, n, stdin) == n);
		do {
			fine_ticks = 0;
			result = om_strict_step(n);
			assert(++count < 5000);
			assert(!memcmp(&cfg_run, &run, sizeof(run)));
			assert(!memcmp(&cfg_cand, &cand, sizeof(cand)));
			assert(!memcmp(&cfg_roll, &roll, sizeof(roll)));
			assert(crc_value == 0x1234 && !out_len);
		} while (result == OM_MORE);
		om_get_cfg(0);
		assert(om_st.cfg.pending == 1 && om_st.cfg.load_skipped == 0);
		if (result != expected) {
			fprintf(stderr, "case %u expected %u got %u after %u steps\n",
				cases, expected, result, count);
			return 1;
		}
		if (result) {
			assert(!memcmp(&om_stage.controller, &run.controller, sizeof(run.controller)));
			assert(!memcmp(om_stage.web.password, run.web.password, sizeof(run.web.password)));
		}
#ifdef TEST_CONFIG_RX
		test_config_rx(n, expected);
		assert(!memcmp(&cfg_run, &run, sizeof(run)));
		assert(!memcmp(&cfg_cand, &cand, sizeof(cand)));
		assert(!memcmp(&cfg_roll, &roll, sizeof(roll)));
		assert(crc_value == 0x1234 && !out_len);
#endif
		cases++;
	}
	assert(feof(stdin) && cases);
	printf("%u cases passed\n", cases);
	return 0;
}
