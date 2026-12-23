# RTLPlayground firmware and controller

RTLPlayground runs on RTL8372 and RTL8373 switches. The Linux controller
manages switches the operator owns and explicitly enrolls. Forwarding,
local management and recovery must work with the controller offline.

## One project, three repositories

`RTLPlayground`, `rtlpg-tests` and `ovs-rtlpg` are one development system with
separate Git histories. Prefer sibling checkouts with those names. Firmware,
controller and their unit tests live here; observable firmware and topology
regressions live in `rtlpg-tests`; chip/CPU models and model tests live in
`ovs-rtlpg`. Read each affected repository's `AGENTS.md` before changing its
contract. A change is not complete merely because this repository passes.

Develop against simulation first:

1. State the observable result and reproduce the problem at the smallest useful
   layer. Add or adapt the regression before the fix where possible; show it
   fails on the baseline and passes on the candidate, or explain the limitation.
2. Record all three revisions and local diffs, the patched toolchain, board JSON,
   build profile/flags and exact image/map paths. Keep application, boot image
   and map from the same build. Automatic newest-file selection and moving
   companion branches are conveniences, not a reproducible test result.
3. Fix the responsible layer. A simulator change needs independent evidence of
   chip behaviour and its own regression; do not change model and expectations
   together just to make new firmware pass. When both change, distinguish the
   combinations actually tested and recheck supported older firmware.
4. Run the affected simulator and firmware tiers, then the relevant integration
   gates below. Exercise allowed and blocked forwarding paths through OVS.
   For loader/layout changes include actual supported flash geometries and old
   configurations, not just the default board; the missed 4 MiB variant once
   passed the old matrix and failed in the field. Check identity/configuration
   preservation and the next boot, not only acceptance of an upload.
5. Report passes, failures, skips and untested cases for the three-repo revision
   set. Keep a cross-repo fix linked in its commits/handoff. Simulation earns a
   hardware acceptance candidate, not permission to flash it.

## Working here

- Check the branch, worktree and diff before editing. Preserve unrelated work.
  Read [the current checkpoint](controller/PLAN.md), the relevant milestone
  and `.wash/plan.toml` when present. Wash owns that file while running.
- Treat design questions as discussion. Once implementation is requested,
  proceed within scope. Flag scope growth early, especially a new dependency,
  persistent format, extra firmware profile or shrinking resource margin.
  Give the measured cost, failure modes and smallest viable alternative.
- Keep changes focused. For upstream fixes, check the maintained source,
  cite the relevant commit when applicable and provide a reproducible test.
  Keep unrelated changes in separate commits. Check the fork and target
  branch before publishing. Never force-push or publish private history.
- Keep secrets out of arguments, logs, commits and reports. Use synthetic
  credentials. Review outgoing diffs and commit messages for private paths,
  bench identifiers, dumps and Wash artifacts.
  Vendor PoE images and unit-specific flash dumps belong in private storage,
  never the public fork or the public simulator/test histories.

## Deployment and recovery

**An interrupted configuration deployment must leave the switch recoverable.**
It must boot without the controller and permit local management or a factory
reset. Partial application, lost settings, lost enrollment and manual
reconfiguration are acceptable. Do not require atomic rollback, a second
startup sector, a journal or durable controller history to pass this gate.
This assumes intact firmware, loader and factory data. Firmware installation
has separate recovery requirements.

- Publication, boot, reconnect and heartbeat never trigger Apply. Require
  explicit operator action on one enrolled, opted-in switch. Preserve the
  last good publication on failure and stop serving stale snapshots.
- Apply a complete validated RC1 snapshot through the existing object model
  (OM). Omitted public fields revert to defaults. Preserve local credentials
  and enrollment during normal operation. Never overwrite pending local edits.
- Keep timed rollback and fresh confirmation on the selected path. Save once
  after confirmation and verify readback. An ambiguous result is unknown.
  Inspect actual state before an explicit retry. Never retry automatically.
- Prove recovery by cutting simulated power during a managed save, booting
  offline and applying a local change. Verify flash outside startup is intact.
  Factory fallback is acceptable even when forwarding changes.

See [publication](controller/M3.md), [delivery](controller/M3D.md),
[Apply](controller/M3E-protocol.md) and [qualification](controller/M3T.md).
The current single-sector decision supersedes historical journal studies.

## Implementation

- Keep router binaries in `controller/` C11 and libc-only for OpenWrt MIPS
  musl. Use Python for generators, simulations and tests. Wire formats live
  in `shared/`. A digest detects corruption. Plaintext requires an isolated lab.
- Change configuration semantics in `schema/` and [OM](om/README.md).
  Preserve stable IDs in `schema/registry.txt`. Regenerate tables and browser
  schema from source. Compare the native RC1 compiler with
  `tools/rtlpg_client.py`. Preserve ownership across upgrades.
- Use the project's patched SDCC. Keep cooperative steps bounded and yield
  between chunks. Use static `__xdata` scratch for non-leaf steps and avoid
  extra parameters that consume internal RAM. Inspect generated assembly and
  maps when a small change increases bit storage or behaves differently from
  host C. See [scheduler tasks](doc/sched/howto.md) and [memory](doc/sched/memory.md).
- Build both compact boards sequentially because generated files are shared.
  Run `gate` and `check-banks` with matching build flags. Report free bytes
  per bank, stack headroom, overruns and peak scheduler pass. Keep the
  50 ms pass limit and existing RAM gates. Investigate regressions before
  considering any baseline change.

## Verification

From the repository root, choose checks for the components changed.

```sh
make -C controller all test-import test-compile
make -C test
make -C test test-ram-apply
make -C controller test-apply test-apply-sanitize test-apply-bridge
make -C controller test-l2-ram test-routed-ram test-routed-ram-sanitize
make -C controller test-publish test-publish-sanitize
make -C controller test-publish-delivery test-delivery
```

Run network tests only with virtual peers in fresh network namespaces.
The delivery targets above create their own. Isolate even the TFTP loopback
tests. For MIPS set `STAGING_DIR` to the absolute OpenWrt staging directory
and use QEMU. See [network prerequisites](controller/routed-tests.md).

```sh
make -C controller test-publish-delivery-mips test-apply-mips test-routed-ram-mips
for target in test-tftp test-tftp-mips; do
    sudo -n unshare --net sh -ec '
        ip link set lo up
        exec sudo -n -u "$1" env STAGING_DIR="$2" make -C controller "$3"
    ' sh "$(id -un)" "$STAGING_DIR" "$target" || exit 1
done
```

- Managed builds use [OMS1](om/resource.md). Run its browser, Tab,
  factory-copy and recovery checks. Keep extended help on the controller.
- For the [managed bench profile](controller/managed.md), use its serial
  deployment tests and the managed daemon. Verify existing enrollment,
  ordinary save and offline recovery before hardware acceptance.
- Use [combined builds](controller/M3E.md#combined-transport-simulation)
  for KeepLink RTL8373 (8x) and SWGT024 RTL8372 (4+2). Exercise Ethernet
  and routed paths, [dense and interrupted trials](controller/M3T.md) and
  [offline startup](controller/save_boot_test.md). Check for skipped tests.
- The sibling `ovs-rtlpg` checkout supplies rtlsim. `rtlpg-tests` supplies
  firmware and topology tests. Direct NIC injection bypasses the forwarding
  fabric. Use private Open vSwitch bridges for VLAN, isolation and cable
  tests. Verify front-panel to PHY mapping per board. Simulation cannot
  qualify analog PHY behavior, physical flash timing or line rate.
- Default to simulation. Leave physical settings, flash and the live
  management network unchanged pending separate hardware acceptance.
  The current `RX=dualram` and `SAVE=sim` profiles are simulator-only.
  Never flash them. For an authorized compact update verify board, layout,
  loader and recovery image first. Use the matching install image for a
  supported web update. The boot image is for a programmer.
- In handoffs state the branch, component, board, expected outcome, commands,
  results, skipped gates and next action. Separate simulator evidence from
  hardware observations. Keep changing measurements in `controller/PLAN.md`.
