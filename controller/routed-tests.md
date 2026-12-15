# Routed controller tests

Run from the firmware repository root on Linux with Python 3, iproute2,
util-linux, sudo and /dev/net/tun. Use a native daemon and the compact
KeepLink **boot** image with the repository's default management subnet.
Build rtlsim separately. The simulator cases accept `--ovs /home/mick/src/ovs-rtlpg`
and `--tests /home/mick/src/rtlpg-tests` (the defaults). The latter supplies
the console wrapper and TAP bridge. Use trusted local checkouts since these
tests run as root.

```sh
make -B -C controller
make -j8 MACHINE=KEEPLINK_KP_9000_9XHPML_V1_2 LAYOUT=compact
# Select the newly built image if the output directory has older builds.
set -- output/KEEPLINK_KP_9000_9XHPML_V1_2-compact/rtlplayground-boot-*.bin
image="$1"
sudo unshare --net python3 -B controller/daemon_test.py
sudo unshare --net python3 -B controller/routed_test.py m1 "$image"
sudo unshare --net python3 -B controller/routed_test.py daemon
sudo unshare --net python3 -B controller/routed_test.py dhcp "$image"
sudo unshare --net python3 -B controller/routed_test.py static "$image"
```

Give each command a fresh namespace. The runner checks for only loopback and
a network namespace distinct from PID 1. It enables IPv4 forwarding there
and creates a second unnamed namespace via unshare and nsenter. No physical
link, host route, or external DHCP service participates. Temporary flash and
registry files use a private directory. The runner sends static credentials
over the simulator UART pipe and suppresses console transcripts. Treat the
test network and flash as sensitive even with disposable tokens.

| Case | What it exercises |
| --- | --- |
| m1 | TAP-local rtlpgd and rtlsim. Accept, apply, save, masking and online status before and after restarting both. |
| daemon | A Python UDP client on 192.0.2.1 talks directly across veth to rtlpgd on 192.0.2.2. Checks listener selection against a second address, client port, malformed requests, allowlisted MAC, key, ID, sequence echo, duplicate discovery and registration, pending restart, ownership, heartbeat and static registration with zero ID. |
| dhcp | Real rtlsim with a Python DHCP server and independent UDP peer. Checks option 60 and request for 43 in DISCOVER and REQUEST. The hint includes padding, an unknown TLV, address, nondefault port, version and end. Tests invalid replies, competing offers, local acceptance, lost ACK, retry, save, changed hint on reboot, heartbeat loss, offline and recovery. Allow several minutes for boot and firmware timers. |
| static | Real rtlsim on 192.168.10.247/24 via tap0 and 192.168.10.1 to rtlpgd across veth at 192.0.2.2. Preload registry/&lt;mac without separators&gt;/passkey, set address and passkey via CLI, apply and save, then restart both. Ethernet frames cannot cross the router. |

The DHCP peer uses 198.51.100.2 on the router's loopback so the switch must
resolve its gateway. A new hint points at 198.51.100.3 after reboot. The
test requires continued use of the original endpoint. The static case
independently checks actual forwarding through the router to a second stack.

## Baseline and limits

At 89354674 the native build, compact KeepLink build, existing Ethernet
daemon test and m1 case passed. A separate UDP echo smoke check passed across
the veth. Both daemon and static stop at daemon startup on M1 because the
extra IPv4 listener argument is unsupported. The dhcp case completed a lease
and failed the vendor class / option request check on M1. Run all cases on
the merged M2 build before claiming UDP coverage.

These are functional checks. They do not measure exact scheduler timing,
prove interface binding against a second ingress link, exhaust malformed
DHCP encodings, or cover configuration import, cross-builds or hardware.
