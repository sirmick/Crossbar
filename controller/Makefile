CC ?= cc
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Werror
.PHONY: all test-import
all: build/rtlpgd build/rtlpg-import build/rtlpg-compile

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

build/rtlpg-compile: compile.c build/codec.inc
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ $< $(LDFLAGS)

test-compile: build/rtlpg-compile build/rtlpg-import
	python3 -B compile_test.py $<

test-compile-mips: build/codec.inc build/rtlpg-import
	sh codec/check-mips.sh
