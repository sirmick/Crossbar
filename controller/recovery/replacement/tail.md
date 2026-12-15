# M3EJ follow-up • Amortizing query reservations

Separate host experiment against [0c221ccb](tagged.md). No changes to that
model, firmware, layout or crypto. From the worktree root run

```sh
python3 -B -W ignore::ResourceWarning controller/recovery/replacement/test_tail.py -v
```

Eight synthetic tests, Python 3.8+ and the existing fixture preprocessor.
**Conditional result.** The tail amortizes erase cycles under the original
ordered byte-prefix model plus stable single-byte marks. Unconditional
nonreuse fails if a completed mark can subsequently read erased, or a stale
redo can replace a lost home. Two passing negative controls reproduce reuse.
There is no evidence here that either board's actual NOR meets the conditions.

## Cost

All numbers below are erases **of each sector**, starting with clean redo
and a newly written home. A reservation attempt includes boots dying before
first send. Failed trials write no additional startup data. The first row
compares both implementations on compact SWGT024 512 KiB and KeepLink 2 MiB
with conditional progress reuse, and KeepLink with upper redo. Remaining
stress cases use the identical algorithm on synthetic SWGT024.

| Workload | Original | 64-byte tail |
|---|---:|---:|
| 1024 reservations, 0–2 sends each, no saves | 1024 | 15 |
| 128 reservations, local save every 16 | 136 calculated | 8 |
| 128 reservations, local save every boot | 256 calculated | 128 |
| 128 consecutive partial marks, no sends | no equivalent mark | 127 |

Each save, reset, release or rollover journals a new serial and an empty
tail. Between saves, B positive successful reservations cost floor((B−1)/64)
rollovers. Add the number of saves. The 1025th reservation incurs rollover
16. Steady state with no saves approaches one erase per 64 reservations per
unit. Offline boots without a query need no reservation. A boot loop after
the send still consumes marks. Repeated cuts during cleanup or partial marks
can erase the benefit. These are operation counts, not lifetime predictions.

| Budget including RC1 header | RC1 ceiling | Margin over 3881 |
|---|---:|---:|
| Original tagged | 3978 | 97 |
| With 64 marks | 3914 | 33 |

The 3881 B bound covers the final saved record. In tools/om_gen.py,
saved_worst starts with the 8-byte header and includes every stored cfg
field, including the controller binding and local secrets. For each
compact build, run `python3 -B tools/om_gen.py -s schema -s "$build/sched/om"`
and add `-x state_dbg.py` for the debug-off profile. Both boards with
and without debug reported 3881 B. This is an upper bound for the current
schema. The host boundary test uses opaque CRC-valid bodies of 3881, 3914
and 3915 B. Preflight actual merged bytes before any trial or local save.
Reserving
a whole extra 256 B page within the same sector would leave just 3722 B.

## Nonreuse argument and failure boundary

* The simulated TAL1 record carves offsets [3914,3978) out of the previous
  padded RC1 region. It excludes precisely these bytes from the private
  SHA-256 input. The serial, installation identity, explicit association
  and all RC1 bytes remain covered. Redo must always have erased marks.
  Never mix the two formats in place. Establish a fresh pairing and a
  nonoverlapping generation domain before migration or re-entry.
* Encode the high 64 challenge bits as a positive 58-bit transaction
  serial shifted left six plus slot 0–63. The low 64 bits count queries
  from one in RAM. Refuse wrap. Losing the volatile counter requires
  another reservation. The exclusive session checks unchanged home and
  blank redo before every send. A save invalidates the session even if
  startup bytes are identical. A failed trial cannot refund a mark.
* On clean paired startup accept a prefix of zeros and erased suffix.
  Program the first FF to 00. Verify the full resulting sector, pairing
  and clean redo before sending. A boot seeing 00 skips the slot even
  if nothing was sent. FF is retryable **only** if it proves no previous
  send for this slot and the cell is still safe to program. A single
  intermediate value at the frontier forces a new serial before sending.
  A hole or multiple ambiguous marks blocks reservation. The model tries
  all 256 single-byte outcomes. Uncertain reads require stopping locally.
* Rollover and every replacement commit serial + 1 before reclaiming
  the old marks. Until commit the old serial retains its marks. After
  commit recovery restores the successor before any send. No mark can
  be issued until home verifies and scratch retirement verifies. Tests
  cut every byte prefix during rollover, edit and reset, retry interrupted
  recovery, and require a strictly greater challenge after reboot or a
  fresh pairing following reset. Reset clears the epoch, never the serial.
  Mark loss during an in-progress home erase is safe only because committed
  redo is independently valid and no query can race recovery.
* Reject older valid redo, marked redo, and same-serial redo that would
  clear home marks. A valid blank-tail redo beside **missing** home is
  indistinguishable from legitimate interrupted copy. Injecting that
  stale pair reproduces a prior challenge. So does reverting just the last
  consumed byte to FF. The immutable digest cannot distinguish either case.
  No scanning rule detects a shorter but well-formed prefix. Restarting
  with a new serial on every apparently clean boot gives up amortization.
  Restores, conflicting writers and undetectable corruption require an
  independent freshness source or disabled activation.

## NOR qualification remains open

[rtl837x_flash.h](../../../rtl837x_flash.h) uses 256 B pages and 4096 B
erase units. The application [flash_write_bytes](../../../rtl837x_flash.c)
issues a page program up to the next four-byte boundary. Projecting the
model's writes through that rule counts **128 commands on the last home
page** per full round (64 during copy including FF, then 64 one-byte
marks), and 65 on redo (body plus separate commit). The marks share the
page with RC1 and integrity metadata. Some four-byte words receive multiple
program commands. Even skipping FF commands needs a new budget and tests.

Verify exact chip variants, byte granularity, allowed partial programs
per page and ECC unit, interrupted program retry even when FF is read,
adjacent-cell stability, retention after brownout, and reliable erase
completion. An ambiguous page may contain damaged credentials or serial,
beyond the single torn byte studied here. Do not attempt rollover from
untrusted startup. Retain the original [admission and rescue gates](progress.md)
including external lifecycle qualification, compatible recovery before
startup/reset, and clean handoff before downgrade. If these page guarantees
cannot be established, evaluate separate qualified monotonic storage on
larger boards or retain the cost of verified whole-record reservations
subject to their own flash qualification. No hardware, network, firmware
boot, real page-failure injection or allocation is included.
