# M3EB shared SHA-256 experiment

The hash fits alone. Budget the whole receiver before enabling it. With the
digest probe, SWGT024 has 1085 banked bytes left across three banks.
Removing state.dbg buys space at the cost of diagnostics. Direct RAM is
also tight. The stack starts at 0x7e with debug on, leaving only two more
directly addressable bytes below 0x80 for additional static allocations.

DIGEST=1 links the engine with no caller. DIGEST=sim adds an rtlsim-only
mailbox and borrows the ctrl step during synthetic jobs, suspending normal
controller work until the job completes. Leave both off for ordinary builds.
Profile filenames differ but VERSION_SW does not identify these variants.
No receiver, persistence or authentication. SHA-256 detects corruption only.

Call digest_begin once with stable XDATA input, then digest_step until it
returns one. One caller owns the engine and must check begin's return.
Each step handles eight rounds, including up to 32 input bytes or final
output. The 16-word circular schedule avoids a full expanded block.
Padding is generated on demand. At 4096 bytes this takes 65 blocks or
520 steps. Both adapters include [the same core](../shared/sha256_core.h)
to keep SDCC calls and constants in one bank. SHA256_SLICED selects
persistent XDATA and on-demand input for firmware. The host uses
per-call automatic storage, a synchronous loop and full 64-bit padding
length, including for the 4204-byte maximum M3D checksum input. SDCC's reentrant convention on
sigma puts its arguments and temporaries on the stack to avoid exhausting
direct RAM. The engine itself remains single-job.

## M3EB measurements

Compact with debug and help on, GIT_VERSION=3df7b5a7, SDCC_REV=8954637b.
Free bytes per bank, comparing against the original DIGEST=1 at 3df7b5a7.

| Board | Default | Original probe | Shared probe | Shared sim |
|---|---:|---:|---:|---:|
| KeepLink RTL8373 | 1009/1077/1037 | 152/113/134 | 391/351/393 | 338/351/354 |
| SWGT024 RTL8372 | 990/1017/1066 | 151/108/90 | 332/384/369 | 341/329/323 |

DIGEST=1 and DIGEST=sim omit both unused ChaCha20 objects, saving 736
banked bytes. The default still links both. The digest remains in bank 2.
Both boards used 25334 XDATA bytes with DIGEST=1 and 29465 with the
mailbox, with 130 bytes of stack capacity in both profiles. Both UART
simulations matched the earlier timing and stack observations below.
OpenWrt MIPS 24Kc GCC 14.4 at -Os reported a 160-byte compress frame
(previously 320) and unchanged 224-byte sha256 frame via -fstack-usage.

## Historical M3EH measurements with ChaCha20 linked

Compact, help on, patched sdcc-1397895099, baseline 3ab3698d and local
slice with GIT_VERSION fixed to the same value. A dirty suffix added 12
banked bytes in a separate build. Free bytes from banks.txt before and
after DIGEST=1, with the engine's assigned bank in the last column.

| Board | OM_DBG | Baseline B1/B2/B3 | Engine B1/B2/B3 | Bank |
|---|---:|---:|---:|---:|
| KeepLink RTL8373 | 1 | 1009/1077/1037 | 152/113/134 | 2 |
| SWGT024 RTL8372 | 1 | 990/1017/1066 | 151/108/90 | 2 |
| KeepLink RTL8373 | 0 | 2291/2284/2303 | 1405/1389/1360 | 1 |
| SWGT024 RTL8372 | 0 | 2268/2273/2287 | 1388/1371/1345 | 1 |

All four links add 2724 banked bytes, 149 XDATA bytes and 21 direct
bytes. Resident XINIT end stayed at 0x3b17/0x3b18 respectively with debug
and 0x39ee on both without. Application .mem with debug shows XDATA
25185 → 25334 and stack capacity 151 → 130. Without debug these are
25154 → 25303 and 152 → 131. Input and output belong to the caller.

With debug, the simulator harness adds another 4131 XDATA and 92 banked
bytes, leaving 109/122/76 and 105/62/90 free respectively. On both boards
an idle baseline six seconds after prompt showed ctrl.max_us 165 and
stack_headroom 115. After synthetic jobs these were 2998 and 87 with zero
hardware timeouts. These are observed task maxima and whole-system stack
paint minima. The 4096-byte job took 5.233 s on KeepLink and 5.193 s on
SWGT024 from observed start to completion including scheduler sleeps
(5 ms requested after each slice). No NIC, concurrent delivery, apply or
hardware load was tested. A real caller needs its own cadence, liveness
checks and stack measurements under load.

## Reproduce from a clean tree

Use bash, the patched compiler and an existing local ovs-rtlpg checkout
with rtlsim built. Set OVS to its directory. The host test uses hashlib
and a temporary native shared library. The simulator uses its local
control socket to stage synthetic bytes and reads counters on UART.

```sh
set -e
python3 crypto/test_digest.py
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    for d in 1 0; do
        for mode in 0 1; do
            make -j4 MACHINE="$m" LAYOUT=compact OM_DBG="$d" DIGEST="$mode"
        done
    done
    make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=1 DIGEST=sim
    image=$(make -s MACHINE="$m" LAYOUT=compact OM_DBG=1 DIGEST=sim \
        --eval='print-boot: ; @echo $(BUILDDIR)/rtlplayground-boot-$(FILENAME_EXTENSION).bin' print-boot)
    PYTHONPATH="$OVS/tests" python3 -B crypto/sim_digest.py "$image" \
        "$OVS/boards/${m,,}.json"
done
```
