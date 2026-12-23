#ifndef BOOT_H
#define BOOT_H

void early_boot_handle_button(void) __banked;
void nic_setup(void) __banked;
void rtl8373_revision(void) __banked;
void init_smi(void) __banked;
void setup_i2c(void) __banked;
void set_hostname_default(void) __banked;
bool loader_recovery(void) __banked;
bool loader_confirm(void) __banked;
bool loader_present(void) __banked;
bool loader_update(void) __banked;
bool loader_stage_fits(void) __banked;
void loader_stage_drop(void) __banked;
void loader_convert_arm(void) __banked;
void loader_convert(void) __banked;

#endif
