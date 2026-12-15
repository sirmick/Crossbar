# From root: make -j4 -C test -f om_strict.mk strict
include Makefile
STRICT_DIR = $(BUILDDIR)/strict
STRICT_SRC = test_om_strict.c support.c crc16_host.c ../machine.c \
	$(addprefix ../om/,om.c om_port.c om_vlan.c om_lag.c om_stp.c om_sys.c om_svc.c)
ifeq ($(RX),1)
STRICT_SRC += -DTEST_CONFIG_RX test_config_rx.c ../config_rx.c ../crypto/digest.c ../controller/sha256.c
endif
.PHONY: strict
strict: $(BUILDDIR)/om/om_gen.h
	mkdir -p $(STRICT_DIR)
	printf '%s\n' '#include "layout.h"' '#undef CONFIG_LEN' '#define CONFIG_LEN 100' > $(STRICT_DIR)/small.h
	echo 'uint8_t unexpected(uint8_t);' > $(STRICT_DIR)/tables.c
	# Retain function indices. No apply, action, getter or local binding callback is legal.
	sed -E '/om_fns\[\] =/s/om_(do|apply|get|derive|check_controller)[a-z_0-9]*/unexpected/g' \
		$(BUILDDIR)/om/om_gen.c >> $(STRICT_DIR)/tables.c
	for profile in 0 3 small; do \
		flags="-DMACHINE_MIN_PORT=$$profile"; \
		if [ "$$profile" = small ]; then flags="-DMACHINE_MIN_PORT=0 -include $(STRICT_DIR)/small.h"; fi; \
		$(CC) $(CFLAGS) -Iom_flash -DSDCC_TOOLCHAIN='"host"' -DOM_STRICT=1 -DLAYOUT_COMPACT $$flags \
		-ffunction-sections -fdata-sections \
		$(STRICT_SRC) $(STRICT_DIR)/tables.c -Wl,--gc-sections $(LDFLAGS) \
		-o $(STRICT_DIR)/check$$profile || exit 1; done
	UBSAN_OPTIONS=halt_on_error=1 python3 -B test_om_strict.py
