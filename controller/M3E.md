# M3E architecture review

Baseline e08902b8 on controller/m3-integration. Startup replacement is required on small switches. Physical storage design remains open. The active checkout is rtlpg-controller with Git
worktree ID rtlpg-m3-retry. The archived feat/controller plan at revision
94 and this checkout's revision 80 both predate the [integration
result](PLAN.md). The reconciled plan closes M3D and leaves M3T pending.
Wash now coordinates M3E in separate worktrees.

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

## Agreed direction and open design

On 512 KiB switches a confirmed and successfully persisted managed
configuration replaces startup. After a cold boot without the controller,
the last durable forwarding settings must return. Preserve local ownership,
credentials and recovery. Aim for the same semantics on 2 MiB.
The M3C overlay model remains evidence for failure cases. Its volatile
cold-boot fallback does not meet this requirement.

Support IP-independent native Ethernet delivery in a shared broadcast
domain and routed control with ordinary TFTP over UDP. Keep enrollment
and heartbeat compatibility. Current M3D serves enrolled UDP peers only.
Use common validation, trial, confirmation and persistence semantics.
A working management VLAN and CPU path are still required for L2.
An L2 acknowledgement alone cannot prove routed reachability.

## First wave

- M3EH measures incremental SHA-256 on both compact builds.
- M3EP specifies the transport and transaction contract with synthetic
  traces. Distinguish delivery, fresh activation grant, post-apply check-in
  and verified persistence. Address lost replies and durable attempt state.
- M3ES models power cuts during startup replacement on both geometries.
  All 128 compact sectors have consumers. Account for independent loader
  uploads, reset, release, upgrade, downgrade and local credential recovery.
  Report infeasibility explicitly where a guarantee requires changing a
  constraint. Never count L2 discovery as recovery of lost ownership.
- M3EV explores strict RAM decoding with local protected fields restored.
  Check canonical encoding, cross-field constraints and final merged size
  before activation. Leave boot salvage behaviour and local edits intact.

## Design gate

Review evidence independently and discuss the physical storage and
recovery contract with Mick before implementation. Resolve opt-in lifetime,
confirmation authority, offline restart, uncertain persistence, failed
undo, retry policy and bank budget. Reuse the cooperative OM transaction
engine where safe. No automatic promotion by unrelated local saves.
Keep Linux C11 and libc-only. No new runtime dependencies.

M3EC, M3EF and M3EA cover controller, receiver and approved transaction
integration. M3EI reviews the result before M3T isolated end-to-end
failure injection. Synthetic fixtures only, fresh network namespaces
for network tests, no physical writes or deployments. Elder stays on M1.

## Combined probe budget

Local experiment using an archive of a0685b82 plus the change from
3ab3698d to 5ecb67a5. Both probes are linked without callers. Use the
patched toolchain with the common comparison version for each machine
listed above. Set dbg and help to the values in the table.

```sh
make -j6 MACHINE="$m" LAYOUT=compact DIGEST=1 OM_STRICT=1 \
    OM_DBG="$dbg" OM_HELP="$help" GIT_VERSION=3ab3698d SDCC_REV=8954637b
make -j4 -C test -f om_strict.mk strict
```

| Debug | Help | KeepLink free B1/B2/B3 | SWGT024 free B1/B2/B3 | XDATA used | Stack capacity |
|---|---|---|---|---:|---:|
| 1 | 1 | placement failed | placement failed | — | — |
| 0 | 1 | 910/887/876 | 886/877/860 | 31839 | 131 |
| 0 | 0 | 1266/1248/1265 | 1228/1251/1250 | 31832 | 131 |

Both default-feature placements first failed on the 512-byte om/om_vlan
object. The two probes add 4205 banked bytes together in the debug-off,
help-on builds. Dropping help recovers 1106 bytes on either board.
There is no profile decision yet. Measure the incremental cost of each
transport, transaction state machine and journal before selecting features.
Retain diagnostic access during simulator qualification. Measure stack and
scheduler timing again with concurrent liveness and a real caller.

The combined source passed the host strict suite (108 cases per board
and two synthetic boundary cases). The dense KeepLink fixture grew from
3783 to 3851 bytes after local fields were merged. That leaves only 22
bytes below the proposed 3873-byte packed limit before additional framing.
A maximum public length alone cannot guarantee that a merged save fits.

## Crypto reuse constraint

Prefer existing implementations. The linked ChaCha20 stream cipher has
no production caller identified here. It cannot compute the public SHA-256
digest in shared/revision.h. The RC1 CRC checks the record itself and
cannot establish that the bytes match a particular M3D offer.

Keep DIGEST off by default. Before choosing a production implementation,
evaluate a single shared SHA-256 core with platform-specific scheduling
and storage. The existing controller/sha256.c assumes wide integer
promotions, a 64-word automatic schedule and synchronous processing.
A direct SDCC build needs review of those assumptions. Preserve controller
C11 portability, publication bytes and test vectors. Avoid adding new
primitives or a custom ChaCha construction. Any alternative to SHA-256
for delivery requires explicit protocol review. Plaintext lab delivery
remains unauthenticated.

## M3ER review evidence at c93d2d0f

In temporary archives, repeat the combined builds above with help on
and separate BUILDDIRs. Compare the normal link against omitting
crypto/chacha20.c from SRCS and crypto/chacha_8051.rel from ASM_OBJS.
The normal build still includes both objects. No production caller was
found. The stream cipher does not implement the publication digest.

| OM_DBG=0, OM_HELP=1 | With ChaCha20 | Without ChaCha20 | Gain |
|---|---|---|---:|
| KeepLink free B1/B2/B3 | 910/887/876 | 1157/1122/1130 | 736 B |
| SWGT024 free B1/B2/B3 | 886/877/860 | 1113/1135/1111 | 736 B |

All four debug-on builds failed bank placement. All four debug-off builds
linked with 31839 B of allocated XDATA and 131 B stack capacity. The
fixed workspace is outside that XDATA count. These are link experiments,
without receiver callers or concurrent load. No new crypto is needed for
the study. Sharing a compression core could reduce maintenance. Preserve
the host API and test the 4204-byte maximum publication checksum input
as well as the firmware's 4096-byte payload limit.

Before managed trials, test the timeout path with a failed undo.
om_settle records FAILED but emits rolled_back on every timed undo.
Keep rollback state until storage selection is verified. Ordinary confirm
queues a copy over it. Give managed trials exclusive confirmation authority,
an absolute deadline starting before apply and a distinct recovery fault.
Measure scheduler and stack headroom with live heartbeats, without the
simulation mailbox taking over ctrl.

The [progress-sector audit](recovery/replacement/progress.md) only
supports conditional reuse. Require proof of completed conversion, safe
bootstrap independent of torn startup, writer exclusion, rollback-safe
reset ordering, and a policy for serial installation of unaware images.
The [compact association](recovery/replacement/compact-association.md)
would require a revised STATUS exchange and retained ledger history.
Its illustrative 4006 B ceiling precedes any boot freshness mechanism.
Neither a sector reservation nor a durability policy is selected.

## Review outcome and next gates

Mick chose compatible rescue images (Wash decision
2156475f6a2a7e3f6bea42344a52739e). During an interrupted save, require
a recovery-aware image that resolves the journal before reading or changing
startup. Keep the loader and serial rescue path. An operator forcing an
unaware image through serial recovery during this window is outside the
guarantee. The existing loader cannot enforce this restriction. A planned
downgrade must drain and verify pending state, check compatibility and
prevent stale replay. This decision does not allocate 0x7e000.

Use SHA-256 for the existing M3D publication digest. Prefer a single source
for the controller and bounded firmware compression work. Keep ChaCha20
available in source for future use. Its stream cipher cannot compute this
digest. Do not add new primitives. The digest detects corruption, and
authenticated delivery remains a separate milestone.

M3EO fixes local rollback reporting. M3EB assesses a shared SHA-256 core.
M3EJ tests a tagged journal with synthetic power cuts. M3ED requires a
further design decision before implementing persistence. M3EC can proceed
with the transport-independent host attempt ledger in parallel.
