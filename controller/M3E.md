# M3E • Explicit Apply

The operator initiates one deployment of an immutable published snapshot
to one enrolled switch. Publication alone, boot, discovery, heartbeat and
reconnection never start an apply. A switch continues forwarding its last
saved settings offline. No flash writes for discovery or freshness.

Keep M1/M2 enrollment and M3D publication. Use native Ethernet in one L2
domain and ordinary TFTP on routed IP networks. Share RAM validation and
the existing OM timed rollback engine. See [deployment](M3E-protocol.md).

M3EP, M3EJ and the earlier transaction and ledger studies are historical.
Their complete sources and measurements remain at 9e7ad5f7 on
`archive/m3e-ledger-study`. Those prototypes assumed that automated
reconciliation and durable proof of every attempt were required.
Explicit retries allow the operator to resolve uncertainty instead.
No activation grant ledger, persistent tickets, new enrollment epochs,
boot counters or independent forwarding overlays in the active design.

## Persistence decision

Use one startup configuration for local and managed changes. After a
confirmed Apply, save running settings through the existing OM save job.
Preserve the local binding and credentials during the merge. The
[one-sector boot contract](../om/DESIGN.md) is accepted for M3. This
supersedes the M3ED study as a deployment requirement. No new journal,
flag, scratch allocation or startup format.

The interruption gate is recovery without a working controller. The
switch must boot and allow local management or a factory reset. A partial
change is acceptable if the operator can recover. No atomic transition
or persistent controller log is required for this gate.

A successful save must pass readback and survive an offline reboot.
An interruption may lose the configuration, credentials and enrollment.
Blank or invalid startup must boot the embedded defaults with local
management available. This can change forwarding and require re-enrollment.
Leave the damaged sector untouched until an explicit save. Firmware,
loader and factory data are assumed intact. This does not guarantee
recovery from damage to any of those regions.

M3EU uses emulated NOR only. The normal images and RAM-only profiles
retain their behavior. No physical writes or deployment. Elder stays on M1.

## Combined transport simulation

Use `RX=dualram` for one compact application per board. At explicit
Apply, the switch selects native Ethernet for an L2 binding or UDP/TFTP
for a binding with a controller address. It retains that selection in the
existing offer through confirmation. A missing socket or expired peer
cannot trigger fallback. Both paths share the receiver, OM job, deadline
and optional save. The Linux test daemons still exercise separate paths.

With `SAVE=sim` the version ends in `-dualsave`. Omit `SAVE` for volatile
trials (`-dualram`) and omit `--save` from both harness commands. Use the
[Ethernet](l2_rx_test.md) and [routed](routed-tests.md) prerequisites.
Build sequentially because the generated version and web files are shared.

```bash
set -e
make -j4 -C controller all build/rtlpgd-ram build/rtlpgd-routed-ram
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=dualram SAVE=sim)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    python3 -B tools/resource_gate.py "$(dirname "$image")" --baseline doc/sched/baseline/gate-8x.json
    make "${flags[@]}" check-banks
    for scenario in confirm lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" --save --ram-case "$scenario"
    done
    for scenario in confirm queued-ack lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/routed_ram_test.py "$image" --save --ram-case "$scenario"
    done
done
```

## Budget

Use the shared SHA-256 implementation to match M3D without a second
algorithm or new runtime dependency. Keep RC1 CRC and canonical validation.
The digest provides corruption detection only. The firmware probe remains
opt-in. Measure with actual callers and controller ticks before selecting
features. The default build retains the existing ChaCha20 objects.

## Compact baseline

Fresh builds from the checkpoint with the repo's patched SDCC, help on.
Free bytes by bank from banks.txt, XDATA used from the application .mem,
minimum observed unused internal stack from the firmware's paint counter.

| Machine | OM_DBG | B1 | B2 | B3 | XDATA used | Stack left |
|---|---:|---:|---:|---:|---:|---:|
| KEEPLINK_KP_9000_9XHPML_V1_2 | 1 | 1009 | 1077 | 1037 | 25185 | 112 |
| SWGT024_V2_0_UNMANAGED | 1 | 990 | 1017 | 1066 | 25185 | 112 |
| KEEPLINK_KP_9000_9XHPML_V1_2 | 0 | 2291 | 2284 | 2303 | 25154 | 113 |
| SWGT024_V2_0_UNMANAGED | 0 | 2268 | 2273 | 2287 | 25154 | 113 |

Default application resident code and constants through XINIT end at
0x3b18 exclusive, leaving 1256 B below 0x4000. Reserve that margin for
resident needs. Each banked object must fit its placement. Disabling
state.dbg buys 3755 B total but costs diagnostic coverage. The help blob
has only 38 B free by default and 12 B with debug off. Check help size
when adding schema rows. Both profiles report the same VERSION_SW at a
given commit. Distinguish incompatible profiles before using build strings
as schema identities.

Default contiguous XDATA gap [0x6262,0xbf00) is 23710 B before the fixed
ChaCha20 workspace (crypto/chacha20.c). Reserve the crash record at
0xbfe0 as well. Two 4096 B arrays leave 15518 B before new state. The map
already includes running, candidate and rollback objects spaced 2432 B
apart. Internal stack capacity is 151 B by default, 152 B without debug.
Keep SHA workspace in XDATA. Verify stack paint under load.

Reproduce in a clean checkout with the patched toolchain available.

```sh
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    for dbg in 1 0; do
        make -j8 MACHINE="$m" LAYOUT=compact OM_DBG="$dbg" || exit 1
    done
done
```

Boot each generated boot image with rtlsim --image IMAGE --cycles 0
--quiet --board BOARD.json using the matching lowercase machine name,
UART only, factory fixtures, no NIC. Issue the following, waiting for
rolled_back after reading the trial hostname.

```
get sys.hostname
set sys.hostname m3etest
apply 2
get sys.hostname
get state.cfg.apply
get sys.hostname
get state.sched.task.ctrl
get state.health
get state.sched.task.cfg
```

Both simulated boards (RTL8373 2 MiB and RTL8372 512 KiB) in both
profiles restored the original hostname, with zero hardware timeouts.
Observed maxima were 165 us for unenrolled ctrl and 1204 us for cfg.
These are light local transactions. The 50 ms scheduler overrun threshold
is a ceiling. Measure worst-case decode, hash, network callbacks, full
VLAN/LAG apply, undo, and concurrent control traffic separately.

## M3EM internal RAM check

The two opt-in receiver profiles exceeded the KeepLink internal RAM
baseline before 1de5c668. Both now use 89 bytes direct, 8 overlay and 3
bit storage against the unchanged 90/8/3 limits. Stack capacity grew
from 128 to 147 bytes. The SDCC round uses a stack frame, so observed
unused stack during the isolated receipt checks fell from 79 to 77 bytes.
These are fixture measurements. All banks still warn about code space.

Reproduce with the compact flags in [Ethernet](l2_rx_test.md) and
[routed](routed-tests.md), building each profile separately. Run make
gate with the same flags. To compare SWGT024 against the KeepLink baseline
as well, run `python3 -B tools/resource_gate.py "$build" --baseline doc/sched/baseline/gate-8x.json`.
The tightest measured bank on 1de5c668 was 31 bytes free on routed
SWGT024. Recheck after linking actual callers. No baseline changes.

## Network RAM trial fit at 375ad800

Fresh compact builds using patched SDCC and the flags below. Build one
profile at a time per checkout since version.h is shared. Both simulator
profiles disable help and debug, retain local CLI recovery and refuse save.
They are separate images. The ordinary firmware has no network Apply path.

```sh
set -e
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    for rx in routedram l2ram; do
        make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX="$rx"
        make MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX="$rx" gate check-banks
    done
done
```

| Board | Profile | Free bytes B1/B2/B3 | Direct/overlay/bit bytes | XDATA | Stack capacity |
|---|---|---|---|---:|---:|
| KeepLink RTL8373 | routedram | 6/74/72 | 87/8/3 | 32174 | 149 |
| SWGT024 RTL8372 | routedram | 14/42/52 | 87/8/3 | 32174 | 149 |
| KeepLink RTL8373 | l2ram | 286/206/237 | 89/8/3 | 32170 | 147 |
| SWGT024 RTL8372 | l2ram | 224/268/193 | 89/8/3 | 32170 | 147 |

Cross-bank checks and the explicit KeepLink RAM baseline passed on both
boards. All banks warn. The routed SWGT024 build used best-fit placement.
Small changes to generated strings or object sizes can change placement.
The .mem stack capacity is a link measurement. Use simulator stack paint
to assess the actual workload. These counts cover a one-shot hostname
fixture with no persistence. They do not establish room for general Apply.

## M3EZ • Measured savings before feature changes

Measurement baseline e3344ea4, with the same compact trial features,
version string and unchanged resource limits. Only evidence is included
here. Prototype commits remain on local controller/m3e-size-* branches.

| Experiment | Commit | Routed bytes saved | L2 bytes saved |
|---|---|---:|---:|
| [Bank balancing](../doc/sched/evidence/m3ez-packing.md) | 27c4de7d | 0 | 0 |
| [Direct receiver and digest calls](../doc/sched/evidence/m3ez-packing.md) | f2012c8c | 88 | 88 |
| [Five per-object SDCC settings](../doc/sched/evidence/m3ez-flags.md) | 7b435a69 | 85 | 85 |
| [Receiver and trial source changes](../doc/sched/evidence/m3ez-rxsize.md) | 24567b16 | 38 | 22 |
| [Separate configuration field IDs](../doc/sched/evidence/m3ez-constsize.md) | 712a4e2c | 126 | 126 |
| [Combined full links](../doc/sched/evidence/m3ez-packing.md#combination-check) | recipe at 86ea5d68 | 339 | 323 |

| Board | Routed free before → after | L2 free before → after |
|---|---:|---:|
| KeepLink RTL8373 | 152 → 491 B | 729 → 1052 B |
| SWGT024 RTL8372 | 108 → 447 B | 685 → 1008 B |

The combination passed the existing resource and bank checks, kept
factory records byte-identical, and passed eight isolated hostname
confirmation and lost-confirmation cases. Measured stack paint left
83 B routed and 81 B Ethernet. These samples do not qualify HTTP or
worst-case concurrent workloads. All banks still warn. Test every build
profile before adopting a change.

Prefer direct receiver calls first, with the digest included if the
larger placement group fits all callers. Then validate selective flags
under HTTP and CLI load. Keep the common area available for recovery.
Moving the receiver there freed 906 banked bytes, of which 839 moved
and 67 disappeared. This leaves just 534 common bytes before the routed
gate. A firmware profile decision and shared save design remain open.
