# M3EF RAM receiver probe

Local synthetic experiment based on 779267a4. The opt-in link includes
[config_rx.c](../config_rx.c) with no caller. The default firmware has
no receiver. No production wire encoding, activation or storage decision.

## Call boundary

Use [config_rx.h](../config_rx.h) from one serialized cooperative owner.
All descriptors are host order. The caller checks non-null offer storage,
packet framing, opcode, complete lengths before narrowing, active attempt, target,
endpoint and deadlines before dispatch. The receiver sees only DATA
payloads and block numbers. See [the explicit Apply contract](M3E-protocol.md).

1. Acquire exclusive idle OM and digest access, keeping running state
   immutable. Call cfg_rx_begin with a complete offer in XDATA. It copies
   mode, bare length (9 through 4096) and SHA-256. Busy or invalid begins
   return zero without replacing an outstanding transfer.
2. Populate cfg_rx_in and call cfg_rx_data once per block. Supply readable
   XDATA disjoint from receiver storage for the declared length until
   return. A null data pointer is legal only for zero length. No ISR or
   concurrent writes. The callback copies or compares at most 512 bytes.
   Ethernet starts at zero and ends by length. TFTP starts at one, ends on
   a short block and requires empty DATA 9 at 4096. One means advance on
   new data or re-ACK the identical last TFTP block, including during
   validation and retained success. Track the outstanding request externally.
   Wrong mode, out-of-order or stale blocks and conflicting repeats return
   zero without mutation. Wrong length or missing data on the expected
   block aborts. Poll the step result to distinguish failure from ignore.
3. Call cfg_rx_step once per fresh scheduler turn. One means pending,
   including waiting for DATA. Hash initialization, each eight-round
   digest slice and each strict OM step run on separate turns. The same
   frozen om_input backs both probes. Zero means idle or rejected. A
   retained merged size of at least eight makes om_stage valid only under
   continued exclusion and eligibility. No ACK implies validation.
4. On expiry, revocation, error, cancellation or disposal call cfg_rx_cancel.
   This invalidates success and stops block acceptance immediately. Keep
   stepping until zero before releasing exclusion. Only a started strict job must drain
   even after cancellation, with its result discarded. The next digest
   begin resets abandoned hash state. Treat all scratch as invalid after
   release. A real integration needs sensitive stage cleanup.

The caller still owes an explicit Apply request, attempt correlation,
liveness and binding checks before every wake, absolute transfer and
validation deadlines, bounded same-attempt retries, TID pinning, final ACK dally and rate limits.
Keep unrelated traffic away from the active attempt. SHA-256 detects
corruption only. OM arbitration, confirmation, rollback, persistence and
power-cut recovery remain separate gates.

## Reproduce from the repository root

```sh
make -j4 -C controller all test-import test-compile
make -j4 -C test -f om_strict.mk strict
make -j4 -C test -f om_strict.mk strict RX=1
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    for rx in 0 1; do
        make -j4 MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=1 \
            DIGEST=1 OM_STRICT=1 RX="$rx" GIT_VERSION=779267a4 SDCC_REV=8954637b || exit 1
    done
done
```

All passed. Host ASan/UBSan replayed 108 strict vectors per board and two
reduced-sector vectors via both paths. The controller hash supplies the
offer. Tests cover wrong digests, invalidation during receipt, hashing and
strict work, duplicate data, oversized and short blocks, and 511, 512,
513, 1024, 4095 and 4096 byte framing. Boundary payloads exercise receipt
and subsequent strict rejection. Dense valid public and merged sizes were
3783/3851 on KeepLink and 3267/3335 on SWGT024.

Patched SDCC toolchain sdcc-1397895099. Both profiles already include
strict OM and shared digest, which displaces ChaCha20 in this build.
Read banks.txt, config_rx.rel and rtlplayground.mem in each build directory.

| Board | RX | Free B1/B2/B3 (bytes) | ROM used | XDATA used | Stack capacity |
|---|---:|---|---:|---:|---:|
| KeepLink RTL8373 | 0 | 1102/1142/1116 | 158926 | 31839 | 131 |
| KeepLink RTL8373 | 1 | 855/808/824 | 159799 | 31923 | 130 |
| SWGT024 RTL8372 | 0 | 1133/1084/1093 | 158976 | 31839 | 131 |
| SWGT024 RTL8372 | 1 | 831/805/801 | 159849 | 31923 | 130 |

Receiver cost on each board is 873 bytes in bank 3 before repacking
other objects, 84 XDATA bytes including the input descriptor, zero DSEG
and one BSEG bit. Stack capacity falls by one byte. The caller's offer,
transport buffers and scheduling code are excluded. Remaining space is
fragmented. Measure callback latency, stack paint and worst-case scheduler
load with concurrent liveness before enabling any caller. No runtime
firmware, network, MIPS, hardware or deployment testing in this slice.

## RX=sim timing follow-up

Use an existing local ovs-rtlpg checkout with rtlsim built. Run from this
repository root in Bash, with OVS set to that checkout. Select the compact
application image directly. A preliminary boot-image comparison also ran
the loader's automatic boot-count erase in simulated RAM on KeepLink,
including in the idle control. The application-only runs below exclude the
loader and check for zero scheduler flash jobs. No persistent flash backing,
NIC, promotion or settings changes.

```sh
set -e
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=1 DIGEST=1 OM_STRICT=1
           RX=sim GIT_VERSION=ccea2a8c SDCC_REV=8954637b)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    PYTHONPATH="$OVS/tests" python3 -B controller/sim_rx.py "$image" "$OVS/boards/${m,,}.json"
done
```

[sim_rx.py](sim_rx.py) stages one dense public RC1 and its hashlib digest
over the local simulator control socket. Each path and the equal-duration
idle control use a fresh boot. A separate fixed rxsim task leaves ctrl
unchanged. It handles one begin, block or cooperative validation call per
wake, requesting 5 ms sleep (two scheduler ticks). No UART commands during
the timed job. Total simulated wall time starts at the mailbox request
and ends at successful validation and release. Receipt starts after begin.
The hash interval ends at the first OM phase change. All times include
scheduler delays. Public and merged lengths matched on factory fixtures.

| Board and path | Bytes | Steps | Receipt ms | Hash to OM ms | Remaining OM ms | Total ms | ctrl ticks |
|---|---:|---:|---:|---:|---:|---:|---:|
| KeepLink Ethernet | 3783 | 746 | 80.249 | 4819.673 | 2596.053 | 7501.921 | 7 |
| KeepLink TFTP | 3783 | 746 | 80.249 | 4819.673 | 2596.053 | 7501.921 | 7 |
| SWGT024 Ethernet | 3267 | 653 | 70.303 | 4179.616 | 2295.726 | 6553.468 | 6 |
| SWGT024 TFTP | 3267 | 653 | 70.304 | 4179.615 | 2295.726 | 6553.468 | 6 |

UART observations after equal elapsed time, idle → active. Both transports
gave the same maxima. Paint and maxima cover the whole boot, including the
measurement commands. Load samples cover the last reported second.

| Board | rxsim peak µs | Pass peak µs | Stack left B | Load % |
|---|---:|---:|---:|---:|
| KeepLink | 49 → 4995 | 2617 → 5750 | 91 → 84 | 23 → 43 |
| SWGT024 | 49 → 4866 | 2537 → 5621 | 89 → 84 | 23 → 42 |

Before completion of the first OM step, rxsim peaked at 3047 and 3053 µs
respectively. The largest steps occurred during strict work. Both boards
had zero overruns and hardware timeouts. Ordinary unenrolled ctrl ran as
often as in the idle control, peaking at 165 µs in all six runs.
The simulation builds leave 688/683/730 and 664/712/675 bank bytes free,
respectively, with 36067 XDATA bytes used and 130 bytes stack capacity.
The extra task uses one fixed slot from the scheduler's pool.

These fixtures leave 7.498 and 8.447 seconds of a 15 second budget.
This is a measurement with all blocks immediately available. It excludes
transfer latency, retries, enrolled heartbeat traffic, contention, loaded
ports and hardware timing. The scheduler pass can already exceed a 5 ms
tick. Measure those effects and maximum valid workloads before choosing a
production cadence. The harness has no runtime deadline or production
caller. The host script checks the elapsed budget after completion.
