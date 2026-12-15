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
tests="daemon_test udp_test"
programs=rtlpgd
set -- publication.c sha256.c
if [ "${PUBLISH_DELIVERY_TEST:-0}" = 1 ]; then
    tests=publish_delivery_test
    programs="rtlpgd rtlpg-import rtlpg-compile rtlpg-publish"
    cp routed_test.py publish_delivery_test.py "$tmp/"
    cp build/rtlpg-compile-mips build/rtlpg-publish-mips "$tmp/build/"
    "$tc/bin/mips-openwrt-linux-gcc" -Os -std=c11 -Wall -Wextra -Werror -s -o "$tmp/build/rtlpg-import-mips" import.c
elif [ "${DELIVERY_TEST:-0}" = 1 ]; then
    set -- -DDELIVERY_TEST delivery-stub.c
    tests="$tests delivery_test"
    cp delivery_test.py "$tmp/"
fi
cp daemon_test.py udp_test.py "$tmp/"
"$tc/bin/mips-openwrt-linux-gcc" -Os -std=c11 -Wall -Wextra -Werror -s \
    -o "$tmp/build/rtlpgd-mips" rtlpgd.c delivery.c tftp.c \
    "$@"
wc -c "$tmp/build/rtlpgd-mips"
ln -s "$tc" "$tmp/build/runtime"
ln -s "$qemu" "$tmp/build/emulator"
for program in $programs; do
    cat > "$tmp/build/$program" <<'WRAP'
#!/bin/sh
bin=$(dirname "$0")
exec "$bin/emulator" -L "$bin/runtime" "$0-mips" "$@"
WRAP
    chmod +x "$tmp/build/$program"
done
for test in $tests; do
    sudo -n unshare --net python3 -B "$tmp/$test.py"
done
