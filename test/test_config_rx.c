/* Replay the strict suite through both receivers, using the host publication hash. */
#include <assert.h>
#include <stdlib.h>
#include "rtl837x_common.h"
#include "machine.h"
#include "om_gen.h"
#include "om_strict.h"
#include "config_rx.h"
#include "controller/sha256.h"
#include "crypto/digest.h"

uint16_t rx_tick(void);
static uint8_t data[CONFIG_LEN];
static struct cfg_rx_offer offer;

static unsigned finish(void)
{
	for (unsigned i = 0; i < 6000; i++) {
		unsigned result = rx_tick();
		if (result != OM_MORE) {
			assert(!om_phase);
			return result;
		}
	}
	abort();
}

static void feed(void)
{
	int tftp = offer.mode == CFG_RX_TFTP;
	assert(cfg_rx_begin(&offer));
	assert(!cfg_rx_begin(&offer));
	memset(om_input, 0xa5, CONFIG_LEN);
	for (unsigned pos = 0; ; pos += 512) {
		unsigned len = offer.length - pos;
		if (len > 512)
			len = 512;
		cfg_rx_in = (struct cfg_rx_block){offer.mode, pos / 512 + tftp, len,
						  len ? data + pos : NULL};
		cfg_rx_in.number += 256;
		assert(!cfg_rx_data());
		cfg_rx_in.number -= 256;
		cfg_rx_in.mode = tftp ? CFG_RX_ETH : CFG_RX_TFTP;
		assert(!cfg_rx_data());
		cfg_rx_in.mode = offer.mode;
		assert(cfg_rx_data());
		assert(cfg_rx_data() == tftp);
		if (len) {
			data[pos] ^= 1;
			assert(!cfg_rx_data());
			data[pos] ^= 1;
		}
		if (len < 512 || (!tftp && pos + len == offer.length))
			break;
		/* In particular, a full last TFTP block cannot start hashing. */
		for (unsigned i = 0; i < 530; i++)
			assert(rx_tick() == OM_MORE && !om_phase);
	}
	assert(!memcmp(om_input, data, offer.length));
	assert(rx_tick() == OM_MORE && !om_phase);
	assert(cfg_rx_data() == tftp);
}

static void boundaries(void)
{
	offer.mode = 0;
	offer.length = 20;
	assert(!cfg_rx_begin(&offer));
	offer.mode = CFG_RX_TFTP;
	offer.length = UINT16_MAX;
	assert(!cfg_rx_begin(&offer));
	if (CONFIG_LEN < 4096)
		return;
	for (unsigned mode = CFG_RX_ETH; mode <= CFG_RX_TFTP; mode++) {
		offer.mode = mode;
		unsigned lengths[] = {511, 512, 513, 1024, 4095, 4096};
		for (unsigned i = 0; i < sizeof(lengths)/sizeof(*lengths); i++) {
			offer.length = lengths[i];
			sha256(data, offer.length, offer.digest);
			feed();
			assert(cfg_rx_in.number == (mode == CFG_RX_ETH ?
				(offer.length - 1) / 512 : offer.length / 512 + 1));
			assert(!finish()); /* invalid RC1 */
		}
		offer.length = 513;
		for (unsigned extra = 0; extra <= 2; extra += 2) {
			assert(cfg_rx_begin(&offer));
			cfg_rx_in = (struct cfg_rx_block){mode, mode == CFG_RX_TFTP, 512, data};
			assert(cfg_rx_data());
			cfg_rx_in.number++;
			cfg_rx_in.length = extra;
			assert(!cfg_rx_data() && !rx_tick());
		}
		offer.length = 4096;
		unsigned bad[] = {0, 511, 513, UINT16_MAX, 512};
		for (unsigned i = 0; i < sizeof(bad)/sizeof(*bad); i++) {
			assert(cfg_rx_begin(&offer));
			cfg_rx_in = (struct cfg_rx_block){mode, mode == CFG_RX_TFTP,
				bad[i], bad[i] == 512 ? NULL : data};
			assert(!cfg_rx_data() && !rx_tick());
		}
	}
	assert(cfg_rx_begin(&offer));
	cfg_rx_in = (struct cfg_rx_block){CFG_RX_TFTP, 1, 512, data};
	for (; cfg_rx_in.number <= 8; cfg_rx_in.number++)
		assert(cfg_rx_data());
	cfg_rx_in.length = 1;
	assert(!cfg_rx_data() && !rx_tick());
}

void test_config_rx(unsigned n, unsigned expected)
{
	static int first = 1;
	if (n <= CONFIG_LEN)
		memcpy(data, om_input, n);
	if (first) {
		first = 0;
		boundaries();
	}
	offer.length = n;
	for (unsigned mode = CFG_RX_ETH; mode <= CFG_RX_TFTP; mode++) {
		offer.mode = mode;
		if (n <= 8 || n > CONFIG_LEN) {
			assert(!expected && !cfg_rx_begin(&offer));
			continue;
		}
		sha256(data, n, offer.digest);
		if (expected) {
			assert(cfg_rx_begin(&offer));
			cfg_rx_cancel();
			assert(!rx_tick());
			offer.digest[31] ^= 1;
			feed();
			/* The last SHA slice must reject before entering OM. */
			unsigned slices = ((n + 72) / 64) * (64 / DIGEST_ROUNDS);
			offer.digest[31] ^= 1; /* begin took a copy */
			while (--slices)
				assert(rx_tick() == OM_MORE && !om_phase);
			assert(!rx_tick() && !om_phase);
			feed();
			assert(rx_tick() == OM_MORE);
			cfg_rx_cancel();
			assert(!rx_tick() && !cfg_rx_data());
			/* Final digest slice has passed, but strict validation has
			 * not acquired any cursors. Cancellation must stay idle. */
			feed();
			for (unsigned i = 0; i < ((n + 72) / 64) * (64 / DIGEST_ROUNDS); i++)
				assert(rx_tick() == OM_MORE && !om_phase);
			cfg_rx_cancel();
			assert(!rx_tick() && !om_phase);
			feed();
			for (unsigned i = 0; !om_phase; i++)
				assert(i < 530 && rx_tick() == OM_MORE);
			cfg_rx_cancel();
			cfg_rx_cancel();
			assert(!cfg_rx_data() && !cfg_rx_begin(&offer));
			assert(!finish());
		}
		feed();
		assert(finish() == expected);
		assert(rx_tick() == expected);
		assert(cfg_rx_data() == (expected && mode == CFG_RX_TFTP));
		cfg_rx_cancel();
		assert(!rx_tick() && !cfg_rx_data());
	}
}
