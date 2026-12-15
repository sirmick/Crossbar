# Standalone, run from controller/. GNU ld wrapping is test-only.
CC ?= cc
STAGING_DIR ?=
TC = $(wildcard $(STAGING_DIR)/toolchain-mips_24kc_*)
SRC = ledger_test.c ledger.c sha256.c
DEPS = $(SRC) ledger.h sha256.h ../shared/sha256_core.h ledger.mk
FLAGS = -std=c11 -Wall -Wextra -Werror -Wl,--wrap=fsync,--wrap=renameat,--wrap=write

.PHONY: test-ledger test-ledger-sanitize test-ledger-mips
test-ledger: build/ledger-test
	$<
test-ledger-sanitize: build/ledger-test-san
	$<
test-ledger-mips: build/ledger-test-mips
	qemu-mips -L $(TC) $<

build/ledger-test: $(DEPS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os $(FLAGS) $(SRC) $(LDFLAGS) -o $@

build/ledger-test-san: $(DEPS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined \
		-fno-sanitize-recover=all $(FLAGS) $(SRC) $(LDFLAGS) -o $@

build/ledger-test-mips: $(DEPS)
	test -n "$(STAGING_DIR)" && test "$(words $(TC))" = 1
	mkdir -p build
	$(TC)/bin/mips-openwrt-linux-gcc -Os $(FLAGS) $(SRC) -o $@
