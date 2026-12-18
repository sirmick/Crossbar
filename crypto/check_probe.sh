#!/bin/sh
# Run at repository root. Use temporary simulator memory and public vectors only.
set -eu
: "${OVS:=../ovs-rtlpg}"
: "${JOBS:=4}"
test -f "$OVS/tests/rtlsim_ctl.py"
if [ -z "${STAGING_DIR:-}" ]; then
    echo "Skipping QEMU MIPS (STAGING_DIR unset)" >&2
fi
run_test() {
    if [ "$suite" = record ]; then
        python3 -B crypto/test_record.py "$@"
    else
        python3 -B crypto/test_probe.py --suite "$suite" "$@"
    fi
}
for suite in chacha aes record; do
    run_test --sanitize
    if [ -n "${STAGING_DIR:-}" ]; then
        run_test --mips
    fi
    for machine in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
        set -- MACHINE="$machine" LAYOUT=compact OM_HELP=0 OM_DBG=0 \
            RX=managed DIGEST=1 OM_STRICT=1 M4_PROBE="$suite" CI=1
        make -j"$JOBS" "$@"
        image=$(make -s "$@" --eval='print-app: ; @echo $(OUTPUT)' print-app)
        python3 -B tools/resource_gate.py "$(dirname "$image")" --baseline doc/sched/baseline/gate-8x.json
        make -s "$@" check-banks
        board=$(printf '%s' "$machine" | tr '[:upper:]' '[:lower:]')
        PYTHONPATH="$OVS/tests" run_test --image "$image" --board "$OVS/boards/$board.json"
    done
done
