CC ?= cc
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Werror
.PHONY: all test-import
all: build/rtlpgd build/rtlpg-import

build/rtlpgd: rtlpgd.c ../shared/controller.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ rtlpgd.c $(LDFLAGS)

build/rtlpg-import: import.c ../shared/controller.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ import.c $(LDFLAGS)

test-import: build/rtlpg-import
	python3 -B import_test.py
