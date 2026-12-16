# M3EZ • Compact placement and direct call measurements

Isolated experiments on controller/m3e-size-packing, baseline e3344ea4.
No default changes selected. The builds use the repo-patched SDCC,
compact, debug off and help off throughout. Free bytes by bank below.
The hardware window has 49152 bytes per bank and three banks.

| Board | Profile | Baseline | Rebalance only | Receiver direct | Receiver and digest direct |
|---|---|---|---|---|---|
| KeepLink RTL8373 | routedram | 6/74/72 | 51/51/50 | 47/107/65 | 67/105/68 |
| SWGT024 RTL8372 | routedram | 14/42/52 | 35/39/34 | 39/78/58 | 98/46/52 |
| KeepLink RTL8373 | l2ram | 286/206/237 | 243/243/243 | 270/264/262 | 258/273/286 |
| SWGT024 RTL8372 | l2ram | 224/268/193 | 228/229/228 | 262/236/254 | 250/249/274 |

* 27c4de7d with M3EZ_BALANCE=1 swaps sets of up to two unpinned
  groups per side for at most 12 passes after the existing placer succeeds.
  Optimizing the smallest gap saves **zero** bytes. In fact it reduces
  room for a single large addition at a fixed placement. The regular
  placer already repacks after size changes. Leave it alone.
* a8b85aa5 makes the four cfg_rx entry points directly callable. The
  existing placer keeps whole caller groups together. It eliminates 67
  bytes in each full image. No hardcoded bank number.
* f2012c8c extends this to digest_begin and digest_step for 88 B total
  savings on each target. Agent, receiver and digest landed together in
  bank 3 on all four links. The resulting group reduces future placement
  flexibility. A resident caller must not call a banked routine directly.
  Keep the cross-bank checker and exercise every other caller profile
  before adopting this variant.

All 16 links passed the layout and cross-bank checks and the explicit
KeepLink resource baseline, with three bank warnings each. Every routed
build used 87/8/3 direct/overlay/bit storage bytes, 149 B stack capacity,
32174 B XDATA and common end 0x3a23. For L2 these were 89/8/3, 147 B,
32170 B and 0x39f2. This is static capacity only.

## Reproduce

At each revision use a clean output tree. Set M3EZ_BALANCE=1 in the
environment only for 27c4de7d. Changing an environment variable alone
does not force a relink. Keep the version constant across commits.

```sh
set -e
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
  for profile in routedram l2ram; do
    make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 \
      OM_STRICT=1 RX="$profile" GIT_VERSION=e3344ea4 SDCC_REV=8954637b
    bd=output/$m-compact-nohelp-nodbg-digest-1-strict-rx-$profile
    head -4 "$bd/banks.txt"
    python3 -B tools/resource_gate.py "$bd" --baseline doc/sched/baseline/gate-8x.json
  done
done
```

## Common-area tradeoff

A separate fresh archive of a8b85aa5 with config_rx.c added to
RESIDENT_SRCS in Makefile moves the directly callable receiver from
BANKED to CSEG. Its digest and OM callees retain banked entry points.
Repeat the four builds above without the optional rebalancer.

Do not combine this relocation with f2012c8c as tested. Resident code
can run with any switched bank active. The placer cannot co-locate a
resident caller with a switched target. Keep DIGEST_CALL banked for
this variant and check the linked addresses with check_cross_bank.py.

| Board | Profile | Bank bytes free | Total free | Common left to gate |
|---|---|---|---:|---:|
| KeepLink | routedram | 332/368/358 | 1058 | 534 |
| SWGT024 | routedram | 359/305/350 | 1014 | 534 |
| KeepLink | l2ram | 516/549/570 | 1635 | 583 |
| SWGT024 | l2ram | 509/521/561 | 1591 | 583 |

The additional 906 bank bytes come from 839 bytes of relocation and
67 bytes of actual savings. Common ends at 0x3d6a routed or 0x3d39 L2.
No other RAM delta. All four gates passed with three bank warnings each.
This consumes most of the room available for resident update/recovery
work. Prefer direct calls without relocation first.

## Runtime samples

Ran confirm and lost on both compact boards in separate fresh namespaces
for f2012c8c and for the common-area alternative, 16 passes total. Use
the invocation from controller/l2_rx_test.md and controller/routed-tests.md
with the application images above, matching map files, and only those two
scenarios. Both variants reproduced baseline trial observations within the
20/100 ms harness granularity. Routed dispatch to trial was 1.38/1.36 s,
confirmation 0.10/0.12 s and lost confirmation rollback 60.10/60.12 s
(KeepLink/SWGT024). Ethernet confirmation was 0.12 s and rollback 60.12 s.
Minimum reported unused stack on both boards was 81 B routed and 79 B L2
with both direct, 80 and 78 B with common-area placement. Baselines were
79 and 77 B. These fixtures cover one hostname change in simulated RAM.
They do not measure whole-system worst case or validate other profiles.

## Combination check

For a fresh isolated export of e3344ea4, overlay these diffs in order.
Run git diff in the repository and git apply in the export.

```sh
git diff e3344ea4..24567b16 -- om config_rx.c agent.c
git diff e3344ea4..712a4e2c -- om config_rx.c agent.c tools
```

Drop the four __banked annotations in both config_rx.c and config_rx.h
as in a8b85aa5 and make DIGEST_CALL empty as in f2012c8c. Leave the
original placer and common-area allocation unchanged. Add measure.mk
with the five selected target flags from 7b435a69, without the scheduler
experiment. No other switches change.

```make
$(BUILDDIR)/cmd_parser.rel: private OBJ_FLAGS :=
$(BUILDDIR)/httpd/httpd.rel: private OBJ_FLAGS += --noinduction
$(BUILDDIR)/om/om.rel: private OBJ_FLAGS += --noinduction
$(BUILDDIR)/crypto/digest.rel: private OBJ_FLAGS += --noinduction
$(BUILDDIR)/rtl837x_port.rel: private OBJ_FLAGS += --noinduction
```

Repeat the four builds above with make -f Makefile -f measure.mk from
fresh output. In a reused directory ensure the affected objects rebuild.
Full links with the same toolchain and pinned version gave these margins.

| Board | RX | Free B1/B2/B3 | Total free | Net savings |
|---|---|---|---:|---:|
| KeepLink | routedram | 153/156/182 | 491 | 339 |
| SWGT024 | routedram | 147/134/166 | 447 | 339 |
| KeepLink | l2ram | 332/337/383 | 1052 | 323 |
| SWGT024 | l2ram | 322/370/316 | 1008 | 323 |

Across both boards, routed direct/overlay/bit bytes were 86/8/3,
stack capacity 150, XDATA 32169. L2 was 88/8/3, 148 and 32165.
Common end unchanged, all gates passed with three bank warnings each.
Matched default.cfg bytes. Host digest vectors, 1311 OM, 1282 no-help,
94 codec, generator and strict RX=1 (108 cases per board plus two size
boundaries) passed. The combined result differs from the sum of single
experiments. Those per-object flag savings depend on the source.

The same confirm/lost sample passed all eight isolated cases on the
combination. Minimum unused stack was 83 B routed and 81 B Ethernet,
four bytes more than the baseline observations. Peak scheduler pass
times were 3772/3778 µs routed and 3747/3754 µs Ethernet. Confirmation
and rollback times matched baseline within the polling intervals.
HTTP load, long-running CLI traffic, concurrent updates, physical timing
and other boards remain unqualified. The combined build is a sizing
experiment. No feature or production profile selection follows from it.
