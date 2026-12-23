# Crossbar Controller

## Current checkpoint • M4 link simulation, 2026-12-18 UTC

On `controller/m3-integration`, the [replacement agent](M4-link.md)
recovers 2,907 banked bytes per board against the additive record probe.
KeepLink has 3,183 bytes free and SWGT024 has 3,139. Generating the hello
locally with Timer 2, RLDP and xorshift16 costs 190 bytes and frees 14
bytes of XDATA compared with simulator injection. All 16 isolated
transport and trial cases passed. Both ordinary managed applications
match the web-tested images byte for byte. No new hardware acceptance.

The [isolated C peer](M4-link.md#controller-peer) passed the 16-case
matrix on native Linux, ASan/UBSan and OpenWrt MIPS under QEMU. The Python
reference checks the C responses. Switch bank usage is unchanged. The
production daemon stays on M3.

Next add final save evidence so a controller can distinguish confirmed
RAM from verified startup after an interruption. Keep the link probe in
simulation and qualify cold-start uniqueness before hardware use.
Controller-driven web upgrades remain deferred.

For the next session, start with [the peer checks](M4-link.md#reproduce).
The interruption case cuts power before confirmation. For mid-write
recovery use the [managed power-cut test](managed.md). Neither the shared
schema nor M4 has been qualified on physical switches. The earlier
SWGT024 SFP configuration timing observation still needs bench review.

## M4 record experiment, 2026-12-18 UTC

See [the isolated record checks](../crypto/record.md). Both boards passed
framing, directional key derivation, authentication, replay and exhaustion
cases. Native sanitizers and QEMU MIPS passed both roles and transports.
The probe leaves 276 banked bytes on KeepLink and 232 on SWGT024.
No new transport is enabled. Next measure replacement of the plaintext
path and resolve reboot freshness within the available space. Preserve the
existing web updater. Controller-driven firmware upgrades are deferred.

The [web regression](managed.md#web-update-regression) passed two real
HTTP uploads to each virtual switch, with an intervening corrupted upload
refused. Both returned with the original loader, startup sector and web
access. No bench changes.

## M4 symmetric crypto measurements, 2026-12-18 UTC

See [the M4 plan](M4.md) and [probe results](../crypto/probe.md).
Both isolated suites passed known answers, independent comparisons,
sanitizers, QEMU MIPS and both SDCC board simulations. Prefer
ChaCha20-Poly1305 for the next measurement. It uses 169 more banked
bytes than AES-128-GCM and about 27% of its active time at 512 bytes.
The smaller board has 1,267 banked bytes remaining with this probe.

Never reuse plaintext-era keys for privileged control. There is no encrypted
network path, browser TLS stack or physical rollout in this checkpoint.
Do not flash the simulator-only probes.

## Shared OM schema, 2026-12-18 UTC

The new `-s-managed` candidates use [OMS1](../om/resource.md) and restore
serial Tab completion without history. Both board images gained 5,124
banked bytes from relocation, then spent 1,789 on completion. Net gain
3,335 bytes each. Internal RAM and the loader layout are unchanged.
The resource region now has 758 bytes free. Check it alongside code banks
before adding browser features.

| Board | Free B1/B2/B3 | Total banked free | XDATA to gate |
|---|---|---:|---:|
| KeepLink RTL8373 | 1362/1358/1355 B | 4,075 B | 7,496 B |
| SWGT024 RTL8372 | 1331/1347/1353 B | 4,031 B | 7,496 B |

Both board simulations passed serial completion, corrupted schema rejection,
UART reset, factory reset, old startup replay and a staged upgrade from
the preceding managed image. The loader and saved sector stayed identical.
The packaged browser decoder matched 282 fields, including generated scheduler
state. The KeepLink HTTP fixture served the same binary as firmware loaded.
All 32 dense virtual trials passed, including two power cuts. MIPS QEMU
confirmation passed for both transports on both boards. Minimum observed
stack headroom was 77 bytes. Peak scheduler pass was 45.908 ms on KeepLink
and 30.873 ms on SWGT024. The controller catalog is built separately.
The local output/schema-candidate directory holds checked install images
and sidecars. No bench flash for this change. Next, verify serial completion,
browser loading and startup timing on physical hardware when authorized.

## UART firmware acceptance, 2026-12-18 UTC

On controller/m3-integration, installed v0.1.0-75933aae-dirty-managed
on the KeepLink 8x first and then the SWGT024 512 KiB after the 8x
passed. These are local candidate builds, not a release. Both boards
entered their existing loader consoles. Verified the application readback,
backed up startup privately, tested the XMODEM handshake and sent only
the matching application. Loader and application CRC checks passed.
Startup sectors matched byte for byte after installation. The SWGT024
installation exceeded 100 seconds after transfer, and its first prompt
took over 35 seconds. Allow for slow flash and boot before intervening.

Both reported deploy idle, zero skipped records, clean settings and
unchanged public running and saved configuration, VLANs, LAG and IGMP.
Existing M1 heartbeats resumed on the 8x. The SWGT024 remained unenrolled. The controller service was left unchanged.
No physical managed configuration deployment was attempted.

Both reported one SFP_CONFIG overrun after startup. This was already
present on the 8x and new against the SWGT024 baseline. The displayed
402649 microseconds is a saturated value in sched_bank.c. Neither count
increased during 40 seconds of concurrent serial reads. Hardware timeout
counts stayed zero. Investigate SFP configuration timing on the 4+2
before treating hardware scheduler qualification as complete.

## Managed Apply candidate, 2026-12-18 UTC

Use [the managed profile](managed.md) for the next bench review.
RX=managed builds one compact application per board with local save and
a serial-only deploy command. The foreground rtlpgd-managed daemon arms
one published revision. Enrollment must be saved and clean. Managed
queries use a distinct kind, so ordinary delivery stays read-only.
The default service has no operator command channel.

| Target | Free B1/B2/B3 | XDATA | Minimum observed stack left |
|---|---|---:|---:|
| KeepLink RTL8373 | 292/204/244 B | 31,732 B | 77 B |
| SWGT024 RTL8372 | 224/277/195 B | 31,732 B | 77 B |

Both passed the original RAM baseline and cross-bank checks. All banks
warn. The smallest remaining bank has 195 bytes. Across the managed dense
runs, the longest observed scheduler pass was 45.908 ms on KeepLink.
The final native matrix passed 32 cases with serial dispatch after an
enrollment save and reboot. Ten confirmed saves survived offline boot,
twenty trials rolled back without saving and two interrupted writes
booted to defaults and accepted a local change. The MIPS daemon, publisher
and compiler passed confirmation on both paths and boards under QEMU.
Ordinary local saves and damaged startup recovery passed independently.

The simulated KeepLink loader upgraded an M1 cb5fda44 application and
preserved the original startup sector and M1 binding. An unmarked legacy
registry needs explicit mode selection before managed delivery. The dirty
SWGT024 bench firmware has no exact source match verified here.
The subsequent UART acceptance above supersedes the proposed bench order.

## M3T restart and bench baseline, 2026-12-18 UTC

On controller/m3-integration, the [restart simulations](M3T.md#controller-restart)
passed 12 cases with dense snapshots across both boards and transports.
Four in-flight confirmations reached the switch after daemon termination.
Each saved once and booted offline. All eight other attempts rolled back
without saving. Heartbeats resumed without another deployment.
[Offline tests](save_boot_test.md) also verified the combined reader on
both boards with old, new, erased, torn, bad-CRC and interrupted sectors.
Power was cut in the ordinary simulated writer. This is not an atomic save.

Read-only serial observations on the bench, with the existing firmware:

| Board | Firmware | Startup bytes | Scheduler overruns | Peak pass |
|---|---|---:|---:|---:|
| KeepLink RTL8373, 2 MiB | cb5fda44 | 112 | 1, SFP_CONFIG | 402.649 ms |
| SWGT024 RTL8372, 512 KiB | e760aa7-dirty | 78 | 0 | 43.413 ms |

Both loaders reported present. Both startup records loaded without skips.
During 40 seconds of concurrent status reads, both kept their initial
port states, clean configuration and zero hardware timeouts. No new
overruns. The KeepLink stayed online with another M1 ACK and active LACP. The historical SFP maximum is separate from the 276 µs
controller task maximum. No physical write, reset or service change.

**Acceptance criterion for interrupted configuration deployment.**
The switch must boot independently and remain locally recoverable.
Factory reset, re-enrollment and manual reconfiguration are acceptable.
Partial application is acceptable if the switch can recover. Atomic
rollback and a durable controller attempt record are outside this gate.

Both simulated boards passed the [managed power cut](M3T.md#managed-power-cut)
during a confirmed dense Ethernet save. Each booted to factory settings,
accepted a local hostname change and left flash outside startup intact.

The managed candidate above supersedes the dualram fixture for physical
acceptance. The dualram profile remains simulation-only.

## M3T virtual qualification, 2026-12-18 UTC

[Reproduce the stress and fabric tests](M3T.md). On controller/m3-integration
the same compact dualram SAVE=sim images passed all 18 dense trials.
The 2,048-byte snapshot fills all 64 VLAN slots. Six trials saved once
and booted offline with the original binding. Twelve rolled back without
saving. All ten routed runs served the login page and returned a busy
serial reply during strict validation. Each run used a fresh namespace.

| Board | Peak Ethernet pass | Peak routed pass | Minimum observed stack left |
|---|---:|---:|---:|
| KeepLink RTL8373 | 45.846 ms | 45.865 ms | 77 B |
| SWGT024 RTL8372 | 30.972 ms | 30.873 ms | 77 B |

The table covers the final dense matrix. An earlier dense KeepLink
routed run without concurrent reads reached 45.932 ms. Keep the 50 ms
gate. Timing on physical flash remains unverified.

A separate KeepLink–SWGT024 virtual fabric delivered 12/12 probes
across VLAN 30 during a local timed management VLAN change. Remote
management disappeared and returned after rollback. Two SWGT024s
also passed the companion trunk and cable-pull test. The fabric and
controller paths are tested separately. No bench changes.

## Combined transport simulation, 2026-12-18 UTC

Use [RX=dualram](M3E.md#combined-transport-simulation) for further
integration tests. One switch binary per board now handles either enrolled
transport. The simulation still requires an explicit operator action,
local opt-in and a fresh fixture for each attempt. Keep the separate
images for size comparisons. No hardware deployment.

Compact SAVE=sim with OM_HELP=0 and OM_DBG=0 on controller/m3-integration:

| Board | Free bytes B1/B2/B3 | Total free | Peak Ethernet pass | Peak routed pass |
|---|---|---:|---:|---:|
| KeepLink RTL8373 | 447/398/360 | 1,205 B | 45.846 ms | 45.865 ms |
| SWGT024 RTL8372 | 380/349/432 | 1,161 B | 30.855 ms | 30.873 ms |

Compared with the routed-only save profile built from the same sources,
both boards use 1,057 more banked bytes and 6 more XDATA bytes. The
combined build passes cross-bank and RAM checks with 89 direct, 8 overlay
and 3 bit-storage bytes. All banks warn. The space is split across banks
and cannot be treated as one contiguous allocation. Minimum observed
stack headroom was 77 bytes.

All 18 virtual network scenarios passed on the combined save images.
Six confirmed trials saved once and restarted offline. Twelve rolled
back without saving on lost, mismatched or delayed confirmation.
Both boards also passed volatile confirmation on each combined path,
confirmation on the separate save images and the read-only receipt
suites. All 12 builds passed the original RAM limits. Run the combined
commands above and the separate Ethernet and routed tests linked below.

No timing gate was relaxed. KeepLink has only 4.135 ms left to the
50 ms limit in the longest sample. These tests cover a 99-byte public
snapshot and two separate test daemons. See the dense qualification above for the larger fixture.

## M3E full snapshot simulation, 2026-12-18 UTC

The [trial handoff](M3E-protocol.md#full-snapshot-trials) now queues the
entire validated merge through the existing OM job. Public fields omitted
from RC1 take schema defaults. The switch retains the local binding and
web password. Pending edits, no change, and MAC changes block the trial.
Keep the management VLAN fixed for network trials and the IP mode and
configured IP fixed for routed trials. One explicit attempt per fresh
fixture. No hardware testing or deployment.

On controller/m3-integration with the serial editor cuts, the new
handoff costs 103 banked bytes on each routed build and adds no XDATA.
Separate compact SAVE=sim builds with help and debug disabled gave:

| Board | Transport | Free bytes B1/B2/B3 | Peak scheduler pass | Saved bytes |
|---|---|---:|---:|---:|
| KeepLink RTL8373 | Ethernet | 949/986/972 | 45.840 ms | 145 |
| KeepLink RTL8373 | Routed | 805/759/724 | 45.902 ms | 143 |
| SWGT024 RTL8372 | Ethernet | 918/980/965 | 30.849 ms | 145 |
| SWGT024 RTL8372 | Routed | 707/753/784 | 30.916 ms | 143 |

Run the [host and serial](sim_apply.md), [Ethernet](l2_rx_test.md)
and [routed](routed-tests.md) commands. Both boards passed 24 serial
and 18 network cases combined. The 99-byte snapshot changes hostname,
VLAN 23, PVIDs, a port name and a static LAG. Six network trials saved
once and survived offline boot. Twelve rolled back with no save.
An earlier fixture put the SWGT024 uplink into the LAG and lost
confirmation. PHY 4 maps to front port 1 there and port 5 on KeepLink.
The shared fixture now uses ports 2 and 3.

These results cover representative configuration changes and control
traffic. They do not qualify all forwarding combinations, address
migration or physical media.

## M3EU, 2026-12-16 UTC

The [single-sector decision](M3E.md#persistence-decision) supersedes
the earlier journal studies. Verified ec13c1aa from two clean builds,
one per board. The opt-in `SAVE=sim` profiles call the existing FL_SAVE
once after network confirmation. Records precede the RC1 header. The
switch reports simulator job 12 only after readback and completion.
The harness stops the daemon and resets the simulator. Firmware does
not reboot automatically. The controller has no durable settlement proof
from sending confirmation alone.

Both boards passed all 18 network scenarios combined in fresh virtual
namespaces. Six confirmed trials saved exactly once. Twelve failed trials
rolled back without a save. Booting offline retained the hostname, full
running and candidate settings and enrollment. There was no retry or
second save in the 61-second observation. See the [Ethernet](l2_rx_test.md),
[routed](routed-tests.md) and [offline boot](save_boot_test.md) commands.

| Board | Transport | Saved bytes | Trial to verified outcome¹ | Bank free B1/B2/B3 | Peak scheduler pass |
|---|---|---:|---:|---|---:|
| KeepLink RTL8373, 2 MiB | Ethernet | 98 | 95.544 ms | 279/204/228 | 45.840 ms |
| KeepLink RTL8373, 2 MiB | Routed | 96 | 78.003 ms | 7/73/65 | 46.043 ms |
| SWGT024 RTL8372, 512 KiB | Ethernet | 98 | 85.384 ms | 182/266/219 | 30.849 ms |
| SWGT024 RTL8372, 512 KiB | Routed | 96 | 88.002 ms | 63/38/0 | 31.064 ms |

¹ From observed trial window (job 7) to verified completion, including
network confirmation and polling. All six compact writer/reader builds
passed cross-bank and RAM checks. All save-profile banks warn. KeepLink
has less than 4 ms remaining to the 50 ms threshold in the longest sample.

The power cut occurred in the ordinary writer during record programming.
Both save profiles read the resulting sector and the erased, torn-header
and bad-CRC fixtures. They booted unbound with embedded defaults and left
the damaged sector untouched. Only the ordinary profile exercised explicit
CLI recovery save. Losing saved settings, credentials and enrollment on an
interrupted save remains an accepted risk.

Scope remains one simulated hostname change per fresh fixture, separate
Ethernet and routed images, help and debug disabled. General configuration
Apply and physical qualification remain open. Recheck code placement and
scheduler margin before extending the supported fields. No deployment.
Elder stays on M1.

## M1 • One switch on Elder

Build from feat/om a79acca2. Keep the forwarding configuration, management address, and local recovery path. Use a dedicated management LAN only. The M1 passkey travels in plaintext. Neither Ethernet addresses nor the token prevent observation, replay or impersonation by a LAN participant.

1. Build rtlpgd in C11 with libc on Linux and cross-compile for MIPS musl. Bind one named Ethernet interface and allow enrollment for an explicitly nominated switch. Store each device's independent credential in a private persistent directory and liveness data under /run.
2. Share a fixed byte-level protocol between SDCC and the daemon. Discovery carries no credential. A directed offer names its controller by Ethernet MAC for M1. Pin one offer until rejection or timeout. Exchange heartbeats with just the accepted peer, retry after loss and resume after reboot. No live config distribution.
3. Use a cooperative task for transmit and timers and a bounded receive callback. Expose state.controller and do controller.accept, reject and release via the existing CLI. Stage a binding in the OM candidate. Apply and save explicitly. Preserve ownership when offline.
4. Test malformed frames, duplicate and unsolicited offers, switch and daemon restart, credential handling, OM save and reload, and both toolchains. Exercise a simulated switch before installing on Elder's KeepLink. Use the normal compact application update with its existing loader. Verify the physical CLI, enrollment and liveness without changing VLANs or LACP.

## Subsequent milestones

- M2 adds static and DHCP option 43/60 discovery with a shared encoder, stable controller ID independent of NIC, UDP for routed deployments, and first-adoption import of existing settings. Move the ownership record out of ordinary config before allowing replacement.
- M3 generates C schema tables at build time. Test the native RC1 compiler against firmware and the Python codec. Fetch via TFTP into RAM, validate, retain a known-good fallback and bound retries before reboot. No blank-file resets. Test power loss in rtlsim before hardware.
- M4 adds authenticated transport and credential renewal before use on untrusted networks. Package for procd, optional ubus/LuCI and a standalone UI. Keep switching independent of controller availability.

## M1 acceptance • 2026-12-14 UTC

- Firmware cb5fda44 on the KeepLink KP-9000-9XHPML-X V1.2 (RTL8373). No loader change. The earlier test binding was retired after detecting an OM get -d disclosure on the initial build. The final build excludes the binding from export. A fresh credential was issued and checked for rotation.
- Elder compiled rtlpgd locally. The systemd service is enabled, with CAP_NET_RAW, a private state directory, and an allowlisted switch on enp3s0. Restoring physical network setup after an Elder reboot is still a bench provisioning concern.
- Serial accept, apply, online and save succeeded. After restarting the daemon and resetting the switch, the saved 112-byte config loaded without skips. The registration and next heartbeat were 30 seconds apart. Compared live and saved text against the pre-adoption snapshots. VLAN, LAG, SFP link and IGMP settings matched. Both LACP members were up.
- The ctrl step peaked at 276 microseconds during the check. One scheduler overrun was attributed to SFP_CONFIG. Investigate separately.
- Full host suite and isolated simulator passed. The OpenWrt MIPS 24Kc musl binary was 8.9 KiB stripped. Verified CLI start under QEMU, not network operations on physical MIPS.
- Local bench verification uses sh controller/verify-elder.sh and Elder's private ~/rtlpg-m1 snapshots, helper and serial port. The controller service does not depend on devel or on those testing tools.

## M2 acceptance • 2026-12-15 UTC

Routed discovery and configured endpoints passed isolated Ethernet, DHCP, static peer, native daemon and M1 upgrade tests. The integrated firmware at ffcc7a63 passed both board gates. Kernel delivery of DHCP DISCOVER and REQUEST with source 0.0.0.0 was checked on both boots. On prolonged server loss the preexisting client can continue using an expired lease. Treat this implementation as isolated-lab only.

The snapshot importer and enrolled defaults behavior are integrated. The test with KeepLink 044630af compared authenticated HTTP and serial exports, replayed settings through an intentionally cleared candidate, rechecked login after reboot and retained the operator's edited file. The local RC1 startup sector remains the ownership baseline. Import is an operator action and never deploys a configuration. No M2 flash or daemon change on Elder. Compact builds of the ownership change reached bank headroom warnings (minimum 1009 B KeepLink and 990 B SWGT024 in the clean gate run).

## M3D integration checkpoint • 2026-12-15 UTC

Integration af69ff0a combines the publisher at 38a90fc7 and delivery at
452b187a. The native and QEMU MIPS end-to-end tests each delivered the
expected 838 bytes to both simulated boards. They covered replacement
during transfer, a queued read at completion and registry revocation.
Publisher sanitizer tests, the recovery model and the KeepLink compact
M1, DHCP, static peer and routed static simulator checks passed. See
[routed-tests.md](routed-tests.md) for the repeatable commands.

No firmware receiver or hardware deployment is included. The isolated
transport provides no peer authentication. Keep Elder on M1. Before M3E,
reconcile these results with the workspace plan and review the separate
storage and rollback proposal in [recovery/README.md](recovery/README.md).
Measure compact board headroom before implementing a receiver.

## M3E • RAM-only hostname trial, 2026-12-16 UTC

Use the [explicit Apply contract](M3E-protocol.md). The earlier ledger
experiments are archived. Publication, boot and reconnect must never
initiate deployment. The controller keeps one outcome and requires a fresh
settlement check after expiry. A lost confirmation result is uncertain.

At d5b6f747 both compact application images passed the [serial bridge
checks](sim_apply.md) and [receiver timing checks](M3EF.md). On each
board the 52-byte factory-plus-hostname fixture settled 20 ms after trial
start with immediate confirmation and restored the original name in
60040 ms on timeout, wrong ID or wrong path. A mid-trial reset restored
the original name. The d0c4a49d harness added a valid response delivered
at the first expired tick. Both boards rolled back and the controller
remained uncertain. All 12 cases passed with no observed flash jobs.

| Compact board | Default free B1/B2/B3 | RX=sim free B1/B2/B3 | Dense bytes | Validation incl. staged receipt |
|---|---|---|---:|---:|
| KeepLink RTL8373 | 1020/987/1067 | 432/397/393 | 3783 | 7.501 s |
| SWGT024 RTL8372 | 981/1002/1041 | 408/390/374 | 3267 | 6.553 s |

Default builds exclude the simulated task, mailbox and RAM trial.
Simulations used help on and debug off. Dense jobs had 84 B minimum
observed unused stack and zero scheduler overruns. Ordinary unenrolled
ticks matched idle counts. Network latency, contention and real reconnect
remain unmeasured. Failed undo was exercised on host mocks only.
Native, sanitized and QEMU MIPS Apply tests passed. Host OM counts were
1329 with the trial, 1311 ordinary and 1282 without help.

Next test routed receipt using M3D, explicit simulator opt-in and fresh
isolated network namespaces. Budget separately from the serial mailbox.
Reuse that boundary for native Ethernet. Confirm through the actual selected
path before broadening RAM trials. Preserve the independent safe-save gate.
No production transport, persistent configuration deployment or hardware
acceptance yet. Elder stays on M1.

## M3E • Network receipt and explicit Ethernet RAM trial, 2026-12-16 UTC

The opt-in [routed](routed-tests.md) and [native Ethernet](l2_rx_test.md)
profiles received and strictly validated 52, 1038 and 1024 public bytes
over fresh virtual networks. They are separate firmware builds. Ethernet
worked through an addressless bridge with only RTLPG frames relayed.
The simulated switches retained their factory IP settings. Neither
receipt profile applies settings. The shared SHA implementation at
fa05d32b passed the unchanged internal RAM gate and both network suites.

Controller and firmware 07a220ed with harness 97e0d89f passed all eight
M3EX cases. Use the M3EX commands in l2_rx_test.md. The test daemon
requires one operator action and the test switch requires local simulator
opt-in. Only a hostname difference is accepted. The real Ethernet response
must match before the switch deadline. No confirmation via mailbox.
No live management traffic, hardware, flash jobs or persistent saves.

| Compact RX=l2ram | Confirm | Lost / wrong sequence | M1 expiry rollback | Free B1/B2/B3 |
|---|---:|---:|---:|---|
| KeepLink RTL8373 | 0.12 s | 60.12 s | 49.60 s | 186/206/192 B |
| SWGT024 RTL8372 | 0.12 s | 60.12 s | 49.70 s | 180/178/182 B |

Times are observed from the RAM trial in simulator time with polling.
The reconnect case starts 25 seconds into the liveness period. A held
confirmation released at 49.90 s after re-registration could not reverse
rollback. The original firmware accepted it. Expired final GET, failed
send and throttled registration have controller regressions. Sending a
confirmation still provides no durable settlement evidence.

Both builds disable help and debug, pass the unchanged 90/8/3 internal
RAM baseline at 89/8/3, and leave 77 B observed stack headroom. All banks
warn. This is one revision per fresh isolated fixture. No general managed
apply or production deployment. Next measure the equivalent routed RAM
trial before deciding on features. Keep shared safe save separate and
discuss storage before allocation. Elder remains on M1.

## M3EY • Routed hostname trial, 2026-12-16 UTC

Firmware 375ad800, controller 659cc3d8 and harness b9dd3bc5 passed ten
[routed simulator cases](routed-tests.md) in separate network namespaces.
The one-shot static UDP fixture used the actual TFTP transfer and the
selected control path for confirmation. Both compact boards confirmed
with immediate delivery and when the final ACK and APPLIED were queued.
Lost and wrong-sequence confirmations each restored the prior settings.
On reconnect the switch had already rolled back and consumed the new
REGISTER ACK before the relay delivered the held confirmation.

| Board | Dispatch to trial | Confirm | Lost or wrong sequence | Expiry rollback |
|---|---:|---:|---:|---:|
| KeepLink RTL8373 | 1.38 s | 0.10 s | 60.10 s | 48.80 s |
| SWGT024 RTL8372 | 1.36 s | 0.12 s | 60.12 s | 48.82 s |

Times after dispatch are relative to the observed trial start, in simulator
time. Each case required a fresh heartbeat sent and acknowledged after
settlement and the original trial window. Withholding subsequent heartbeats
failed the strengthened KeepLink loss test. Both boards showed 79 bytes
of unused stack, no observed flash jobs, timeouts or scheduler overruns.
Native, sanitizer and QEMU MIPS controller fixtures passed. A duplicate
ahead of the final ACK can still cause conservative rollback. The daemon
processes one ready transfer packet before deciding the one-shot response.

The separate Ethernet and routed simulator images each accept one
hostname change in RAM. The test controller cannot infer durable success.
There is no unified shipping profile or general configuration Apply.
See [M3E](M3E.md) for the 6-byte minimum bank margin. Discuss the code
budget and shared local save design before expanding. No persistence or
hardware authorization. Elder stays on M1.

## M3ED • Conditional safe-save study, 2026-12-16 UTC

Host study complete at 74734ccf. **Keep managed persistence disabled on
both targets.** No sector is allocated. The [admission model](recovery/replacement/admission.md)
requires independently established ownership before writing. With that
assumption, it recovered the complete old startup before commit and the
complete new startup after commit for 65,560 first-cut cases per board,
including local and managed edits, release and reset. Second cuts were
sampled. Clean startup required no journal writes. This is a byte-prefix
NOR model with stable reads. It does not qualify physical media.

The [writer tests](recovery/replacement/writers.md) demonstrate the limit.
A legacy reset or a restore from an old base can leave a valid recovery
copy containing the former owner's credentials. Replaying that copy could
undo the reset. Its digest cannot prove that the save is current.

| Compact target | Candidate only | Required before use |
|---|---|---|
| SWGT024 RTL8372 512 KiB | 0x7e000 | Prove completed conversion, retired progress use and bounded uploads. RTLB alone is insufficient. |
| KeepLink RTL8373 2 MiB | 0x100000 | Verify capacity without aliasing and reserve the sector across installers and previous uses. |

Both require recovery before startup consumption or reset and exclusive
coordination of all writers, including compatible serial rescue. Refuse
managed saves when that history cannot be established. Never discard
unexplained residue. Existing local management and recovery are unchanged.

The [compile-only probe](recovery/replacement/cost/README.md) uses 293
banked bytes before admission, recovery, I/O or callers. Its one-sector
format permits 4063 merged bytes, 182 above the current schema bound.
The sequencer alone exceeds routed headroom by 141 B on KeepLink and
185 B on SWGT024. Ethernet object placement leaves 436/392 B respectively,
without a firmware link. Lost completion after marker programming latches
a fault even though the Python recovery oracle selects the new startup.

Next decision with Mick is whether to require a controlled installation
and restore procedure for persistent management. Even with that policy,
prove the bootstrap and writer ordering in simulation and budget the
complete path before considering any allocation. Keep M3E open.
