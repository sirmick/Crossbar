CC ?= cc
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Werror
.PHONY: all test-import
all: build/rtlpgd build/rtlpg-import build/rtlpg-compile build/rtlpg-publish

PUBLISH_READER = publication.c sha256.c
PUBLISH_HEADERS = publication.h publish.h sha256.h ../shared/sha256_core.h \
	../shared/revision.h \
	../shared/controller.h ../shared/tftp.h
DAEMON_SRC = rtlpgd.c delivery.c tftp.c $(PUBLISH_READER)
build/rtlpgd: $(DAEMON_SRC) delivery.h ../shared/l2_config.h $(PUBLISH_HEADERS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $(DAEMON_SRC) $(LDFLAGS)

# Isolated M3EX simulator only. Never part of all.
build/rtlpgd-ram: $(DAEMON_SRC) delivery.h ../shared/l2_config.h $(PUBLISH_HEADERS) apply.c apply.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -DSIM_L2_RAM -o $@ $(DAEMON_SRC) apply.c $(LDFLAGS)

.PHONY: test-l2-ram
test-l2-ram: build/rtlpgd-ram
	$(CC) $(CPPFLAGS) $(CFLAGS) -DSIM_L2_RAM -o build/l2-ram-test $(L2_TEST_SRC) apply.c $(LDFLAGS)
	build/l2-ram-test

build/rtlpg-import: import.c ../shared/controller.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ import.c $(LDFLAGS)

test-import: build/rtlpg-import
	python3 -B import_test.py

.PHONY: test-compile test-compile-mips
build/codec.inc: codec/generate.py ../tools/rtlpg_client.py ../tools/om_gen.py \
		../schema/registry.txt $(wildcard ../schema/*.py) \
		../machine/machines.json $(wildcard ../machine/pcb/*.c)
	mkdir -p build
	python3 -B $< > $@.tmp && mv $@.tmp $@

build/rtlpg-compile: compile.c compile.h build/codec.inc
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS)

test-compile: build/rtlpg-compile build/rtlpg-import
	python3 -B compile_test.py $<

test-compile-mips: build/codec.inc build/rtlpg-import
	sh codec/check-mips.sh

PUBLISH_SRC = publish.c compile.c $(PUBLISH_READER)
PUBLISH_DEPS = $(PUBLISH_HEADERS) compile.h build/codec.inc

build/rtlpg-publish: $(PUBLISH_SRC) $(PUBLISH_DEPS)
	$(CC) $(CPPFLAGS) $(CFLAGS) -DCOMPILE_LIBRARY -o $@ $(PUBLISH_SRC) $(LDFLAGS)

build/publish-test: publish_test.c $(PUBLISH_READER) $(PUBLISH_HEADERS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ publish_test.c $(PUBLISH_READER) $(LDFLAGS)

.PHONY: test-publish test-publish-mips test-publish-sanitize
test-publish: build/rtlpg-publish build/publish-test build/rtlpg-compile
	python3 -B publish_test.py build/rtlpg-publish build/publish-test

PUBLISH_TC = $(wildcard $(STAGING_DIR)/toolchain-mips_24kc_*)
test-publish-mips: build/rtlpg-compile
	test "$(words $(PUBLISH_TC))" = 1
	$(PUBLISH_TC)/bin/mips-openwrt-linux-gcc $(CFLAGS) -DCOMPILE_LIBRARY -o build/rtlpg-publish-mips $(PUBLISH_SRC)
	$(PUBLISH_TC)/bin/mips-openwrt-linux-gcc $(CFLAGS) -o build/publish-test-mips publish_test.c $(PUBLISH_READER)
	python3 -B publish_test.py build/rtlpg-publish-mips build/publish-test-mips qemu-mips -L $(PUBLISH_TC)

PUBLISH_SAN = -g -fsanitize=address,undefined -fno-sanitize-recover=all -no-pie
test-publish-sanitize: build/rtlpg-compile
	$(CC) $(CFLAGS) $(PUBLISH_SAN) -DCOMPILE_LIBRARY -o build/rtlpg-publish-san $(PUBLISH_SRC)
	$(CC) $(CFLAGS) $(PUBLISH_SAN) -o build/publish-test-san publish_test.c $(PUBLISH_READER)
	python3 -B publish_test.py build/rtlpg-publish-san build/publish-test-san

include tftp.mk
include delivery.mk

.PHONY: test-publish-delivery
test-publish-delivery: all
	sudo -n unshare --net python3 -B publish_delivery_test.py

.PHONY: test-publish-delivery-mips
test-publish-delivery-mips: test-compile-mips test-publish-mips
	PUBLISH_DELIVERY_TEST=1 sh check-mips.sh

.PHONY: test-apply test-apply-sanitize test-apply-mips
APPLY_SRC = apply.c apply_test.c
test-apply:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o build/apply-test $(APPLY_SRC) $(LDFLAGS)
	build/apply-test

test-apply-sanitize:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) $(PUBLISH_SAN) -o build/apply-test-san $(APPLY_SRC) $(LDFLAGS)
	build/apply-test-san

test-apply-mips:
	test "$(words $(PUBLISH_TC))" = 1
	mkdir -p build
	$(PUBLISH_TC)/bin/mips-openwrt-linux-gcc $(CFLAGS) -o build/apply-test-mips $(APPLY_SRC)
	qemu-mips -L $(PUBLISH_TC) build/apply-test-mips

# Host-only adapter for the serial rtlsim harness.
build/sim-apply.so: sim_apply.c apply.c apply.h sha256.c $(PUBLISH_HEADERS)
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -fPIC -shared -o $@ sim_apply.c apply.c sha256.c $(LDFLAGS)

.PHONY: test-apply-bridge
test-apply-bridge: build/sim-apply.so
	python3 -B sim_apply.py

L2_TEST_SRC = l2_test.c delivery.c tftp.c $(PUBLISH_READER)
.PHONY: test-l2 test-l2-mips
test-l2:
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o build/l2-test $(L2_TEST_SRC) $(LDFLAGS)
	build/l2-test

test-l2-mips:
	test "$(words $(PUBLISH_TC))" = 1
	mkdir -p build
	$(PUBLISH_TC)/bin/mips-openwrt-linux-gcc $(CFLAGS) -o build/l2-test-mips $(L2_TEST_SRC)
	qemu-mips -L $(PUBLISH_TC) build/l2-test-mips
