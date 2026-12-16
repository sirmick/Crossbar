# RTLPG controller

## Current checkpoint • M3EU, 2026-12-16 UTC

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
