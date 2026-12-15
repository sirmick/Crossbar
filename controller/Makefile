CC ?= cc
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Werror
.PHONY: all test-import
all: build/rtlpgd build/rtlpg-import build/rtlpg-compile build/rtlpg-publish

build/rtlpgd: rtlpgd.c ../shared/controller.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ rtlpgd.c $(LDFLAGS)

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

PUBLISH_READER = publication.c sha256.c
PUBLISH_SRC = publish.c compile.c $(PUBLISH_READER)
PUBLISH_HEADERS = publication.h publish.h sha256.h ../shared/revision.h \
	../shared/controller.h ../shared/tftp.h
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
