# M3ES addendum • Compact UPDATE_PROGRESS after conversion

Audit against 3ab3698d, with the [packed redo experiment](README.md) at
9d4dec4d. References to M3EP identity costs below are historical (9e7ad5f7).

**Conditional candidate only.** On both compact sizes an already installed,
verified layout-2 loader normally leaves [0x7e000, 0x7f000) alone. Borrowing
that single sector could preserve nominal application and loader staging
capacity. It cannot provide unconditional replacement with existing recovery
images, arbitrary downgrades, unrestricted 4096 B saves or the full protocol
contract. No allocation, migration or firmware change is proposed here.

## Who owns the sector today?

| Path | Evidence and consequence |
|---|---|
| Loaderless update | [update_apply.c](../../../update_apply.c) checks flash size and the four RTLB bytes at 0x3b000. Without RTLB a verified staged image causes sector erase, UPD1 and boot_copy. Bad-image cleanup erases application staging. |
| Early copy resume | [boot0.c](../../../boot0.c) calls boot_resume before main. Exact UPD1 plus absent RTLB permits copying without fresh image validation. Progress bytes start at +4, 58 compact sectors in reverse order, then staging and progress erased. RTLB suppresses resume even for exact UPD1. Never infer availability from that suppression. |
| Compact conversion | [boot.c](../../../boot.c) loader_convert_arm erases and writes CNV1 for accepted loaderless uploads. loader_convert checks CNV1 **even with RTLB**. It marks slot, metadata and loader sectors at +4 through +9. RTLB precedes copying sectors 3 through 0. Completion drops stage and erases progress. Abandonment can erase stage, metadata and progress. An interrupted conversion can leave a valid-looking RTLB before the loader is complete. |
| Installed loader | [loader.c](../../../loader/loader.c) handles staging before app start. Both chips fit the non-small staged path. XMODEM store writes 128 B blocks below 0x7a000, drop_upload erases the first 16 KiB there, install updates slot, app, RTLB and boot count. No progress writer. High alias placement skips these sizes. Serial recovery can still install an unaware app before replay. |
| Web and loader maintenance | [httpd.c](../../../httpd/httpd.c) compact combined upload and /loader have nominal exclusive end 0x7e000. Accepted uploads can call loader_convert_arm, which returns on RTLB. Refusal cleanup drops four loader-stage sectors. On an installed board the combined image ignores the appended loader for conversion. Standalone loader_update reads [0x7a000, 0x7e000), rewrites [0, 0x4000) in place and on verified success clears stage. It has no UPD1/CNV1 protection. A cut can prevent boot independently of startup. |

Do not rely on the HTTP end constants alone as a storage boundary. In
upload_prog's page loop the explicit end check is conditional on UP_PAGE.
The final partial write and its sector erase also need a proved range
invariant. Require checks before every nonempty erase/program and no
zero-length command at the limit, plus boundary regression tests before
claiming isolation. Serialize uploads, pending reset, refused uploads,
loader update and all flash jobs through verified cleanup. Exclude loader
self-update from power-loss guarantees. Requalify the loader afterwards.

## Admission and recovery order

1. Establish known chip geometry, board, compact layout and trusted install
   history. Verify actual resident loader bytes against an approved build,
   including start, CRC and layout trailer. Check RTLB layout and CRC over
   the slot and application ranges as in [bridge_image.py](../../../tools/bridge_image.py).
   Require a successful boot via that loader and a known compatible app.
   Neither loader_present nor has_loader does this. Even valid code and
   metadata can coexist with unfinished CNV1 cleanup. CRC establishes no
   provenance. If these checks cannot be established, exclude the board.
2. Require completed migration, no pending copy, conversion, upload or
   loader job, verified valid local startup and **all 4096 bytes erased**
   before first use. A blank prefix can hide progress marks. Give exact
   legacy markers to the applicable legacy recovery path, never reclaim
   them as scratch. Quarantine inconsistent state, including suppressed
   UPD1 with RTLB. The app cannot arbitrate an earlier boot0 copy.
   [bootpack.py](../../../tools/bootpack.py) pads compact images with FF,
   but [mkchip.py](../../../tools/mkchip.py) with a base clears only through
   0x7a000 exclusive before optional replacements. It can preserve stale
   redo alongside unrelated startup. Exclude raw restores, installer,
   bridge and mixed-layout transitions without explicit reconciliation.
3. First use and interrupted journal cleanup are different cases. Require
   independent durable evidence of entry into this format or trusted
   exclusive lifecycle control. A valid bound home descriptor can identify
   an interrupted prepare or retirement. A committed, independently
   validated redo must stand alone while home is erased. Bind both to the
   same provisioned device and generation with explicit transition rules.
   Unknown nonblank media alone cannot distinguish imported residue from
   a cut. Never run the model's unconditional scratch cleanup on it.
   Initial conversion to a tagged home itself needs a cut-safe bootstrap
   or conservative local intervention. A marker stored only in home
   disappears at exactly the wrong time.
4. In [firmware_init](../../../rtlplayground.c), loader_convert and
   check_and_flash_update_image precede early_boot_handle_button, om_init
   and execute_config. An aware boot must classify and protect redo before
   any competing writer, then replay and verify before startup consumption
   or the 10–30 s button reset. Turn that reset, runtime button, CLI reset,
   local saves and release into serialized transactions. A requested reset
   follows recovery and durably retires old authority before success.
   Before its commit a cut can retain the old state. Never allow an
   unaware reset followed by replay of old credentials. Preserve evidence
   on ambiguity. Scratch contains local secrets and requires the same
   access restrictions as startup, including physical console access.
5. Before any planned upgrade or downgrade drain redo, verify clean home
   and scratch, check reader compatibility and retire incompatible pairing.
   A legacy save can strip metadata or change ownership. Re-entry requires
   fresh qualification. A compact loader checks image integrity but does
   not enforce this handoff for independent XMODEM. An old app can see
   blank home or reset it while redo remains. Require an enforceable
   recovery-image restriction or recovery below the app. Otherwise exclude
   that transition even though XMODEM never writes progress directly.

## Discriminator and capacity

Keep the exact RC1 bytes 00 52 43 31 at offset zero in this thought
experiment, including reset and release. From erased FF, any interrupted
monotonic program toward a byte x or erase back to FF yields y satisfying
(x & y) == x. The second byte 52 hex retains bits missing from both 50
(UPD1) and 4e (CNV1). Neither legacy marker can appear. Conversely the
legacy first byte cannot become 00 under the same rule. This argument
covers arbitrary bit subsets under the stated assumption. It fails for
unconstrained corruption, programming over dirty media, changing header
format or clearing the prefix to zero during retirement. A zero word can
pass through either legacy magic during erase. Keep invalidation away from
the discriminator. Exact RC1 alone proves neither completeness nor intent.
Require final marker, integrity over all data and metadata, schema,
ownership and generation validation. Torn legacy records can also have
unrecognizable headers. Noncollision does not authorize erasure.

The tested tag leaves 4063 B merged, including RC1 header. Retaining the
190 B ticket with an equivalent protected trailer in **both home and redo**
leaves at most 3873 B before state, sequencing, alignment and any extra
binding. Retain epoch even when local-only, invalidate ticket atomically
on edits, and reject oversize merges before trial. Existing bare-home
replay discards ticket evidence. Side metadata solely in progress would
be lost on reuse. No independent challenge log fits by assumption at
that bound. A shared counter needs cut-safe carry across every erase,
including failed trials and resets. Charging a startup rewrite per active
boot increases wear. Without proven challenge nonreuse disable activation.
No protocol guarantees follow from these tests.

## Host checks

From the repository root, run the following in Bash. The C test links
real boot0 and update_apply against test/flash_dev, with synthetic bytes
on both sizes. It checks addresses, marker bit constraints, RTLB-only
suppression, loaderless overwrite, cut after UPD1 and resume. Python
reuses the existing byte-prefix cuts at this address for replacement,
release and reset. Both passed. Conversion, HTTP, loader, reset ordering
and image compatibility are source audits. No hardware, simulator boot,
protocol metadata, physical NOR qualification or firmware builds.

```bash
(
  set -e
  d=$(mktemp -d)
  trap 'rm -f "$d/progress" && rmdir "$d"' EXIT
  gcc -std=gnu11 -O1 -Wall -Wextra -Werror -Wno-unused-parameter \
    -Wno-unknown-pragmas -Wno-pointer-sign -DRTLP_HOST_TEST -DLAYOUT_COMPACT \
    -include test/sdcc_shim.h -Itest/stub -Itest -I. -Iom -Ihttpd -Iuip \
    controller/recovery/replacement/test_progress.c test/update_shim.c \
    test/crc16_host.c test/flash_dev.c update_apply.c boot0.c -o "$d/progress"
  "$d/progress"
  cd controller/recovery/replacement
  python3 -B -W ignore::ResourceWarning - <<'PY'
from test_journal import BOARDS, Journal, Replacement, records
for size, board in BOARDS.items():
    old, new, released, factory = records(board)
    j = Journal(size, 0x7e000, 1)
    for a, b in ((old, new), (new, released), (new, factory)):
        assert b[:4] == b'\0RC1'
        Replacement().check_cuts(j, a, b)
    print(board, "PASS")
PY
)
```
