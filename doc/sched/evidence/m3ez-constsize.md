# M3EZC • Separate configuration field IDs

Measurement only on controller/m3e-size-constsize against e3344ea4.
**126 additional banked bytes per image** on both compact boards in both
RAM profiles. The smallest routed margin grows from 6 to 75 B on KeepLink
and 14 to 56 B on SWGT024. Every bank still warns. This is a modest saving
with an extra table invariant and a runtime cost. No product selection.

## Where the bytes go

The baseline om_gen.rel BANKED area is 8162 B in all four builds. Offsets
in om_gen.lst give the following breakdown, ending at 0x1fe2 exclusive.

| Start | Content | Bytes |
|---|---|---:|
| 0000 | om_str including terminators | 4505 |
| 1199 | enum pointers | 100 |
| 11fd | message pointers | 66 |
| 123f | 282 field descriptors | 1692 |
| 18db | limits | 144 |
| 196b | config defaults | 331 |
| 1ab6 | 44 objects | 1012 |
| 1eaa | first-letter and next indices | 96 |
| 1f0a | handler pointers | 216 |

The generator already shares strings including suffixes. For perspective,
counting emitted .ascii, .db, .dw, .byte and .word bytes in application
bank areas in the original .lst files named by banks.txt gives this
inventory. Count columns 13–33 including continuation rows and relocation
bytes. ASCII is the .ascii subset, excluding separate NULs. These are
directive counts including tables, not a bound on recoverable space.
Resident CONST is another 1507 B per map (including sched_gen.rel 191 B).

| Baseline | Bank data directives | ASCII subset |
|---|---:|---:|
| KeepLink routedram | 17308 | 10578 |
| SWGT024 routedram | 17321 | 10591 |
| KeepLink l2ram | 17277 | 10551 |
| SWGT024 l2ram | 17290 | 10564 |

Largest contributors common to all four, in bytes (ASCII in parentheses),
are om_gen 8162 (3975), httpd/httpd 2394 (2178), om/om 1159 (902),
rtl837x_serdes 997 (366), boot 680 (645), rtl837x_stp 567 (486) and
crc16 512 (0). No changes to those other components.

## Prototype and cost

Only config needs RC1 field IDs. Emit config descriptors first and state
descriptors second in one array, keeping each object's field order. Replace
the two-byte descriptor pointer by a two-byte first index. The config
prefix has a parallel byte array of actual registry IDs including holes
in the numbering, out-of-order IDs and zero action placeholders. State
reads return zero without indexing that array. Object order, names, UI
IDs, RC1 ordering and help traversal stay unchanged. Regenerate the tables
and rebuild the reader together. No new library, packing ABI or change to
the supported ID width.

Before adoption, add a generator regression that checks the configuration
prefix and each object's first index against the actual field IDs. Include
action placeholders and zero state IDs. Independent review reconstructed
all 282 fields across 44 objects for the four compact build pairs. Matching
default.cfg alone only checks the Python-generated defaults. It cannot
establish that the C reader uses the correct indices.

Gross prediction from 187 redundant state IDs is 187 B. Measured table
cost is 282 × 5 + 95 = 1505 B, with om_gen.rel now 0x1f27 (7975 B).
The reader adds 61 B in om/om.rel (KeepLink 0x5a10 to 0x5a4d,
SWGT024 0x5a13 to 0x5a50), including index arithmetic and the ID lookup
for derived values, encode and decode. Both objects remain in B2.
Placement redistributes free space. The selected field scratch shrinks
by one XDATA byte. KeepLink l2ram also links one byte less CSEG
(0x2f89 to 0x2f88), excluded from the banked saving.

## Full links

All numbers in bytes. Common is remaining to the gate at 0x3f80
(add 128 for physical room to 0x4000). Direct/overlay/bit limits stay
90/8/3. Stack is capacity. XDATA is used. K is KeepLink RTL8373, S is
SWGT024 RTL8372. Each row passed the explicit 8x gate with three bank
warnings, linked checks and cross-bank checks.

| Board | RX | Version | B1/B2/B3 free | Sum | Common | D/O/B | Stack | XDATA |
|---|---|---|---|---:|---:|---|---:|---:|
| K | routedram | base | 6/74/72 | 152 | 1373 | 87/8/3 | 149 | 32174 |
| K | routedram | split | 81/122/75 | 278 | 1373 | 87/8/3 | 149 | 32173 |
| S | routedram | base | 14/42/52 | 108 | 1373 | 87/8/3 | 149 | 32174 |
| S | routedram | split | 56/111/67 | 234 | 1373 | 87/8/3 | 149 | 32173 |
| K | l2ram | base | 286/206/237 | 729 | 1422 | 89/8/3 | 147 | 32170 |
| K | l2ram | split | 308/284/263 | 855 | 1423 | 89/8/3 | 147 | 32169 |
| S | l2ram | base | 224/268/193 | 685 | 1422 | 89/8/3 | 147 | 32170 |
| S | l2ram | split | 248/274/289 | 811 | 1422 | 89/8/3 | 147 | 32169 |

## Reproduction and checks

Run under Bash at each revision with tag=base then tag=split in fresh
output directories. Repo patched toolchain sdcc-1397895099. Build serially
across profiles because generated headers are shared.

```bash
set -e
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
  for rx in routedram l2ram; do
    b=output/$tag-${m:0:2}-$rx
    make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX="$rx" GIT_VERSION=e3344ea4 BUILDDIR="$b"
    python3 -B tools/resource_gate.py "$b" --baseline doc/sched/baseline/gate-8x.json
    python3 -B tools/check_cross_bank.py "$b"
    grep '^A BANKED' "$b"/{om_gen,om/om}.rel
    if [[ $tag == split ]]; then cmp "${b/base/split}/default.cfg" "$b/default.cfg"; fi
  done
done
```

All four default.cfg pairs matched byte for byte. Prototype host checks passed.

```bash
make -C controller all test-import test-compile
make -j4 -C test build/test_om_codec.ok build/nohelp/test_om.ok build/test_om_gen.ok
test -f test/build/test_om.ok
test -f test/build/test_om_codec.ok
test -f test/build/nohelp/test_om.ok
test -f test/build/test_om_gen.ok
make -j4 -C test -f om_strict.mk strict
make -j4 -C test test-ram-apply
```

Import 7, compile 5, OM 1311, no-help 1282, generator pass, Python codec
94, strict 2 small and 108 per board, RAM Apply 1329. Dense public/merged
sizes 3783/3851 K and 3267/3335 S.

UART-only rtlsim d22ffce, fresh factory application images, no NIC or
persistent backing. Use rtlsim_ctl.Sim as in controller/sim_apply.py with
the matching lowercase board JSON, --quiet and application map. Wait for
the prompt, run 10 ms then idle 1100 ms. Send the commands below with CR,
waiting for the prompt (including *> with edits) and running 10 ms after
each. All eight runs returned ok with pairwise identical command output.

```
get sys.hostname
set sys.hostname consttest
diff
get state.health.stack_headroom
```

| Board | RX | diff µs base → split | Painted stack left both |
|---|---|---:|---:|
| K | routedram | 69961 → 70114 | 111 |
| S | routedram | 57861 → 57947 | 111 |
| K | l2ram | 69932 → 70075 | 109 |
| S | l2ram | 57840 → 57926 | 109 |

Single simulated time samples from before uart_write through the 10 ms
post-prompt run, including UART and scheduling. No worst-case inference.
Network receipt, full-load stack, MIPS, default firmware profiles, hardware
and persistent storage were outside this measurement. No merge or push.
