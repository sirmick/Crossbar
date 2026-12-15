# M3C recovery experiment

Run from the repository root with Python 3.8+ and a host C preprocessor.

```sh
python3 -B controller/recovery/model.py
python3 -B -W ignore::ResourceWarning controller/recovery/test_model.py -v
```

The warning filter quiets unclosed reads in the existing schema tools.
The demo confirms revision 1, interrupts revision 2, then denies its replay.
The tests use the repository RC1 codec and preprocess the real layout headers.
All device state is synthetic. No firmware, service or physical flash access.

## Recommendation

Keep the installed loader and both update formats. Start with a volatile
overlay on **both** capacities, gated by explicit local opt-in and measured RAM
headroom. Keep the durable attempt ledger on the controller. On a verified
2 MiB part only, the model also evaluates an optional two-sector cache at
[0x100000, 0x102000). It avoids a re-download but still requires a fresh
controller grant. Unless transfer cost warrants the extra wear, board audit
and write path, omit the cache. Never probe this range by writing. On smaller
chips high addresses can wrap into boot code.

### Why compact has no spare sector

Half-open ranges from [layout.h](../../layout.h) at f2a06d5a, compact build.
The six reservations total 128 erase sectors.

| Range | Sectors | Consumer |
|---|---:|---|
| 00000–3a000 | 58 | Image including loader or home, UI, factory defaults, help and CRC |
| 3a000–40000 | 6 | Boot count, RTLB metadata and home slot |
| 40000–7a000 | 58 | Full application upload |
| 7a000–7e000 | 4 | Loader upload or appended loader |
| 7e000–7f000 | 1 | UPD1 or CNV1 progress |
| 7f000–80000 | 1 | Local startup and ownership |

* [loader/loader.c](../../loader/loader.c) handles uploads before application
  startup. Even an unrecognized header can trigger drop_upload(), erasing
  the first four staging sectors. install() replaces the home slot and
  application ranges. Recovery after three boot marks offers a console or
  XMODEM window. [house_second](../../rtlplayground.c) confirms loader uptime
  after 15 seconds independently of management connectivity. Neither signal
  confirms an overlay.
* [httpd/httpd.c](../../httpd/httpd.c) allows the full compact image plus
  loader. [boot.c](../../boot.c) consumes the loader stage and conversion
  record. [update_apply.c](../../update_apply.c) can erase the entire bad
  upload without a loader. [boot0.c](../../boot0.c) resumes sector copies
  using UPD1 and clears staging. Even temporarily unused holes cannot be
  assumed durable. Shrinking the image alone breaks existing fixed CRC and
  install boundaries. A durable independent compact slot would require a new
  storage or layout contract. Keep managed delivery disabled if RAM is short.
* Standard layout keeps local config at 0x70000 and stages a full 512 KiB
  image at [0x80000, 0x100000). Compact machine data occupies
  [0x80000, 0x8c000) where supported, with bridge transfer at 0x60000
  and legacy config migration from 0x70000. Never mix these profiles in
  place without the migration procedure. Both upload ranges end before
  the proposed cache. The high loader alias in
  [loader/layout.h](../../loader/layout.h) lies beyond 2 MiB and
  alias_place() skips these chips. Require verified geometry, board-specific
  reservations and installer audit before allocating any upper sectors.
  Full-chip programming can destroy everything.

## Contract exercised by the model

1. Boot local every time. The running offer represents a complete managed
   nonsecret configuration over schema defaults, retaining local ownership
   and credentials. Firmware must isolate candidate/save from this view so a
   manual save cannot accidentally promote it. No merge or ASIC apply is
   simulated. A timeout before or after confirmation restores local operation.
   A broken local management path requires local repair.
2. Validate in RAM against an independently authorized manifest binding a
   unique enrollment epoch, exact machine, schema/build identity, positive
   64-bit revision, length and SHA-256. The 4096 bytes include the 8-byte
   RC1 header, leaving 4088 record bytes. The model checks canonical codec
   round trip, CRC, skipped fields, controller settings and secrets. The
   geometry test exercises the storage ceiling with opaque bytes. Production
   still needs strict bounded parsing and cross-field validation.
3. Serialize per enrollment. Persist the attempted high-water mark and pending
   grant atomically **before** allowing activation or cache writes. A crash
   here sacrifices a revision safely. On large NOR erase only the inactive
   slot, program, then verify readback. Length, digest and active slot live
   in the controller ledger, leaving a full sector per payload. Cuts during
   erase/program leave the confirmed copy intact. Boot ignores both slots
   until authorized. A corrupt cache falls back to local.
4. Only a successful post-apply check-in for this grant commits confirmation
   and switches slots. A failed trial requires a higher published revision.
   An exact previous confirmation can be retried online under a fresh grant.
   Mark it blocked before reactivation until check-in succeeds, so a crash
   cannot loop even after intervening failed publishes. Offline rollback is
   always to local. Controller ledger loss or rollback must disable delivery
   pending reconciliation or fresh enrollment.
5. Upgrade boots local, disables opt-in and invalidates old target offers.
   Require a compatible new publication. Factory reset and release must
   revoke the epoch and ignore residual cache bytes even across downgrade.
   [flash_job.c](../../flash_job.c) handles CLI and runtime button reset.
   The 10–30 second boot hold in boot.c calls flash_default_config() directly.
   Both erase local startup and copy only 0x200 default bytes. Neither clears
   a future overlay. The model invalidates ownership logically without writing
   that sector. A new enrollment needs a distinct epoch. Physical sanitization
   of cached nonsecret settings is a separate concern.

Ledger replacement, fresh session authorization, deadline and check-in are
abstract events. No disk durability, authentication, timing, flash electrical
behavior or reset atomicity is proven. TFTP, a plaintext token and an untrusted
digest cannot establish freshness or authenticity. Require replay-resistant
session binding, durable controller commits, serialized update/reset jobs,
bank/RAM/timing measurements and simulator power-cut testing before a receiver.
This is layout evidence only.
