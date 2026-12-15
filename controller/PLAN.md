# RTLPG controller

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
