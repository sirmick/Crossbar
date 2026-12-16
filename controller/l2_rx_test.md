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
