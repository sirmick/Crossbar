# M3EL Ethernet receipt simulation

Use a trusted local rtlsim checkout with control socket support. Run from
the integrated repository root in Bash. For split worktrees, pass the
absolute application path from the firmware build and set BIN to the
host build directory containing rtlpgd, rtlpg-compile and rtlpg-publish.
Keep rtlplayground.map and sched/sched_gen.h with each application.

```bash
set -e
make -j4 -C controller all
BIN=$PWD/controller/build
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=1 DIGEST=1 OM_STRICT=1 RX=l2)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" \
        --bin-dir "$BIN" --ovs /home/mick/src/ovs-rtlpg
done
```

Each run requires a fresh Linux network namespace with only loopback,
distinct from PID 1. The test disables IP forwarding and IPv6 address
assignment, then checks for zero host addresses before and after the run.
Only EtherType 0x88b5 crosses the Python relay between simulated copper
port 4 and tap0. A Linux bridge connects tap0 to one end of a veth pair.
The native daemon listens on the other end with explicit L2 opt-in.
The simulator retains factory management settings and has no backing
flash file. Plaintext M1 enrollment uses a disposable private registry.

The sole CLI apply accepts the M1 binding in RAM. A heartbeat after each
publication must leave receipt idle. Only the simulator writes 1 to
sim_job. The relay compares query, revision, GET and DATA with the
expected wire encoding and native compiler output. It checks the public
buffer and merged length at validation, plus running and candidate bytes
and flash job counters at checkpoints. No save or managed activation.

| Case | Expected outcome |
| --- | --- |
| 52 bytes | Block 0, job 4 |
| Different published build | No revision, job 5 |
| Wrong Ethernet source on every DATA | Bounded GET 0 repeats, job 5 |
| 1038 bytes | Blocks 0, 1 and 2 with 14 bytes in the last, job 4 |
| 1024 bytes, first DATA lost | GET 0, 0, 1 with no empty terminator, job 4 |

The 15-second attempt bound is observed in simulator time with 20 ms
polling and 100 ms scheduling tolerance. The native daemon uses host
time. This test provides no hardware timing, persistence or authentication
evidence.

## Split-build results

Both compact applications reporting v0.1.0-c321c92e-l2 passed against
the native l2host build. Times below are simulated seconds from the
request to the observed terminal job, rounded to 10 ms.

| Board | Single | Wrong build | Wrong peer | Multi | Exact with loss | Peak pass / ctrl (µs) |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 0.56 | 15.02 | 3.06 | 2.62 | 3.58 | 3944 / 221 |
| SWGT024 RTL8372 | 0.50 | 15.02 | 3.06 | 2.58 | 3.54 | 3987 / 221 |

Each success included 46 extra bytes for the local M1 binding, giving
98, 1084 and 1070 merged bytes respectively. Both failures returned zero.
The wrong-peer case saw three GETs for block zero including two retries.
Both boards reported 79 bytes of remaining stack, zero scheduler overruns
and zero hardware timeouts. No unsolicited transfer, changed settings
after enrollment or flash job was observed.

## Integrated checks

Both profiles passed the same five cases using firmware and controller
f9800e64 on an addressless bridge. The additional check at integration
pairs each M1 ACK with the request sequence, requires REGISTER on adoption
and HEARTBEAT thereafter. Both c321c92e images passed the stronger check
against the integrated controller. Wrong-build silence is consistent with
rejection. The offline controller tests separately check target comparison.

These are receipt-only passes. The simulated switch retains its factory
IP configuration. The bridge and relay provide no IP connectivity.
Both opt-in KeepLink transport profiles passed absolute resource checks
but exceeded the internal RAM baseline (107 vs 90 data bytes, 4 vs 3 bit
storage bytes). M3EM tracks that issue separately. Neither profile is
qualified for deployment.

## M3EX snapshot trial

For both transports in one switch image, use the
[combined simulation commands](M3E.md#combined-transport-simulation).

Use the same simulator and bridge with the test-only native daemon.
For split builds set BIN to the directory containing rtlpgd-ram,
rtlpg-compile and rtlpg-publish and use the firmware builder's application
and adjacent map and scheduler header. For an integrated build run

```bash
set -e
make -j4 -C controller all build/rtlpgd-ram
BIN=$PWD/controller/build
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=l2ram)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    for scenario in confirm lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" \
            --bin-dir "$BIN" --ram-case "$scenario"
    done
done
```

Each invocation enrolls a fresh switch in RAM, publishes the 99-byte
[shared snapshot](sim_apply.md) and checks for idle through an acknowledged heartbeat.
The harness sends `apply 1` on stdin, waits for `armed 1`, checks idle
again and writes job 6 once. At job 7 it checks the live hostname and
compares running and candidate with the validated merge and the rollback
copy with the original enrolled settings.
The relay checks APPLIED and CONFIRM against sequence 1 and revision 1.

- **confirm** forwards CONFIRM and requires job 9 with the new name
  still present after the original rollback deadline. Require a matching
  post-start HEARTBEAT/ACK and an increase in the firmware ACK counter.
- **lost** discards CONFIRM. **wrong-seq** delivers it with sequence 2.
  Both must reach job 10 after about 60 simulated seconds and restore
  the original running and candidate bytes.
- **reconnect** waits 25 simulated seconds after the acknowledged
  heartbeat before dispatch. Hold the real CONFIRM and drop heartbeat
  ACKs until the switch expires its 75-second liveness timer. Allow the
  new REGISTER/ACK, then inject the unchanged CONFIRM 200 ms later,
  inside the original 60-second trial window. Require job 10, restoration
  of both OM copies, online status and exactly one additional accepted
  ACK. Watch through the original deadline for any job 9.

Check UART readback and scheduler flash counters independently of the
daemon. Sending CONFIRM gives the daemon no proof of settlement. No
persistence, physical switch or production activation is exercised.

With harness 745a9eda, native host 4e04077e and compact applications
f7b088b5, all six isolated cases passed. Both KeepLink RTL8373 and
SWGT024 RTL8372 reached job 9 at the 120 ms observation and job 10
at 60.12 s in both rollback cases. Times start at observed job 7 and
include 100 ms polling after CONFIRM. Both boards reported 79 B stack
headroom, no scheduler overruns, no hardware timeouts and no observed
flash jobs. Peak scheduler pass times were 3741 and 3864 µs respectively,
with a peak controller task time of 221 µs on both.

### Reconnect regression

The relay pauses rtlsim for 1.05 host seconds before forwarding the
new REGISTER to clear the daemon's ACK rate limit. Times below are
simulated, sampled every 100 ms during reconnect. Both original images
(f7b088b5 with 4e04077e) remained at job 7 until the held CONFIRM was
released at 49.90 s, then incorrectly entered job 9.

With 55f78d00 and native host 57f4eb2d, the switch rolled back at M1
expiry. Job 10 remained stable through 61 s from observed job 7.
The gap measures time from the last delivered heartbeat ACK to the
REGISTER ACK. Rollback and release times are relative to job 7.

| Compact board | ACK gap | Rollback | CONFIRM release |
| --- | ---: | ---: | ---: |
| KeepLink RTL8373 | 75.44 s | 49.60 s | 49.90 s |
| SWGT024 RTL8372 | 75.38 s | 49.70 s | 49.90 s |

This exercises the switch's response to a delayed CONFIRM already
issued by the daemon. It does not delay APPLIED at the controller.

All eight fixed-build cases passed. Normal confirmation included
post-start heartbeat progress on both boards. Lost and wrong-sequence
confirmations rolled back at 60.12 s. No flash jobs, hardware timeouts
or scheduler overruns were observed.

## M3EUL Ethernet save and offline boot

Run the opt-in simulator build in Bash from the integrated repository
root. Split builds use the same native tools and adjacent map and scheduler
header as M3EX. Each case starts with fresh volatile emulated NOR and a
new addressless virtual network. Never supply a backing file.

```bash
set -e
make -j4 -C controller all build/rtlpgd-ram
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX=l2ram SAVE=sim)
    make -j4 "${flags[@]}"
    image=$(make -j4 -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    for scenario in confirm lost wrong-seq reconnect; do
        sudo -n unshare --net python3 -B controller/l2_rx_test.py "$image" \
            --save --ram-case "$scenario"
    done
done
```

The harness requires an application ending in `-rx-l2ram-save.bin` and
firmware reporting `-l2save`. The M3EX operator dispatch, snapshot
comparison and wire checks still apply. No flash job may precede CONFIRM.
Lost, wrong-sequence and held-through-reconnect responses must leave save
idle, with zero flash steps and both original OM copies restored at job 10.

For **confirm**, watch the first change from job 7 after injecting CONFIRM.
Require job 12, one erase and one completion, program and verify activity,
a finished FL_SAVE and UART status `done` with 145 saved bytes. The 99 public
bytes gain the original 46-byte M1 binding. Job 9 proves only RAM settlement.
Check heartbeat progress and stable settings for another 61 simulated
seconds, stop the daemon, recheck the save and call `sim.reset()` once.

Watch another 61 simulated seconds with the controller absent. Expect
REGISTER attempts, zero ACKs and `connecting` (the agent reports `offline`
only after losing a previously acknowledged connection). Compare the full
running and candidate bytes with the trial, including the binding. Require
a clean startup with no skipped records, defaulted objects, pending edits,
confirmation window, new trial, query or flash job.

This checks a completed ordinary single-sector save. An interrupted save
can still leave a blank or invalid startup and cause factory fallback.
The controller has no durable result from sending CONFIRM. This fixture
does not test power cuts, hardware or production deployment.

### Split-build results

Save firmware 12540205 and native tools 5762dbb3 passed all eight cases.
Both boards retained the full OM offline after one save. The same four
cases per board passed with RAM-only firmware 5762dbb3 and zero flash
steps. Times start at observed job 7 and use the simulator clock.

| SAVE=sim board | Job 12 | Lost / wrong sequence | Reconnect rollback | Peak scheduler pass |
| --- | ---: | ---: | ---: | ---: |
| KeepLink RTL8373 | 95.544 ms | 60.12 s | 49.60 s | 45,840 µs |
| SWGT024 RTL8372 | 85.383 ms | 60.12 s | 49.70 s | 30,849 µs |

Both trials left 77 B of observed stack headroom. No hardware timeouts or
scheduler overruns were observed. KeepLink approached the 50 ms scheduler
limit during the save case. These measurements cover the small fixture only.
