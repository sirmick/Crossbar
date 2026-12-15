#!/bin/sh
# Run the unmodified network tests against a target daemon under Linux user-mode
# QEMU. Only the temporary copy gets a wrapper. The native build stays usable.
set -eu
: "${STAGING_DIR:?set STAGING_DIR to the OpenWrt staging_dir}"
set -- "$STAGING_DIR"/toolchain-mips_24kc_*
if [ "$#" -ne 1 ] || [ ! -x "$1/bin/mips-openwrt-linux-gcc" ]; then
    echo 'Expected one MIPS 24Kc OpenWrt toolchain' >&2
    exit 2
fi
tc=$(realpath "$1")
qemu=$(command -v qemu-mips)
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir "$tmp/build"
cp daemon_test.py udp_test.py "$tmp/"
"$tc/bin/mips-openwrt-linux-gcc" -Os -std=c11 -Wall -Wextra -Werror -s \
    -o "$tmp/build/rtlpgd-mips" rtlpgd.c
wc -c "$tmp/build/rtlpgd-mips"
ln -s "$tc" "$tmp/build/runtime"
ln -s "$qemu" "$tmp/build/emulator"
cat > "$tmp/build/rtlpgd" <<'WRAP'
#!/bin/sh
bin=$(dirname "$0")
exec "$bin/emulator" -L "$bin/runtime" "$bin/rtlpgd-mips" "$@"
WRAP
chmod +x "$tmp/build/rtlpgd"
for test in daemon_test udp_test; do
    sudo -n unshare --net python3 -B "$tmp/$test.py"
done
