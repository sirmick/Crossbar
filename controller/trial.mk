# Standalone, run from controller/. GNU ld wrapping is test-only.
CC ?= cc
STAGING_DIR ?=
TC = $(wildcard $(STAGING_DIR)/toolchain-mips_24kc_*)
SRC = trial_test.c trial.c ledger.c sha256.c
DEPS = $(SRC) trial.h ledger.h sha256.h ../shared/sha256_core.h trial.mk
FLAGS = -std=c11 -Wall -Wextra -Werror -Wl,--wrap=fsync

.PHONY: test-trial test-trial-sanitize test-trial-mips
test-trial: build/trial-test
	$<
test-trial-sanitize: build/trial-test-san
	$<
test-trial-mips: build/trial-test-mips
	qemu-mips -L $(TC) $<

build/trial-test: $(DEPS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -Os $(FLAGS) $(SRC) $(LDFLAGS) -o $@

build/trial-test-san: $(DEPS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -g -O1 -fsanitize=address,undefined \
		-fno-sanitize-recover=all $(FLAGS) $(SRC) $(LDFLAGS) -o $@

build/trial-test-mips: $(DEPS)
	test -n "$(STAGING_DIR)" && test "$(words $(TC))" = 1
	mkdir -p build
	$(TC)/bin/mips-openwrt-linux-gcc -Os $(FLAGS) $(SRC) -o $@
