CC ?= cc
CFLAGS ?= -Os
CFLAGS += -std=c11 -Wall -Wextra -Werror
build/rtlpgd: rtlpgd.c ../shared/controller.h
	mkdir -p build
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ rtlpgd.c $(LDFLAGS)
