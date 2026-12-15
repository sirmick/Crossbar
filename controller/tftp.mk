# From controller/: make -f tftp.mk test-tftp
# With STAGING_DIR set to OpenWrt staging_dir: make -f tftp.mk test-tftp-mips
TFTP_FLAGS = -Os -std=c11 -Wall -Wextra -Werror
TFTP_TC = $(wildcard $(STAGING_DIR)/toolchain-mips_24kc_*)
.PHONY: test-tftp test-tftp-mips
test-tftp:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(TFTP_FLAGS) tftp.c tftp_test.c $(LDFLAGS) -o build/tftp-test
	./build/tftp-test

test-tftp-mips:
	test "$(words $(TFTP_TC))" = 1
	mkdir -p build
	$(TFTP_TC)/bin/mips-openwrt-linux-gcc $(TFTP_FLAGS) tftp.c tftp_test.c -o build/tftp-test-mips
	qemu-mips -L $(TFTP_TC) build/tftp-test-mips
