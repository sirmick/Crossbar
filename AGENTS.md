# RTLPG switch firmware and controller

RTLPlayground is open-source replacement firmware for Realtek RTL8372 and
RTL8373 2.5 Gbit Ethernet switches. This branch adds a small Linux controller
for a switch the operator owns and explicitly enrolls. The switch must keep
forwarding traffic and support local management and recovery when the
controller is down.

## Where to start

- Read `controller/PLAN.md`, the relevant milestone document and the current
  `.wash/plan.toml` when present. Wash writes that plan while the workspace runs.
  Check the branch and working tree before editing. Workers may be on separate
  branches with different build targets. Include the component, expected result,
  simulation scope and test command in each handoff.
- `controller/` contains the Linux daemon, import tool, compiler and host tests.
  Keep router binaries C11 and libc-only for OpenWrt MIPS musl. Python is for
  build generators, simulations and tests. `shared/` defines wire formats.
- Switch firmware uses SDCC and tight bank, RAM and cooperative scheduling
  budgets. Check both compact targets when changing firmware. The object model
  and schema define configuration semantics. Check RC1 output against
  `tools/rtlpg_client.py` and preserve local ownership across upgrades.
- M1 covers Ethernet enrollment and liveness. M2 adds routed adoption and
  redacted import. For M3 publication and delivery read `controller/M3.md`
  and `controller/M3D.md`. The operator publishes a validated snapshot for one
  enrolled switch. Keep delivery opt-in, preserve the last good revision on
  failure and stop serving stale data. A digest detects corruption. The plaintext
  transport still requires an isolated lab network.

## Development and verification

Use project fixtures, synthetic credentials and isolated local simulations.
Keep secrets out of commits, logs, arguments and reports. Run network tests
only inside fresh network namespaces with the test's virtual peers. M3D
ends at simulated delivery. Leave physical switch settings, flash and the
live management network unchanged. Elder stays on M1 pending separate
hardware acceptance.

From the repository root, start with `make -C controller all test-import test-compile`.
On the integrated M3D branch also run the following checks.

```sh
make -C controller test-publish test-publish-sanitize test-tftp
make -C controller test-publish-delivery test-delivery
```

Set `STAGING_DIR` to the OpenWrt staging directory for cross-checks. Run
`make -C controller test-publish-delivery-mips test-tftp-mips` under QEMU.
See `controller/routed-tests.md` for network prerequisites.
Report the branch, board, test scope and any skipped gates. Distinguish
simulator results from hardware observations.
