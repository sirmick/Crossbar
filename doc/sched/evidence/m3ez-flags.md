# M3EZF • Selective SDCC flags on e3344ea4

**Five object changes recover 85 banked bytes on each image.** The smallest
routed margin rises from 6 to 75 B on KeepLink and from 14 to 62 B on
SWGT024. HTTP alone accounts for 57 B and one byte of direct RAM.
Including the scheduler recovers another 6 B total, with only 0–3 B more
in the tightest bank. All banks still warn. These are measurements for
a product decision. The normal build and resource thresholds are unchanged.

## Reproduce

Use a fresh isolated checkout of 7b435a69 with the repository's patched
`toolchain/sdcc-1397895099` present (SDCC 4.6.0 #16555, four patches).
Run from the root with no concurrent builds sharing generated headers.

```sh
python3 -B tools/m3ez_flags.py
```

The script requires a new `output/m3ez-flags` directory and creates it
itself. It leaves Make logs, experimental .mk files, object deltas in
sweep.tsv and each resource gate transcript there. Each build directory
ends with the last variant. Use a fresh checkout for a new run.
For each pair of machine and RX below, the script runs the equivalent of

```sh
make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 \
  RX="$rx" GIT_VERSION=e3344ea4 SOURCE_DATE_EPOCH=1797392551 BUILDDIR="$build"
# Repeat with -f Makefile -f "$variant_mk" for each cumulative experiment.
# Run after the baseline and every relink.
python3 -B tools/resource_gate.py "$build" --baseline doc/sched/baseline/gate-8x.json
```

K is KEEPLINK_KP_9000_9XHPML_V1_2 (RTL8373), S is SWGT024_V2_0_UNMANAGED
(RTL8372). The script uses lowercase board and profile initials, e.g.
`kr` for KeepLink routedram. The date is the base commit timestamp.

## Selection

Replay the KeepLink routedram compile lines for 46 hand-written banked C
objects, excluding boot, board init and generated sources. Keep other
flags fixed. Compare the BANKED area in .rel with current loopflags.mk
for default (-), --noinduction (i), --noinvariant (v), both (iv),
--noloopreverse (r) and --nolabelopt (l). Each row in sweep.tsv gives
variant minus current in bytes. The other three images test the same
shortlist by linking. No loader, boot, interrupt or resident flag changes.

| Stage first included | Object | Current → tested | B saved |
|---|---|---|---:|
| http | httpd/httpd | - → i | 57 |
| select | cmd_parser | i → - | 9 |
| select | rtl837x_port | v → iv | 8 |
| select | om/om | - → i | 8 |
| select | crypto/digest | - → i | 3 |
| all | sched_bank | - → i | 6 |

Each stage includes the previous changes. No other object shrank in
this sweep. This reverses the historical HTTP result in
[es-code-space.txt](es-code-space.txt) on a different source and feature
set. Neither r nor l beat the best loop settings. An exploratory
`--nogcse` compile of sfp.c without its usual v flag triggered SDCC
`validateLink` at SDCCicode.c:2501. Excluded that switch from the
repeatable sweep and all links. The search does not cover arbitrary
switch combinations or optimize bank placement.

## Linked results

Bytes free, including the minimum across the three 49152 B banks.
Normal placement, check_linked.py, check_cross_bank.py and the explicit
8x resource gate passed for all 16 links with three bank warnings each.
SWGT024 routedram base used best-fit placement. Placement changes explain
why a saving can reduce free space in a particular bank.

| RX | Board | Stage | B1 | B2 | B3 | Total | Min |
|---|---|---|---:|---:|---:|---:|---:|
| routedram | K | base | 6 | 74 | 72 | 152 | 6 |
| routedram | K | http | 63 | 74 | 72 | 209 | 63 |
| routedram | K | select | 75 | 87 | 75 | 237 | 75 |
| routedram | K | all | 75 | 93 | 75 | 243 | 75 |
| routedram | S | base | 14 | 42 | 52 | 108 | 14 |
| routedram | S | http | 55 | 46 | 64 | 165 | 46 |
| routedram | S | select | 64 | 62 | 67 | 193 | 62 |
| routedram | S | all | 67 | 65 | 67 | 199 | 65 |
| l2ram | K | base | 286 | 206 | 237 | 729 | 206 |
| l2ram | K | http | 226 | 296 | 264 | 786 | 226 |
| l2ram | K | select | 227 | 312 | 275 | 814 | 227 |
| l2ram | K | all | 317 | 228 | 275 | 820 | 228 |
| l2ram | S | base | 224 | 268 | 193 | 685 | 193 |
| l2ram | S | http | 220 | 278 | 244 | 742 | 220 |
| l2ram | S | select | 221 | 252 | 297 | 770 | 221 |
| l2ram | S | all | 221 | 258 | 297 | 776 | 221 |

Memory in bytes. Arrows compare base to each of http, select and all.
Common ends are exclusive through XINIT. Free common is measured to the
0x3f80 gate, with 128 more bytes to 0x4000 reserved. IRAM lists direct,
overlay and bit storage against limits of 90/8/3.

| RX | Board | Common end | Free common | IRAM | Stack capacity | XDATA used |
|---|---|---:|---:|---|---|---:|
| routedram | K | 0x3a23 | 1373 | 87/8/3 → 86/8/3 | 149 → 150 | 32174 |
| routedram | S | 0x3a22 | 1374 | 87/8/3 → 86/8/3 | 149 → 150 | 32174 |
| l2ram | K | 0x39f2 | 1422 | 89/8/3 → 88/8/3 | 147 → 148 | 32170 |
| l2ram | S | 0x39f2 | 1422 | 89/8/3 → 88/8/3 | 147 → 148 | 32170 |

On routed KeepLink, HTTP loses the one-byte handle_post temporary
`_handle_post_sloc0`. Its object OSEG shrinks by 3 B but the linked
overlay remains 8 B. XDATA and common are unchanged throughout.

A second run reproduced all bank and RAM counts. Common values above use
`output/m3ez-flags`. The earlier `output/flags/sl` run ended at 0x39f1
(1423 B free) for every SWGT024 l2ram stage. sched.mk hashes BUILDDIR
into the crash image ID. In crash.asm the high word 0x0504 allowed
`inc a` where 0xaba9 required a second immediate load. Keep BUILDDIR
fixed across variants. The crash ID itself cannot distinguish these
experiments because it omits the per-object settings.

## Limits

Disabling induction can add arithmetic per iteration. HTTP request parsing,
CLI, port lookup, OM and SHA work need timing and functional checks before
adoption. The scheduler variant also changes task_claim on a recurring
path. The prior [timing study](es-loop-flags.txt) covered different code.
A useful next check is simulator stack paint and step timing under web
requests and dense validation for http and select, with scheduler flags
held steady. Stack here is static capacity only. No simulator, network,
controller tests, hardware or flash operations were part of this offline
build experiment. No claim of runtime equivalence or production fit.
