# M3EDW • Competing flash writers at fd603253

**Refuse managed saves on both profiles today.** These are conditional
reservations, each one 4 KiB erase unit. Home remains at 0x7f000.
The proposed temporary record holds up to 4063 bytes of merged RC1
including its header, FF padding, SHA-256 over the padded bytes and a
separately programmed commit byte. No format change or allocation here.

| Compact board | Candidate | Additional proof required |
|---|---|---|
| SWGT024 RTL8372 512 KiB | [0x7e000, 0x7f000) | Completed loader installation or conversion, exclusive retirement of progress use during managed operation, bounded staging |
| KeepLink RTL8373 2 MiB | [0x100000, 0x101000) | Audited board and installer reservation including any previous overlay, verified physical capacity and absence of aliasing |

## Evidence and counterexamples

* **Conversion.** The [new host test](test_writers.c) runs the actual
  [boot.c](../../../boot.c) conversion with a synthetic CRC-correct stage.
  Arming CNV1 erases a populated low candidate. Cut after the metadata
  mark and before the first loader sector erase. Loader presence returns
  true with blank resident code. Calling conversion again despite RTLB
  finishes and clears progress. The high candidate and home survive.
  This is a function restart on the mock, no claim about CPU bootability.
  Missing stage can also cause abandonment and erase of stage, metadata
  and progress, or leave conversion unresolved after a sector mark.
* **Update.** The existing [progress test](test_progress.c) covers
  [update_apply](../../../update_apply.c) and [boot0](../../../boot0.c).
  Without RTLB a valid staged update replaces low scratch with UPD1.
  Resume before main trusts those marks and clears progress after copying.
  RTLB alone suppresses this path. It does not suppress CNV1 recovery.
  Both paths use low addresses on both chips. Treat exact legacy markers
  as legacy work, quarantine inconsistent combinations and torn residue.
* **Upload.** Both compact install and loader staging end at 0x7e000.
  Machine data ends at 0x8c000 on the larger board. The new test enters
  [upload_prog](../../../httpd/httpd.c) at its private final-page state.
  All 1–255 byte tails on the last legal page stop at the expected byte.
  An empty tail at the exclusive end still calls flash_write_bytes there.
  The shim performs no operation for zero length. The
  [device driver](../../../rtl837x_flash.c) enters its command loop even
  for zero length, so hardware behavior remains unqualified.
  As flagged in [progress.md](progress.md), only UP_PAGE has an explicit
  end check. The final partial sector erase and program lack the same
  proof. Transport budgets and later readback cannot establish isolation.
  These are local writer checks, without HTTP traffic or out-of-range
  programming. Require a checked start and end for each destination,
  skip empty writes, and check address within the range and count at most
  end minus address before every program. Require the entire aligned
  sector inside the range before scheduling or executing erase. Cover
  every final length and refusal at the limit before admission.
* **Image provenance.** [test_writer_images.py](test_writer_images.py)
  invokes [mkchip](../../../tools/mkchip.py) in memory. With a base,
  application, loader and released config, the byte at 0x79fff is cleared
  and the byte at 0x7a000 survives. Both boards retain a digest-valid
  committed record with the old enrollment alongside the released home.
  Blind replay would undo release. A fresh loader and RTLB cannot certify
  scratch provenance. The same clear boundary precedes config-from.
  The [installer](../../../installer/installer.c) copy loop writes only
  [0, 0x78000), also leaving unrelated state possible. Exclude mixed
  bases, raw restores and installer transitions pending reconciliation.
* **Reset order by inspection.** In [firmware_init](../../../rtlplayground.c)
  conversion and update precede the [boot hold](../../../boot.c), which
  precedes om_init and execute_config. The 10–30 s hold directly erases
  home and copies 512 default bytes. Runtime button and CLI factory jobs
  in [flash_job.c](../../../flash_job.c) also erase home, copy defaults
  and bypass save verification. Neither retires redo. The existing
  [reset counterexample](test_journal.py) covers resurrection after reset
  using both the original two-sector model and packed redo at 0x7e000
  on SWGT024 and 0x100000 on KeepLink. The conversion test counts exactly
  six erases before the interruption, excluding any resident-sector erase.
  Recovery placed at startup decode would already be too late.

## Admission boundary

1. Verify compact geometry and erase isolation without destructive probes.
   Require trusted installation history, approved resident loader bytes,
   correct trailer and layout, verified slot and application CRC, successful
   loader boot and compatible application. Require valid local startup,
   completed migration, no outstanding job, stage or conversion and all
   4096 scratch bytes erased at first admission. Never infer ownership
   from erased prefixes, RC1, RTLB or a digest. Unknown history or media
   requires local reconciliation with evidence preserved.
2. Enforce compatible rescue throughout. [Loader](../../../loader/loader.c)
   staged XMODEM ends at 0x7a000 and high alias placement skips these sizes.
   Independent install before replay can still select an unaware reader.
   Gate all install paths or require recovery below that reader. Drain and
   verify home and clean scratch before planned transitions. Requalify
   after loader maintenance, which rewrites resident code in place.
3. Within that exclusive lifecycle classify before competing writers,
   replay and verify before reset or startup consumption, and serialize
   local saves, release, both reset paths and managed saves through verified
   retirement. Commit a requested reset after recovery. Never report success
   until readback and cleanup complete. Stop on ambiguity. Reject oversize
   merges before trial. No normal boot writes, counters or history required
   by this proposal. Protect scratch like home.

## Reproduce from repository root in Bash

Both host binaries and the Python test passed on synthetic fixtures. The
PCON substitution only permits parsing discarded GPIO code. Linker section
collection drops unrelated firmware. No target build, full boot, networking,
physical NOR, hardware timing or deployment was exercised.

```bash
(
set -e
r=controller/recovery/replacement
d=$(mktemp -d)
trap 'rm -f "$d/writers" "$d/progress" && rmdir "$d"' EXIT
flags=(-std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter
       -Wno-unknown-pragmas -Wno-pointer-sign -DRTLP_HOST_TEST -DLAYOUT_COMPACT
       -include test/sdcc_shim.h -Itest/stub -Itest -I. -Iom -Ihttpd -Iuip)
common=(test/crc16_host.c test/flash_dev.c update_apply.c)
gcc "${flags[@]}" -ffunction-sections -fdata-sections -Wl,--gc-sections \
    -DPCON=tx_seq "$r/test_writers.c" boot.c "${common[@]}" -o "$d/writers"
"$d/writers"
gcc "${flags[@]}" "$r/test_progress.c" test/update_shim.c boot0.c \
    "${common[@]}" -o "$d/progress"
"$d/progress"
python3 -B -W ignore::ResourceWarning "$r/test_writer_images.py" -v
)
```
