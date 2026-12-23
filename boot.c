
#include <8051.h>
#include <stdint.h>
#include <stdbool.h>

#include "rtl837x_sfr.h"
#include "rtl837x_regs.h"
#include "rtl837x_common.h"
#include "debug.h"
#include "rtl837x_flash.h"
#include "rtl837x_pins.h"
#include "rtl837x_phy.h"
#include "rtl837x_port.h"
#include "rtl837x_init.h"
#include "machine.h"
#include "phy.h"
#include "boot.h"
#include "timer.h"
#include "loader/layout.h"
#include "update_apply.h"
#include "flash_job.h"
#include "crash.h"

extern __code const struct machine machine;
extern __xdata struct machine_runtime machine_detected;
extern __xdata uint8_t sfr_data[4];
extern __xdata uint8_t flash_buf[FLASH_BUF_SIZE];
extern __xdata struct flash_region_t flash_region;
#define BOOT_HOLD_MIN_TICKS (10 * SYS_TICK_HZ)
#define BOOT_HOLD_MAX_TICKS (30 * SYS_TICK_HZ)
#define BOOT_BLINK_TICKS (SYS_TICK_HZ / 10)
#define BOOT_PAUSE_TICKS (SYS_TICK_HZ / 2)
__xdata struct timer rtl8224_release;
extern __xdata uint8_t tx_seq;
extern __code const uint8_t * __code const hex;

void early_boot_handle_button(void) __banked
{
	if (machine.reset_pin == GPIO_NA)
		return;

	gpio_input_setup(machine.reset_pin);
	gpio_set_pull_mode(machine.reset_pin, GPIO_PULL_UP);

	// Debounce after init
	delay(100);
	// If the button is not already held at boot, continue normally.
	if (gpio_pin_test(machine.reset_pin))
		return;

	set_sys_led_state(SYS_LED_FAST);
	print_string("\n[Reset button held at boot]\n");

	if (gpio_pin_test(machine.reset_pin))
		return;

	__xdata struct timer hold_max;
	__xdata struct timer hold_min;
	__xdata struct timer blink;
	__xdata uint8_t blink_step = 0;

	timer_set(&hold_max, BOOT_HOLD_MAX_TICKS);
	timer_set(&hold_min, BOOT_HOLD_MIN_TICKS);
	timer_set(&blink, BOOT_BLINK_TICKS);
	set_sys_led_state(SYS_LED_ON);

	while (!gpio_pin_test(machine.reset_pin)) {
		if (timer_expired(&hold_max)) {
			print_string("[Button held >30s at boot; continuing normal boot]\n");
			return;
		}

		// Double blink pattern while button is held:
		// ON (100ms), OFF (100ms), ON (100ms), OFF (500ms)
		if (timer_expired(&blink)) {
			blink_step = (blink_step + 1) & 0x3;
			set_sys_led_state((blink_step == 0 || blink_step == 2) ? SYS_LED_ON : SYS_LED_OFF);
			timer_set(&blink, blink_step == 3 ? BOOT_PAUSE_TICKS : BOOT_BLINK_TICKS);
		}

		PCON |= 1;
	}

	set_sys_led_state(SYS_LED_ON);

	if (timer_expired(&hold_min)) {
		print_string("[Button held 10s-30s at boot; restoring default config]\n");
		set_sys_led_state(SYS_LED_FAST);
		flash_default_config();
		delay(3UL * SYS_TICK_HZ);
	}
}


void nic_setup(void) __banked
{
	// Enable NIC
	// r6040:00000100 R6040-00001100
	reg_bit_set(RTL837X_REG_HW_CONF, 0xc);

	// This sets the size of the RX buffer, the filling level is in 0x7874
	// R7848-000004ff
	REG_SET(RTL837X_REG_NIC_RXBUFF_RX, RTL837X_NIC_RX_LAST_SLOT);

	// R7844-000007fe
	REG_SET(RTL837X_REG_NIC_BUFFSIZE_TX, 0x7fe);

	// Configure NIC RX to receive various types of packets
	// RTL837X_REG_RX_CTRL: Set bits 24-31 to 0x4, clear bits 16/17
	reg_read_m(RTL837X_REG_RX_CTRL);
	sfr_mask_data(3, 0xff, 0x04);
	sfr_mask_data(2, 0x03, 0);
	reg_write_m(RTL837X_REG_RX_CTRL);

	// Enable NIC TX (set bit 0)
	reg_bit_set(RTL837X_REG_TX_CTRL, 0);

	// Enable NIC RX (set bit 0)
	reg_bit_set(RTL837X_REG_RX_CTRL, 0);

	// Drop packets with invalid CRC
	reg_bit_clear(RTL837X_REG_RX_CTRL, 2);

	// R603c-00000200
	// CPU-port is CPU-Tag aware (bit 9)
	REG_SET(RTL837X_REG_CPU_TAG_AWARE_PMASK, 0x200);

	// Insert CPU-tag for internally received packets (bit 0), MODE is 0, i.e. ALL packets (bits 8-9)
	reg_read_m(RTL837X_REG_CPU_TAG);
	sfr_mask_data(0, 1, 1);
	sfr_mask_data(1, 3, 0);
	reg_write_m(RTL837X_REG_CPU_TAG);

	// Force MAC mode of the CPU port (port 9)
	// r6368:00000194 R6368-00000197
	reg_read_m(RTL837X_REG_MAC_FORCE_MODE + 9 * 4);
	sfr_mask_data(0, 0, 3); // Set bits 0, 1: Force link
	reg_write_m(RTL837X_REG_MAC_FORCE_MODE+ 9 * 4);

	// Sequence number of TX packets
	tx_seq = 0;
	REG_SET(RTL837X_NIC_INT_MSK, NIC_INT_RXIE);
}



void rtl8373_revision(void) __banked
{
	reg_read_m(RTL837X_REG_CHIP_INFO);
	sfr_mask_data(2, 0x0a, 0x0a); 	// Enable reading version
	reg_write_m(RTL837X_REG_CHIP_INFO);
	delay(50);

	reg_read_m(RTL837X_REG_CHIP_INFO);
	print_string("CPU revision: "); print_byte(sfr_data[2]); print_byte(sfr_data[2]); write_char('\n');
	sfr_mask_data(2, 0x0a, 0x00); 	// Enable reading version
	reg_write_m(RTL837X_REG_CHIP_INFO);
}


/*
 * The SoC manages Link-State for steering the LEDs and can set PHY-settings
 * automatically through Realtek's SMI (Simple Managagement) Interface, a
 * proprietary version of MDIO which for example allows for more PHYs on the same
 * bus.
 * Configure polling via SMI and the interface setup during boot.
 */
void init_smi(void) __banked
{
	print_string("\ninit_switch called\n");

	/* Set the SMI(i.e.I2C) type for PHY polling, 0b01 is 2.5/10G PHY. Disable (0b00) for the SFP-ports
	 * which are at port 8 and additionally at port 3 for a dual SFP device
	 */

	// Default: 0x00005555
	// Workaround for SDCC BUG 4070: SFR_DATA_U32 = 0x00005555;
	SFR_DATA_U16_UPPER = 0x0000;
	// Default value for every internal PHY port is 0b01.
	SFR_DATA_U16 = 0x5555;
	for (uint8_t sds = 0; sds < 2; sds++) {
		enum sds_type usage = machine.sds_settings[sds].usage;
		if (sds == 0) {
			if (usage == SDS_EPHY) {
				// Set bit 6,7 to 0b01
				SFR_DATA_0 = 0x55;
			} else if (usage == SDS_SFP) {
				// Set bit 6,7 to 0b00
				SFR_DATA_0 = 0x15;
			}
		} else { // sds == 1
			if (usage == SDS_EPHY) {
				// Set bit 16,17 to 0b01
				SFR_DATA_16 = 0x01;
			}
		}
	}
	reg_write(RTL837X_REG_SMI_MAC_TYPE);

	// Configure polling of all PHYs by the MAC to detect link-state changes
	// Default: 0x000000ff
	// Workaround for SDCC BUG 4070: SFR_DATA_U32 = 0x000000ff;
	SFR_DATA_U16_UPPER = 0x0000;
	SFR_DATA_U16 = 0x00ff;
	if (machine_detected.isRTL8373) {
		// poll all the first 8 internal phy's (mac 0-7).
		SFR_DATA_0 = 0xff;
	} else {
		if (machine.sds_settings[0].usage == SDS_EPHY)
			// Poll port 1-4 (mac 4-7) and phy on SDS0 (mac3)
			SFR_DATA_0 = 0xf8;
		else
			// Poll only port 1-4 (mac 4-7)
			SFR_DATA_0 = 0xf0;
	}
	if (machine.sds_settings[1].usage == SDS_EPHY)
		// Set bit 9
		SFR_DATA_8 = 0x01;

	reg_write(RTL837X_REG_SMI_PORT_POLLING);
	// Enable MDC
	reg_read_m(RTL837X_REG_SMI_CTRL);
	sfr_mask_data(1, 0, 0x70); 	// Set bits 12-14 to enable MDC for SMI0-SMI2
	reg_write_m(RTL837X_REG_SMI_CTRL);
	delay(50);

	// Program the PHY addresses associated with MAC/logical port number 0-5.
	// To access the PHY, with phy_{read,write} we are using logical port number not the real PHY-ID.
	if (machine_detected.isRTL8373) {
		// RTL8373, we assume that all the PHY_ADDR are start from 0 are counting up to 5.
		SFR_DATA_0 = 0x20;
		SFR_DATA_8 = 0x88;
		SFR_DATA_16 = 0x41;
	} else {
		// RTL8372, we assume that all the PHY_ADDR are start from 4 are counting up to 5.
		// Other unused macs are are set to zero.
		// When a external phy is connected to MAC 3 / SDS 0, the external PHY_ADDR is also programmed.
		uint8_t phy_addr_mac3 = 0x1f; // Don't use 0, this is a by default boardcast ID for RTL8221.

		SFR_DATA_0 = ((0x1f << 5) | 0x1f) & 0xff;
		if (machine.sds_settings[0].usage == SDS_EPHY)
			phy_addr_mac3 = machine.sds_settings[0].sds_settings_t.ephy.phy_addr;
		SFR_DATA_8 = (phy_addr_mac3 << 7) | (0x1f >> 3);
		SFR_DATA_16 = (phy_addr_mac3 >> 1) | 0x40;
	}
	SFR_DATA_24 = 0x0a;
	reg_write(RTL837X_REG_SMI_PORT0_5_ADDR);

	// Program the PHY addresses for MAC 6-8.
	uint8_t phy_addr_mac8 = 0x1f;
	if (machine.sds_settings[1].usage == (uint8_t)SDS_EPHY)
		phy_addr_mac8 = machine.sds_settings[1].sds_settings_t.ephy.phy_addr;
	// Set address of external PHY connected MAC 8 / SDS 1
	//  [ 100 00 ] | 00 111 | 0 0110, port 8 = 0b10000 = 0x10
	REG_WRITE(RTL837X_REG_SMI_PORT6_9_ADDR, 0x00, 0x00, phy_addr_mac8 << 2, 0xe6);
}


void setup_i2c(void) __banked
{
	REG_SET(RTL837X_REG_I2C_MST_IF_CTRL, 0);
	// Configure SFP EEPROM address (0x50) as I2C device address
	// Configure SFP readings address (0x51) as I2C device address
	REG_WRITE(RTL837X_REG_I2C_CTRL, 0x00, 0x1 << (I2C_MEM_ADDR_WIDTH-16),  0x50 >> 5, (0x50 << 3) & 0xff);

	REG_SET(RTL837X_REG_I2C_CTRL2, 0);

	// HW Control register, enable I2C depending on PIN configuration
	reg_read_m(RTL837X_PIN_MUX_1);
	for (uint8_t sfp = 0; sfp < 2; sfp++) {
		if (!is_slot_sfp(sfp))
			continue;
		uint8_t i2c = machine.sds_settings[sfp].sds_settings_t.sfp.i2c;
		uint8_t scl_bus = (i2c >> RTL837X_REG_I2C_SCL_SHIFT) & RTL837X_REG_I2C_SCL_MASK;
		uint8_t sda_bus = (i2c >> RTL837X_REG_I2C_SDA_SHIFT) & RTL837X_REG_I2C_SDA_MASK;
		print_string("Configuring I2C for SFP idx="); print_byte(sfp); print_string(" SCL="); print_byte(scl_bus); print_string(", SDA="); print_byte(sda_bus); write_char('\n');
		// `& RTL837X_REG_I2C_SCL_MASK` is needed to silens a compiler warning 110.
		switch (scl_bus & RTL837X_REG_I2C_SCL_MASK) {
			case 3:
				// Bit 5-6 0b10 -> SCL (implies enabled SDA on bus 3)
				sfr_mask_data(0, 0x60, 0x40);
				break;
			case 2: 
				// Bit 15-16 0b01 -> SCL
				sfr_mask_data(1, 0x80, 0x80);
				sfr_mask_data(2, 0x01, 0x00);
				break;
			case 1:
				// Bit 11-12 0b01 -> SCL
				sfr_mask_data(1, 0x18, 0x08);
				break;
			case 0:
				// Bit 7-8 0b01 -> SCL
				sfr_mask_data(0, 0x80, 0x80);
				sfr_mask_data(1, 0x01, 0x00);
				break;
		}

		switch (sda_bus) {
			case 4:
				// Bit 29 0b0 -> SDA
				sfr_mask_data(3, 0x20, 0x00);
				break;
			case 3:
				// Bit 5-6 0b10 -> SDA (implies enabled SCL on bus 3)
				sfr_mask_data(0, 0x60, 0x40);
				break;
			case 2:
				// Bit 17-18 0b01 -> SDA
				sfr_mask_data(2, 0x06, 0x02);
				break;
			case 1:
				// Bit 13-14 0b01 -> SDA
				sfr_mask_data(1, 0x60, 0x20);
				break;
			case 0:
				// Bit 9-10 0b01 -> SDA
				sfr_mask_data(1, 0x06, 0x02);
				break;
		}
	}
	reg_write_m(RTL837X_PIN_MUX_1);	
}


/* Give the switch a name carrying the tail of its MAC, so several of them on
 * one network are distinguishable out of the box. Called after the startup
 * config has been replayed and returns at once if that config already set a
 * name, so a configured switch does no work for it (suggested in review).
 *
 * Written without a loop on purpose. Locals - counters and pointers alike -
 * land in the 8051's internal-RAM overlay, and on an image with LACP and STP
 * both enabled that overlay is exhausted: a loop here makes the linker fail
 * with "Could not get 8 consecutive bytes in internal RAM for area OSEG".
 * Moving the code into its own function does not help; the overlay is shared
 * across the whole image. Hoisting the locals to xdata does not help either,
 * because itohex() is inline and brings its own frame. */
void set_hostname_default(void) __banked
{
	if (hostname[0] != NUL)
		return;

	strcpy((__xdata uint8_t *)hostname, "RTLPlayground-");
	hostname[14] = hex[uip_ethaddr.addr[3] >> 4];
	hostname[15] = hex[uip_ethaddr.addr[3] & 0xf];
	hostname[16] = hex[uip_ethaddr.addr[4] >> 4];
	hostname[17] = hex[uip_ethaddr.addr[4] & 0xf];
	hostname[18] = hex[uip_ethaddr.addr[5] >> 4];
	hostname[19] = hex[uip_ethaddr.addr[5] & 0xf];
	hostname[20] = NUL;
}


static __xdata uint8_t loader_boots;

static bool loader_read_bootcnt(void)
{
	flash_region.addr = LDR_BOOTCNT;
	flash_region.len = 64;
	flash_read_bulk(flash_buf);
	return flash_buf[0] == 'B' && flash_buf[1] == 'C';
}

bool loader_recovery(void) __banked
{
	if (!loader_read_bootcnt())
		return false;
	for (loader_boots = 2; loader_boots < 64 && !flash_buf[loader_boots]; loader_boots++);
	return loader_boots - 2 > LDR_RECOVERY_BOOTS;
}

/* Runs from house_second(), LDR_CONFIRM_S after the boot: possibly while a
 * firmware upload is in flight, whose next page waits in flash_buf between
 * packets. So it reads the mark into a buffer of its own. The erase is the
 * flash job's (an FL_ERASE step, flash.md); false if the job is busy: the
 * caller asks again. */
static __xdata uint8_t bootcnt_mark[2];

bool loader_confirm(void) __banked
{
	flash_region.addr = LDR_BOOTCNT;
	flash_region.len = sizeof(bootcnt_mark);
	flash_read_bulk(bootcnt_mark);
	if (bootcnt_mark[0] != 'B' || bootcnt_mark[1] != 'C')
		return true;
	fl_req = FL_BOOTCNT;
	return flash_job_start();
}

static bool loader_meta(uint32_t a)
{
	flash_region.addr = a;
	flash_region.len = 4;
	flash_read_bulk(flash_buf);
	return flash_buf[0] == 'R' && flash_buf[1] == 'T' && flash_buf[2] == 'L' && flash_buf[3] == 'B';
}

static bool loader_staged_ok(void)
{
	uint16_t a;
	uint16_t i;
	uint16_t c = 0;
	uint8_t k;

	for (a = 0; a < LDR_LOADER_LEN; a += FLASH_BUF_SIZE) {
		flash_region.addr = LDR_STAGE + a;
		flash_region.len = FLASH_BUF_SIZE;
		flash_read_bulk(flash_buf);
		for (i = 0; i < FLASH_BUF_SIZE; i++) {
			c ^= flash_buf[i];
			for (k = 0; k < 8; k++)
				c = c & 1 ? (c >> 1) ^ 0xa001 : c >> 1;
		}
	}
	return c == 0xb001;
}

static bool loader_same(uint32_t src)
{
	uint16_t a;
	uint16_t i;

	for (a = 0; a < LDR_LOADER_LEN; a += FLASH_BUF_SIZE / 2) {
		flash_region.addr = a;
		flash_region.len = FLASH_BUF_SIZE / 2;
		flash_read_bulk(flash_buf);
		flash_region.addr = src + a;
		flash_region.len = FLASH_BUF_SIZE / 2;
		flash_read_bulk(flash_buf + FLASH_BUF_SIZE / 2);
		for (i = 0; i < FLASH_BUF_SIZE / 2; i++) {
			if (flash_buf[i] != flash_buf[FLASH_BUF_SIZE / 2 + i])
				return false;
		}
	}
	return true;
}

bool loader_present(void) __banked
{
	return loader_meta(LDR_META);
}

/* Erase LDR_STAGE: a refused upload must not leave a loader there that a
 * later boot would take for an accepted one (loader_convert()). */
static __xdata uint8_t stage_s;

void loader_stage_drop(void) __banked
{
	for (stage_s = 0; stage_s < LDR_LOADER_LEN >> 12; stage_s++) {
		flash_region.addr = LDR_STAGE + ((uint32_t)stage_s << 12);
		flash_sector_erase();
	}
}

/* A loader image at LDR_STAGE, whole, built for this layout: its CRC, its
 * start, and "LDR" + LDR_LAYOUT just before the CRC (tools/bootpack.py). */
bool loader_stage_fits(void) __banked
{
	if (!loader_staged_ok())
		return false;
	flash_region.addr = LDR_STAGE;
	flash_region.len = 2;
	flash_read_bulk(flash_buf);
	if (flash_buf[0] != 0x00 || flash_buf[1] != 0x40)
		return false;
	flash_region.addr = LDR_STAGE + LDR_LOADER_LEN - 6;
	flash_region.len = 4;
	flash_read_bulk(flash_buf);
	return flash_buf[0] == 'L' && flash_buf[1] == 'D' && flash_buf[2] == 'R' && flash_buf[3] == LDR_LAYOUT;
}

bool loader_update(void) __banked
{
	uint8_t tries;
	uint16_t a;
	uint32_t src = LDR_STAGE;

	if (!loader_meta(LDR_META) || !loader_stage_fits() || loader_same(src))
		return true;

	print_string("Updating the loader\n");
	flash_init(0);
	for (tries = 0; tries < 3; tries++) {
		for (a = 0; a < LDR_LOADER_LEN; a += FLASH_BUF_SIZE) {
			flash_region.addr = src + a;
			flash_region.len = FLASH_BUF_SIZE;
			flash_read_bulk(flash_buf);
			flash_region.addr = a;
			if (!(a & 0xfff))
				flash_sector_erase();
			flash_region.addr = a;
			flash_region.len = FLASH_BUF_SIZE;
			flash_write_bytes(flash_buf);
		}
		if (loader_same(src)) {
			print_string("Loader updated\n");
			for (a = 0; a < LDR_LOADER_LEN; a += 0x1000) {
				flash_region.addr = LDR_STAGE + a;
				flash_sector_erase();
			}
			return true;
		}
	}
	flash_init(machine.flash_sio ? 0 : 1);
	print_string("Loader update failed, upload the image again before a reset\n");
	return false;
}


#ifdef LAYOUT_COMPACT
/*
 * Give a loaderless board the loader staged at LDR_STAGE by an accepted
 * /loader or install image upload (loader_convert_arm()): late in the boot
 * (main(), before the update check), where the reset at the end works.
 * The progress record at UPDATE_PROGRESS reads "CNV1", then one byte per step,
 * cleared when it is done, so a power cut carries on where it was:
 *   CNV_SLOT  the running home bank (flash 2..0x4000) copied into LDR_SLOT
 *   CNV_META  the loader's metadata written: "RTLB", the application CRC as
 *             loader.c app_crc() computes it, LDR_LAYOUT. From here on the
 *             board counts as having a loader.
 *   CNV_SECT+s  sector s of the loader written over 0..0x3fff and read back,
 *             sector 3 first, 0 last. The one risk: a cut in here leaves a home
 *             bank part loader, part application, and the board won't start.
 * Then the stage and the record are erased and the chip resets into the
 * loader, which starts the same application from the slot. Once the slot is
 * copied it is never copied again: after a cut in the loader write, flash 0
 * is no longer the application.
 */
#define CNV_SLOT	4
#define CNV_META	5
#define CNV_SECT	6

extern __xdata uint16_t crc_value;
static __xdata uint8_t cnv_s, cnv_m;
static __xdata uint16_t cnv_n, cnv_len, cnv_c;
static __xdata uint32_t cnv_src, cnv_dst;

/* No parameters (internal RAM is full): the mark goes in cnv_m. */
static bool cnv_is_done(void)
{
	flash_region.addr = UPDATE_PROGRESS + cnv_m;
	flash_region.len = 1;
	flash_read_bulk(flash_buf);
	return !flash_buf[0];
}
#define cnv_done(m) (cnv_m = (m), cnv_is_done())

static void cnv_set_mark(void)
{
	flash_buf[0] = 0;
	flash_region.addr = UPDATE_PROGRESS + cnv_m;
	flash_region.len = 1;
	flash_write_bytes(flash_buf);
}
#define cnv_mark(m) (cnv_m = (m), cnv_set_mark())

#define cnv_erase(a) do { flash_region.addr = (a); flash_sector_erase(); } while (0)

/* cnv_len bytes from cnv_src to cnv_dst, erased already. Whole buffers
 * but the last, and constant steps: no temporaries in internal RAM. */
static void cnv_copy(void)
{
	while (cnv_len) {
		cnv_n = FLASH_BUF_SIZE;
		if (cnv_len < FLASH_BUF_SIZE)
			cnv_n = cnv_len;
		flash_region.addr = cnv_src;
		flash_region.len = cnv_n;
		flash_read_bulk(flash_buf);
		flash_region.addr = cnv_dst;
		flash_region.len = cnv_n;
		flash_write_bytes(flash_buf);
		cnv_src += FLASH_BUF_SIZE;
		cnv_dst += FLASH_BUF_SIZE;
		cnv_len -= cnv_n;
	}
}

/* Back to a plain loaderless board, the stage dropped: upload it again. */
static void cnv_abandon(void)
{
	loader_stage_drop();
	cnv_erase(LDR_META);
	cnv_erase(UPDATE_PROGRESS);
	flash_init(machine.flash_sio ? 0 : 1);
}

/* httpd, on accepting a /loader or install image upload: on a board without
 * the loader, arm the conversion for the next boot. Only this arms it - a
 * loader left in the stage by a refused or broken-off upload never does. */
void loader_convert_arm(void) __banked
{
	if (loader_present() || !loader_stage_fits())
		return;
	cnv_erase(UPDATE_PROGRESS);
	flash_buf[0] = 'C'; flash_buf[1] = 'N'; flash_buf[2] = 'V'; flash_buf[3] = '1';
	flash_region.addr = UPDATE_PROGRESS;
	flash_region.len = 4;
	flash_write_bytes(flash_buf);
}

void loader_convert(void) __banked
{
	flash_region.addr = UPDATE_PROGRESS;
	flash_region.len = 4;
	flash_read_bulk(flash_buf);
	if (flash_buf[0] != 'C' || flash_buf[1] != 'N' || flash_buf[2] != 'V' || flash_buf[3] != '1')
		return;
	print_string("Converting this switch to the loader, do not power it off\n");
	flash_init(0);
	set_sys_led_state(SYS_LED_FAST);

	if (!cnv_done(CNV_SECT) && !loader_stage_fits()) {
		if (cnv_done(CNV_SECT + 3)) {
			print_string("The staged loader is gone, the conversion can't finish\n");
			return;
		}
		print_string("The staged loader is gone, conversion abandoned\n");
		cnv_abandon();
		return;
	}

	if (!cnv_done(CNV_SLOT)) {
		for (cnv_s = 0; cnv_s < 4; cnv_s++)
			cnv_erase(LDR_SLOT + ((uint32_t)cnv_s << 12));
		cnv_src = 2;
		cnv_dst = LDR_SLOT;
		cnv_len = LDR_HOME_LEN;
		cnv_copy();
		cnv_c = flash_crc16(2, 2 + LDR_HOME_LEN);
		if (cnv_c != flash_crc16(LDR_SLOT, LDR_SLOT + LDR_HOME_LEN)) {
			print_string("Home bank copy failed, conversion abandoned\n");
			cnv_abandon();
			return;
		}
		cnv_mark(CNV_SLOT);
	}

	if (!cnv_done(CNV_META)) {
		flash_crc16(LDR_SLOT, LDR_SLOT + LDR_HOME_LEN);
		cnv_c = flash_crc16_on(LDR_APP_A, LDR_APP_A_END);
		cnv_erase(LDR_BOOTCNT);
		cnv_erase(LDR_META);
		flash_buf[0] = 'R'; flash_buf[1] = 'T'; flash_buf[2] = 'L'; flash_buf[3] = 'B';
		flash_buf[4] = cnv_c; flash_buf[5] = cnv_c >> 8; flash_buf[6] = LDR_LAYOUT;
		flash_region.addr = LDR_META;
		flash_region.len = 7;
		flash_write_bytes(flash_buf);
		flash_region.addr = LDR_META;
		flash_region.len = 7;
		flash_read_bulk(flash_buf);
		if (flash_buf[0] != 'R' || flash_buf[1] != 'T' || flash_buf[2] != 'L' || flash_buf[3] != 'B'
		    || flash_buf[4] != (uint8_t)cnv_c || flash_buf[5] != cnv_c >> 8 || flash_buf[6] != LDR_LAYOUT) {
			print_string("Loader metadata write failed, conversion abandoned\n");
			cnv_abandon();
			return;
		}
		cnv_mark(CNV_META);
	}

	/* No way back from here: retry a sector until it reads back right. */
	cnv_s = LDR_LOADER_LEN >> 12;
	while (cnv_s--) {
		if (cnv_done(CNV_SECT + cnv_s))
			continue;
		for (;;) {
			cnv_dst = (uint32_t)cnv_s << 12;
			cnv_erase(cnv_dst);
			cnv_src = LDR_STAGE + cnv_dst;
			cnv_len = 0x1000;
			cnv_copy();
			cnv_dst = (uint32_t)cnv_s << 12;
			cnv_c = flash_crc16(LDR_STAGE + cnv_dst, LDR_STAGE + cnv_dst + 0x1000);
			if (cnv_c == flash_crc16(cnv_dst, cnv_dst + 0x1000))
				break;
			print_string("Loader sector read back wrong, writing it again\n");
		}
		cnv_mark(CNV_SECT + cnv_s);
	}

	loader_stage_drop();
	cnv_erase(UPDATE_PROGRESS);
	print_string("Converted to the loader, resetting now\n");
	delay(200);
	reset_chip(CRASH_UPDATE);
}
#endif
