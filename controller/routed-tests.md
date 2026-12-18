# Routed controller tests

Run from the firmware repository root on Linux with Python 3, iproute2,
util-linux, sudo and /dev/net/tun. Use a native daemon and the compact
KeepLink **boot** image with the repository's default management subnet.
Build rtlsim separately. The simulator cases accept `--ovs /home/mick/src/ovs-rtlpg`
and `--tests /home/mick/src/rtlpg-tests` (the defaults). The latter supplies
the console wrapper and TAP bridge. Use trusted local checkouts since these
tests run as root.

```sh
set -e
make -B -C controller
machine=KEEPLINK_KP_9000_9XHPML_V1_2
make -j8 MACHINE="$machine" LAYOUT=compact
# Ask GNU Make for this build's filename, including any dirty suffix.
image=$(make -s MACHINE="$machine" LAYOUT=compact \
    --eval='print-boot: ; @echo $(BUILDDIR)/rtlplayground-boot-$(FILENAME_EXTENSION).bin' print-boot)
test -f "$image" || exit 1
sudo unshare --net python3 -B controller/daemon_test.py
sudo unshare --net python3 -B controller/routed_test.py m1 "$image"
sudo unshare --net python3 -B controller/routed_test.py daemon
sudo unshare --net python3 -B controller/routed_test.py dhcp "$image"
sudo unshare --net python3 -B controller/routed_test.py static-peer "$image"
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
| static-peer | Real rtlsim with a Python UDP controller on an explicit nondefault port. Require zero-ID registration, rejection of invalid ACKs, saved endpoint and zero-ID registration and heartbeat after reboot. |
| static | Real rtlsim on 192.168.10.247/24 via tap0 and 192.168.10.1 to rtlpgd across veth at 192.0.2.2. Preload the static registry, set address and passkey via CLI, apply and save, then restart both. Ethernet frames cannot cross the router. |

The daemon fixture waits at least 1.05 seconds after receiving a reply
before sending another probe, including probes that should go unanswered.
This keeps the one-reply-per-monotonic-second limit from masking a failure.

For static tests, create two private files in `registry/<12 lowercase MAC hex digits>/`.
The fixture writes a 32-byte lowercase hex token to `passkey` and exactly
`static` (six bytes) to `mode`, both 0600 with no newline. Static REGISTER
and HEARTBEAT use a zero ID, echoed by ACK, even after daemon restart.
The daemon case also tries the daemon's actual nonzero ID against this static
record and expects silence. Discovered UDP registrations require the offered
ID. The test rejects zero during pending registration and after restart,
tries the same secret over Ethernet, then confirms the original UDP pin.

Both independent simulator cases send one invalid ACK per registration
and require another REGISTER with a fresh sequence at the original endpoint.
They vary source address, port, ID, sequence, key and switch MAC. Static
rejects nonzero IDs. DHCP rejects zero and mismatched nonzero IDs.

On both boots a TAP packet socket checks the IPv4 source of DHCP DISCOVER
and REQUEST before Linux input routing can discard an off-subnet packet.
Both must originate at `0.0.0.0:68`. Before sending either OFFER or ACK,
the DHCP server must receive the same payload from that endpoint on its UDP
socket within three seconds of observing the packet on TAP. A raw capture
alone cannot prove kernel delivery. The fixture adds no fallback route
for a stale address. On boot 2 it delays OFFER by six seconds, spanning
the initial registration timer. It rejects switch UDP traffic from port
49269 during acquisition through receipt of REQUEST. Allow up to 90 seconds
per DHCP message or controller packet (including gateway ARP) and 30 seconds
for the CLI to report the lease after ACK. Failures identify the boot and
packet phase without dumping packet contents.

The DHCP peer uses 198.51.100.2 on the router's loopback so the switch must
resolve its gateway. A new hint points at 198.51.100.3 after reboot. The
test requires continued use of the original endpoint. The static case
independently checks actual forwarding through the router to a second stack.

## Baseline and limits

At 89354674 the native build, compact KeepLink build, existing Ethernet
daemon test and m1 case passed. A separate UDP echo smoke check passed across
the veth. Both daemon and static stop at daemon startup on M1 because the
extra IPv4 listener argument is unsupported. Before the source check, the dhcp case completed a lease
and failed the vendor class / option request check on M1. The stricter
fixture catches M1's boot 1 DISCOVER from 192.168.10.247 immediately. Run all cases on
the merged M2 build before claiming UDP coverage.

In an isolated daemon-only rerun, a2fd0258 passed paced discovery and
static restart but accepted a UDP owner's credential on Ethernet. That
revision predates the mode file. Revision 08a861c0 passed the full daemon
case and the existing Ethernet daemon test. The static-peer harness passed with a synthetic UDP switch. M1 rtlsim stopped
at the unsupported `set controller.address`. These runs did not use M2 firmware.

The supplied KeepLink 3d9fe6a4-dirty boot image passed the dhcp case with
matching TAP and UDP observations on both boots, delayed OFFER, pinned
registration, heartbeat loss and recovery. An isolated veth check with a
bad IPv4 checksum failed at the UDP delivery assertion as expected.

These are functional checks. They do not measure exact scheduler timing,
prove interface binding against a second ingress link, exhaust malformed
DHCP encodings, or cover configuration import, cross-builds or hardware.

## Upgrade an M1 binding

To exercise an existing installation, supply the M1 compact **boot** image
(cb5fda44) as the first argument and a plain M2 **application** image from
the same KeepLink board as the second. Start with an empty namespace.

```sh
sudo unshare --net python3 -B controller/upgrade_test.py "$m1_boot" "$m2_application"
```

The test enrolls M1, saves, removes the temporary registry mode marker to
reproduce a legacy daemon directory, and stages the new application at
0x40000 in simulated flash. It checks the installed home bank, banked code,
unchanged startup sector, original credential, zero skipped config records,
export redaction and reconnection without another acceptance. This is a
loader test starting from a completed upload. It never contacts Elder.

## M3D publication and delivery

Run from the repository root with the network prerequisites above. For
MIPS, export `STAGING_DIR` pointing to the OpenWrt staging directory and
install QEMU user-mode support on the build host.

```sh
make -C controller test-publish-delivery
make -C controller test-publish-delivery-mips
```

Both targets run the importer, compiler, publisher and daemon with synthetic
discovered and static peers. The MIPS target runs all four binaries under
QEMU. The test compares the complete transfer with the compiler output,
replaces a publication mid-transfer, queues another read at completion and
revokes the registry entry. No physical switch or flash image is involved.
The separate `test-delivery` target uses a stub reader and checks expiry
against real timers.

## M3EN routed RAM receipt

Use the native M3D tools and a trusted local rtlsim checkout with control
socket support. Run in Bash from the repository root after integrating
the routed firmware. Each invocation requires a fresh network namespace.

```bash
set -e
OVS=/home/mick/src/ovs-rtlpg
make -j4 -C controller all
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=1 DIGEST=1 OM_STRICT=1 RX=routed)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    sudo -n unshare --net python3 -B controller/routed_rx_test.py "$image" --ovs "$OVS"
done
```

Keep the application, rtlplayground.map and sched/sched_gen.h together.
The harness checks for loopback alone and a different namespace from PID 1
before setting up the router. Control mode excludes `--nic`, so Python
relays physical port 4 on either simulated board to tap0. The real daemon runs beyond the veth
in the second namespace. The simulator has no flash backing file.

The private static registry uses the simulated board MAC and a disposable
key. The only local CLI apply establishes the M2 endpoint in RAM. No save.
The fixture checks the three config.txt management settings against the
application's compact factory RC1 and publishes them plus a hostname.
Boot, registration and an idle heartbeat must leave receipt idle. Only
a local write of 1 to sim_job requests the revision. Expect busy (2),
then validated (4), a TFTP ACK and public om_input bytes identical to
rtlpg-compile output. The merged size must include local state and fit
4096 bytes. A second explicit request against a mismatched build must
fail (5) without a TFTP read. Republish a matching target and withhold
control traffic for 80 simulated seconds. Require offline status followed
by reconnection without another query. Check subsequent heartbeats, sampled live
and CLI hostnames, flash task counters, hardware timeouts and overruns.

Elapsed times use the simulator clock and include polling granularity.
The daemon uses host monotonic time. These static tests do not qualify
real-time deadlines, general packet loss, activation, persistence or hardware.

### First routed run

Harness 279b33da with application build `v0.1.0-d2ba5a9b-routed` passed
on both boards. Each observed one query, one RRQ and one block ACK for
the 52-byte public RC1, then job 4 with a 96-byte merged size. The
wrong-build request sent one more query and reached job 5 with zero
result after 15.02 simulated seconds. Neither reconnect nor intervening
heartbeats triggered a query. No hostname change, flash job, scheduler
overrun or hardware timeout was observed.

| Compact board | Request to job 4 | Stack left | Peak pass | Peak ctrl |
| --- | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 1.30 s | 79 B | 3760 µs | 104 µs |
| SWGT024 RTL8372 | 1.28 s | 79 B | 3760 µs | 110 µs |

Polling was every 20 simulated ms during receipt. Stack and peaks cover
the whole boot through reconnect, including UART inspection.

### Multi-block receipt and lost final ACK

The same command now publishes two more revisions after reconnect.
Synthetic VLANs 2 through 35 bring the public RC1 to 1038 bytes. Shortening
the last VLAN name by 14 bytes produces exactly 1024 bytes without padding.
For each revision the relay requires one query and one RRQ, then alternating
DATA and ACK on the same pair of UDP ports. It compares every DATA block
with the compiler output and checks the complete public buffer at job 4.

The 1038-byte case ends with 14 bytes in DATA 3. The 1024-byte case
requires an empty DATA 3. The relay discards its first ACK 3 and pauses
rtlsim while waiting up to three host seconds for the daemon's one-second
retry. It requires the same empty DATA 3 and another ACK 3. This exercises
duplicate handling during validation without measuring firmware timeout
or real-time final ACK retention. Each transfer must leave the running
hostname unchanged, with no flash jobs and another successful heartbeat.

Both boards passed with the first routed build above. Merged lengths were
1082 and 1068 bytes respectively. ACK sequences were 1/2/3 and 1/2/3/3.
Simulated times exclude the pause for retransmission.

| Compact board | 1038 B | 1024 B with loss | Stack left | Peak pass | Peak ctrl |
| --- | ---: | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 2.64 s | 2.62 s | 79 B | 3938 µs | 104 µs |
| SWGT024 RTL8372 | 2.58 s | 2.58 s | 79 B | 3962 µs | 110 µs |

Rechecked both boards at firmware 43aaa775. The harness also verifies
the IPv4 endpoints, the RRQ source port through DATA and ACK, and the
exact merged length for this static fixture (public length plus 44 bytes).
An observed ACK
establishes what the switch sent. The harness does not inspect the
daemon's internal completion state. The length check does not read
or emit private binding bytes.

## M3EY static UDP snapshot trial

For both transports in one switch image, use the
[combined simulation commands](M3E.md#combined-transport-simulation).

Run one case per fresh namespace. Use a trusted native build and the
compact **application** with its adjacent rtlplayground.map and
sched/sched_gen.h. For split builds set BIN to the host build directory
and image to the firmware builder's absolute application path. For an
integrated checkout use Bash from the repository root.

```bash
set -e
make -j4 -C controller all build/rtlpgd-routed-ram
BIN=$PWD/controller/build
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=routedram)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    for scenario in confirm queued-ack lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/routed_ram_test.py "$image" \
            --bin-dir "$BIN" --ram-case "$scenario"
    done
done
```

After static registration the harness publishes revision 1, waits for
an acknowledged heartbeat, sends `apply 1` to the test daemon on stdin
and waits for `armed 1`. Only then does it write job 6 once. The TAP
relay verifies one query, offer, TFTP read of 99 public bytes and ACK.
The 143-byte merge includes the local static binding. Both running and
candidate must match the [validated snapshot](sim_apply.md) and rollback
must match the original enrolled settings.
The relay checks the exact 61-byte APPLIED and CONFIRM bodies on the M2
UDP endpoints, including sequence 1, revision 1, block 0 and zero key
and reserved fields.

- **confirm** forwards the response and requires job 9 and the new name
  through 61 simulated seconds from observed job 7.
- **queued-ack** stops only the test daemon with SIGSTOP after DATA.
  The relay waits for the stop before forwarding the verified final ACK,
  forwards the switch's APPLIED on the control socket, then waits 50 host
  milliseconds before SIGCONT so both datagrams can queue. Cleanup also
  resumes the daemon on failure. Require the same result as **confirm**
  without retransmitting either message.
- **lost** drops CONFIRM. **wrong-seq** changes its sequence to 2 and
  recomputes the UDP checksum. Both require job 10 near 60 seconds.
- **reconnect** dispatches about 25 seconds after a heartbeat ACK.
  Hold CONFIRM and drop heartbeat ACKs until liveness expires. Pause
  rtlsim for 1.05 host seconds before forwarding REGISTER to clear the
  daemon throttle. After at least 200 simulated milliseconds, require
  rollback and check the switch is online with the REGISTER ACK consumed
  before delivering the held response inside the original trial window.
  This checks that stale delivery cannot reverse an already settled undo.
  Require rollback at expiry and reject any return to job 9.

After settlement and the 61-second trial observation, each case allows
45 simulated seconds for a new outbound heartbeat, its sequence-matched
ACK and an advance in the firmware ACK counter. Reconnect resumes normal
ACK forwarding after re-registration. Dropping subsequent heartbeats
after the first mid-trial ACK on KeepLink reproduced a false pass in
9dfd656d. The strengthened check rejected that run.

All cases check online status, ACK progress, UART and live hostname,
both OM copies, no further query or read, scheduler flash counters,
overruns and hardware timeouts. The relay samples every 20 ms until it
sees CONFIRM and every 100 ms thereafter. These observations establish
simulated RAM state only. The daemon has no settlement proof. No save,
physical link, production activation or authenticated transport.

The original four cases per board passed with firmware 8526b5a0 and
native controller f68cee67. Times below are simulated seconds. Dispatch ends
at observed job 7, which starts the other four intervals.

| Compact board | Dispatch | Confirm | Lost / wrong sequence | Expiry rollback | Held CONFIRM release |
| --- | ---: | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 1.38 | 0.10 | 60.10 | 48.80 | 49.10 |
| SWGT024 RTL8372 | 1.36 | 0.12 | 60.12 | 48.82 | 49.12 |

The reconnect ACK gap was about 75.465 s on each board. Both reported
79 B stack headroom and a 110 µs peak controller task. Peak pass times
were 3809 µs and 3815 µs respectively. No flash jobs, hardware timeouts,
scheduler overruns or automatic retries were observed.

### Queued final ACK regression

With firmware 8526b5a0 and daemon f68cee67, both boards sent the final
ACK and APPLIED in order but saw no CONFIRM and reached job 10. The
two UDP sockets can be readable in the same poll. Daemon a04f7401
checks the ready transfer socket before deciding APPLIED. All ten
cases passed with that native build. Queued confirmation reached job 9
at 100 ms on KeepLink and 120 ms on SWGT024, measured from job 7.
The four original cases per board retained the timings above.

## M3EU routed save and offline reboot

Simulation only. Use the M3EY prerequisites and the same daemon. The
`--save` flag requires the `-rx-routedram-save.bin` application and
`-rtsave` firmware version. Omit it for the volatile profile above.

```bash
set -e
make -j4 -C controller all build/rtlpgd-routed-ram
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=routedram SAVE=sim)
    make -j4 "${flags[@]}"
    image=$(make -j4 -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    for scenario in confirm queued-ack lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/routed_ram_test.py "$image" \
            --save --ram-case "$scenario"
    done
done
```

The harness enrolls the static binding in RAM and requests one snapshot
change. It checks for zero flash steps before delivering CONFIRM. For
**confirm** and **queued-ack**, it samples job 7 every simulated millisecond
after delivery until job 12. At that point exactly one erase and one
completion must have run, with programming and verification steps and no
active flash job. After a fresh heartbeat beyond the rollback window,
require exactly one erase and completion, a verified 143-byte save and clean OM state.
Job 9 cannot satisfy this check. **Lost**, **wrong-seq** and **reconnect**
must restore both enrolled OM copies with job 10 and zero flash steps.

After successful verification the harness stops the daemon and calls
`sim.reset()` on the same instance, retaining only the simulator's
in-memory NOR for storage. Check the saved sector loaded without skips,
the live and UART hostnames, and byte equality of running and candidate
against their respective trial copies, including the private binding.
Keep the router available for ARP. Over 61 simulated seconds require an
unanswered REGISTER with the original static binding, no new trial or
transfer, and no flash job. The switch reports connecting while the daemon
is offline. No CLI apply or save is issued after reset.

This exercises a completed ordinary single-sector save. Blank or corrupt
startup can still fall back to factory defaults. The test provides no
power-loss, hardware or authenticated delivery evidence.

### Routed simulation results

Harness 5360aee9 with native tools from 5762dbb3 passed all ten cases
on save firmware 12540205 and all ten volatile cases on 5762dbb3.
Times below are relative to observed job 7 in the save profile.

| Board | Confirm / queued ACK to job 12 | Lost / wrong sequence to job 10 | Reconnect to job 10 | Peak pass during successful case |
| --- | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 78 ms | 60.10 s | 48.80 s | 46,043 µs |
| SWGT024 RTL8372 | 88 ms | 60.12 s | 48.82 s | 31,064 µs |

All four successful cases preserved both OM copies and the static binding
after offline reset. Each recorded one save before reset and no flash
steps on reboot. All six rollback cases recorded zero flash steps. Both
boards reported 79 bytes of stack headroom before reset. The KeepLink
peak leaves under 4 ms to the 50 ms scheduler threshold in this fixture.
No concurrent HTTP load or injected save error was tested here.
