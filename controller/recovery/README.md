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

Preserve the loader and update formats. Require local opt-in. A heartbeat
outage leaves confirmed forwarding intact indefinitely. Only a trial has a
rollback deadline. Keep the previous confirmed running payload until the
trial succeeds, or restore local if there was none. Budget up to two 4096-byte
buffers plus decoded state, or reload a validated durable copy. If neither
fits, decline the trial or explicitly plan for local fallback. Check actual
RAM, bank usage and apply timing before enabling either mode.

| Mode | Offline cold boot | Switch NOR cost |
|---|---|---|
| Volatile, 512 KiB or 2 MiB | Local until a fresh online grant | None |
| Durable, verified 2 MiB only | Highest valid committed revision with a healthy boot history, else local | Four dedicated 4 KiB sectors plus boot marks |

The durable option supports autonomous restart where local startup alone
would disrupt forwarding. Require verified capacity, erase size, byte program
semantics, board reservations and installer audit. Reject unknown geometry.
Never probe by writing high addresses that could wrap into boot code.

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
  the proposed slots. The high loader alias in
  [loader/layout.h](../../loader/layout.h) lies beyond 2 MiB and
  alias_place() skips these chips. Require verified geometry, board-specific
  reservations and installer audit before allocating any upper sectors.
  Full-chip programming can destroy everything.

### Could compact staging be time-shared?

In principle four aligned sectors such as [0x44000, 0x48000) avoid the
loader's initial drop_upload erase, bridge data, legacy startup and loader
stage. They overlap actual application bytes. This would explicitly change
M2C's staging contract and sacrifice persistence across updates. It is
excluded from this model and recommendation.

A future design would need exclusive access, verified invalidation of **both**
commits before the first update write, no overlay access while upload,
conversion, copy, migration or recovery is pending, and a guaranteed way to
distinguish stale firmware bytes after interruption. Never clear progress to
make room. Require local fallback even after a cancelled upload, and a fresh
publication after install. Audit every writer including web, serial recovery,
older firmware, bridge images and installers. In particular the existing
loader's xmodem() stages via LDR_UPLOAD independently of the application.
An early abort can leave old overlay sectors intact and drop_upload() only
cleans the leading 16 KiB. An application-only interlock cannot enforce the
contract with this loader. Do not enable compact persistence on that basis.

## Contract exercised by the model

* Start from local credentials and ownership. The overlay is a complete
  nonsecret configuration over schema defaults. Isolate candidate/save so
  manual saves cannot promote it. The model retains RC1 bytes and identity,
  without simulating ASIC apply or OM merging.
* Require an online, session-bound grant for every new trial. Validate the
  exact enrollment epoch, machine, schema/build, positive 64-bit revision,
  length and SHA-256 against the authorized offer. The 4096-byte ceiling
  includes the 8-byte RC1 header. Check canonical codec round trip, CRC,
  skipped fields, controller records and secrets. Production still needs
  bounded parsing and cross-field validation.
* Serialize grants per enrollment. Persist the attempted high-water mark
  before activation. A lost grant consumes the attempt. Only successful
  post-apply check-in confirms a trial. A failed revision requires a higher
  publication. Volatile mode also permits an exact previous confirmation
  under a fresh grant, blocked until check-in so a failed reactivation cannot
  loop. Controller ledger loss or rollback requires reconciliation before
  further grants. Offline boot never reads the ledger.

### Durable commit and recovery

At [0x100000, 0x102000) store two bare payloads. Pair each with a metadata
sector 0x2000 bytes higher, ending at 0x104000. Erase inactive metadata
first, then erase, program and verify its payload. Only after check-in write
OVL1, little-endian revision and length, SHA-256 of the JSON target tuple,
payload SHA-256 and a SHA-256 checksum of the header. Verify then program
a final zero commit byte. Keep the previous slot. Cuts before commit can
leave the controller ahead of the device. Reconcile the actual boot revision
and publish higher, never infer device durability from the acknowledgment.

On boot validate marker, header, binding, digest and RC1 before selection.
A corrupt newer slot can expose an older valid confirmation. A failed boot
of the selected slot instead forces local startup. Before restoring it,
program the next erased health byte to FE. Clear it to FC only after a
local stability milestone independent of heartbeat and loader uptime.
This cannot promote a trial. An unfinished mark or exhausted log (3985
boots per commit) forces local recovery until a higher revision. This costs
two programs per healthy restore and can conservatively quarantine a good
revision on power loss. Verify repeated partial-page programming limits
and brownout behavior on the actual part. Byte-prefix cuts approximate NOR
failures, including cuts before and after the commit marker.

### Invalidation and trust

Upgrade disables opt-in and changes build identity. Release and factory
reset clear eligibility and the local epoch in the model. Require a fresh
nonreused epoch on re-enrollment. Before downgrade or re-enabling an old
build, rotate the binding or invalidate both commits to prevent resurrection.
These are integration requirements. The synthetic model assumes reliable
local identity and opt-in state, and leaves stale nonsecret bytes in place.

[flash_job.c](../../flash_job.c) handles CLI and runtime button reset.
The 10–30 second boot hold in boot.c calls flash_default_config() directly.
Both erase local startup and copy only 0x200 default bytes. Neither clears
overlay sectors. All reset and release paths must revoke eligibility durably
before reuse, including interrupted reset. The model never writes startup.

SHA-256 and CRC detect corruption. Anyone able to replace metadata and bytes
can recompute them. Offline revocation, malicious rollback and forged grants
require separate controls such as authenticated manifests and protected
monotonic state. TFTP and the plaintext token provide no such guarantees.
Ledger durability, grant freshness, check-in, local health and deadlines
are abstract events. Require simulator and hardware qualification separately.
