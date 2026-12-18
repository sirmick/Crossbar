# M3T virtual qualification

These tests use the [combined SAVE=sim applications](M3E.md#combined-transport-simulation).
They run in two distinct modes. The controller tests run one switch
through the simulator control socket with a TAP relay and emulated NOR.
The fabric test runs two independent firmware instances over private
userspace Open vSwitch bridges. It exercises the local OM timer over
a real virtual forwarding path. The controller mailbox is unavailable
in this mode.

Use trusted local checkouts. Tested with ovs-rtlpg at d22ffce and
rtlpg-tests at 1372ebb. Use the [routed](routed-tests.md) and
[Ethernet](l2_rx_test.md) prerequisites plus curl, iputils-ping, ethtool
and Open vSwitch. All interfaces are virtual. Never pass a hardware
interface or persistent flash backing to these tests.

## Dense controller trials

Run from the repository root in Bash. The [fixture](apply_fixture.py)
uses all 64 VLAN slots with a static LAG and per-port settings.
Its 2,048 public bytes require four Ethernet blocks. TFTP adds a fifth,
empty DATA block and final ACK. The queued-ack case pauses the daemon
only for this last ACK. A local binding adds 46 bytes on Ethernet or
44 bytes on routed IP.

During routed strict validation, request the static login page over
the private TAP and read the hostname over the UART. Require HTTP 200
and a busy CLI reply. Check for zero hardware timeouts and scheduler
overruns and a peak pass below 50 ms. The test samples selected fields,
compares both full config copies to the merged stage and verifies the
rollback copy before settlement. Success requires one verified save and
offline reboot. Failure must restore the original copies without a save.

```bash
set -e
make -j4 -C controller all build/rtlpgd-ram build/rtlpgd-routed-ram
images=()
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=dualram SAVE=sim)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    images+=("$image")
    for scenario in confirm lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" --save --dense --ram-case "$scenario"
    done
    for scenario in confirm queued-ack lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/routed_ram_test.py "$image" --save --dense --ram-case "$scenario"
    done
done
```

## Controller restart

In the same Bash shell with both image paths, repeat the dense trials
with a new daemon process at each boundary. The harness stops only its
own disposable child, keeps the registry and publication, and starts the
replacement without an Apply command. It freezes simulator time while
the daemon is replaced.

```bash
set -e
for image in "${images[@]}"; do
    for harness in l2_rx_test routed_ram_test; do
        for scenario in restart-before restart-after restart-lost; do
            sudo -n unshare --net python3 -B "controller/$harness.py" "$image" --save --dense --ram-case "$scenario"
        done
    done
done
```

| Scenario | Daemon interruption | Expected firmware result |
|---|---|---|
| restart-before | Deliver APPLIED to the new process with no active attempt | No CONFIRM, rollback, no save |
| restart-after | Original daemon has emitted CONFIRM, deliver it after restart | One verified save, offline reboot retains settings |
| restart-lost | Same interruption, discard the in-flight CONFIRM | Rollback, no save |

Require fresh heartbeats and no automatic deployment. The last two
outcomes look identical to the replacement process. The harness can
read the switch mailbox and the daemon cannot. The daemon holds its
attempt in memory only. The host decision module tests interruption
of an in-memory checkpoint separately. A missing outcome remains unknown.
Durable attempt history is optional for recovery.

## Managed power cut

Run after building the combined images above. Each invocation creates
a private temporary NOR file. The test delivers CONFIRM, stops halfway
through programming the dense snapshot records and cuts simulator power
before the startup header is written. It checks for partial records and
compares every byte outside startup with the pre-save image.

```bash
for image in "${images[@]}"; do
    sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" --save --dense --ram-case powercut
done
```

With the daemon stopped, require factory management settings, no binding
and a working serial CLI. Set and apply a new hostname locally and check
that no implicit flash write occurred. This samples one interrupted write
on each emulated board. The [ordinary writer tests](save_boot_test.md)
also cover explicit recovery saves. This test does not cover power loss
during firmware installation or physical flash behavior.

## Mixed-board fabric

In the same shell, use the two images in KeepLink, SWGT024 order.
The outer namespaces keep the cable endpoints, mounts and process
cleanup private. Run the Python harness as the original user.

```bash
sudo -n unshare --net --mount --pid --fork --mount-proc sudo -n -u "$(id -un)" \
    python3 -B controller/fabric_trial_test.py "${images[@]}"
```

```text
admin (VLAN 1) ── 1 KeepLink 4 ─────── 4 SWGT024
                       2     VLAN 30      2
                       │      tagged      │
                 10.30.0.1            10.30.0.2
```

Both management endpoints initially answer ping and HTTP. The far
switch moves management to VLAN 40 on port 3 under a local 20-second
timed Apply. The trunk excludes that VLAN. Expect remote management
loss, 12 successful data probes across VLAN 30 during the window and
continued near-side web access. Withhold confirmation. Verify rollback
restores VLAN 1 in both running and candidate settings, remote ping and
HTTP, and data connectivity. There is no controller-issued VLAN move
in this test. Network Apply keeps its original management VLAN pinned.

The companion test below uses two SWGT024 instances and checks MAC
learning, tagged and untagged VLANs, and a virtual cable pull and replug.

```bash
sudo -n unshare --net --mount --pid --fork --mount-proc sudo -n -u "$(id -un)" \
    python3 -B ../rtlpg-tests/net/test_topo.py "${images[1]}"
```

These are functional simulation checks. They do not establish physical
flash timing, PHY behavior, throughput or uninterrupted forwarding at
line rate. No changes on the bench.
