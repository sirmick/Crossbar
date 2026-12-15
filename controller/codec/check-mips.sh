#!/bin/sh
set -eu
: "${STAGING_DIR:?set STAGING_DIR to the OpenWrt staging_dir}"
set -- "$STAGING_DIR"/toolchain-mips_24kc_*
[ "$#" -eq 1 ]
tc=$(realpath "$1")
"$tc/bin/mips-openwrt-linux-gcc" -Os -std=c11 -Wall -Wextra -Werror -s \
    -o build/rtlpg-compile-mips compile.c
wc -c build/rtlpg-compile-mips
python3 -B compile_test.py qemu-mips -L "$tc" build/rtlpg-compile-mips
