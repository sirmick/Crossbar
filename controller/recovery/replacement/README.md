# M3ES • Can startup survive a cut?

Standalone save reliability research for local and managed saves. The tagged
startup and query-counter experiments are archived at 9e7ad5f7.

Review experiment at 3ab3698d. No storage allocation or firmware change.
From the repo root with Python 3.8+ and a host C preprocessor, run

```sh
python3 -B -W ignore::ResourceWarning controller/recovery/replacement/test_journal.py -v
```

Six host tests pass for compact SWGT024_V2_0_UNMANAGED (512 KiB)
and KEEPLINK_KP_9000_9XHPML_V1_2 (2 MiB) profiles. The warning filter
covers existing schema reads. The model uses tools/layout.py and synthetic
tools/rtlpg_client.py RC1 records. It neither boots firmware nor talks to a
switch. Passing negative tests **reproduce loss** under incompatible writers.

## Decision for Mick

Can we reserve space permanently, or require every recovery image and
writer to understand a temporary reservation? Can a downgrade be refused
until startup is verified and scratch is clean? If arbitrary old images
must boot correctly at every cut, both redo designs fail on both sizes.
An old reader sees a blank home after erase even with a perfect journal.
Recovery would have to run below that reader, before handing it control.

| Design | Extra erase sectors | Consequence |
|---|---:|---|
| Existing erase and records first, header last | 0 | A cut after erase loses forwarding, local login and binding. CRC can detect damage but cannot reconstruct bytes. |
| Append within startup | 0 | May defer erase for small saves. Two general 4096 B records cannot coexist. Eventual garbage collection still needs an independent copy or guaranteed power. |
| Packed redo | 1 | At most 4063 B merged including RC1 header with this tag. Can replace a larger existing startup. Reject larger new saves before trial. |
| Full redo | 2 | Supports 4096 B merged. Extra erase for metadata. Home stays at the legacy address after recovery. |
| Alternating authoritative slots | 1 or more | Spreads wear and avoids copy-back. Needs protected ordering and commit data, reduced capacity or separate metadata, and changed readers. Legacy boot can silently choose stale credentials even after success. |

The 33 B cost is specific to this experiment. More identity or revision
metadata costs more. No claim that every encoding needs two extra sectors.
A compressed or delta representation needs a proven worst-case bound.
If no byte outside the single erase unit can be relied upon, arbitrary
repeated replacement is impossible under erase-before-reuse. Immediately
after erase every prior value has the same persistent representation.
Neither RAM, discovery nor factory defaults can supply the missing local
credentials offline. A volatile overlay fails the offline forwarding goal.

## Where could scratch live?

[layout.h](../../../layout.h) assigns all 128 low sectors in order.
Image 58, loader data 6, upload 58, loader stage 4, UPD1/CNV1 progress
1, startup 1. The [earlier audit](../README.md) details alternate profiles.
The tests check the boundaries, inferring the one-sector progress gap.

* **512 KiB** tests grant exclusive use at 0x7a000 for one or two sectors
  only as a counterfactual. A permanent reservation there requires retiring
  or moving loader staging, including /loader, appended install images,
  refused-upload cleanup and loaderless conversion. See
  [httpd.c](../../../httpd/httpd.c) and [boot.c](../../../boot.c).
  A different split could shrink image and staging, with coordinated
  CRC, installer, loader, recovery and migration changes. Spare bytes
  inside an occupied erase sector do not suffice.
* **Sharing loader stage** deserves separate review. Compact XMODEM ends
  exactly before 0x7a000. On already converted boards, an interlock might
  retain loader updates if all paths drain redo before staging, prohibit
  transactions while an update is pending, and distinguish aborted loader
  data from redo in both directions. Never run journal cleanup on arbitrary
  loader data. Audit loader_update, stage_drop and CNV1 ordering, including
  older applications introduced independently by serial recovery.
  The model assumes blank reserved media at entry. It cannot establish
  that interlock or safe first-use detection.
* **Sharing application upload** has a stronger conflict. In
  [loader.c](../../../loader/loader.c), handle_upload runs before the app,
  drop_upload can erase the leading 16 KiB, and recovery or console
  xmodem calls store independently. Both profiles fit the staged path.
  After commit and home erase, interrupt the 128-byte block at offset
  0x4000 just after sector erase. Even scratch at 0x44000 is lost.
  No successful install is necessary. An application mutex cannot help.
  A loader-aware recovery barrier or changed upload bounds would be needed.
  Also account for [loaderless cleanup](../../../update_apply.c),
  [copy resume](../../../boot0.c), bridge data at 0x60000 and legacy
  startup at 0x70000. Never clear progress to make room.
* **2 MiB** tests use [0x100000, 0x102000), disjoint from compact updates,
  machine data and even standard staging ending at 0x100000. This would
  supersede the M3C overlay there. Require explicit ownership of the range,
  migration from any prior use, verified geometry and installer audit.
  Unknown capacity, aliasing or board reservations disqualify it. Never
  probe by writing. Standard boot reads 0x70000 and needs explicit
  migration. Full-chip installation can destroy every copy.

The writer test projects just destructive erases onto the tracked sectors.
The second sweep through 0x7dfff represents a combined application and loader
upload colliding with unprotected scratch. A serialized, aware application
would prohibit this overlap. Only the first sweep models the independent
serial interruption. Disjoint writes establish byte survival alone.

## Cut invariant and limits

1. Start with a valid durable home at 0x7f000. Serialize every save, release,
   reset and update. Require the final validated merge to fit before apply.
   Preserve the entire local controller record and all local secrets. Only
   enter replacement after confirmation or a deliberate local operation.
2. Program padded merged bytes and SHA-256, read both back, then program
   a separate final zero byte. Before that marker the old home wins. Once
   marked and digest-valid the journal wins, even if the reply was lost.
3. Before normal boot, replay committed data to home if different. Verify
   every byte before retiring the marker sector, then clear any separate
   payload. Verify each erase. Recovery can restart after another cut.
   Only acknowledge clean completion after verification. Treat ambiguous
   I/O as uncertain, stop other writers and reconcile by readback.
4. During retirement a torn erase either leaves a matching committed copy
   identical to home or invalidates it. Before commit the marker stays
   erased or incomplete. This relies on stable reads, isolated erase units,
   monotonic programming and negligible digest collisions. The tests cut at
   every byte prefix of each erase/program including cleanup, repeat cuts
   during replay, and omit selected writes. For each scratch erase prefix,
   interrupt the next outstanding cleanup erase at byte 4075, recover
   again, then verify another maximum-size replacement. Full-capacity patterns exercise
   storage bounds independently of schema validity. Sparse NOR omits
   unrelated sectors. Verify page splitting, repeated partial-page programs,
   brownout behavior, endurance and cooperative timing separately.

A bad digest after independent media damage while home is torn falls outside
this argument. Production must preserve evidence and require local recovery
on ambiguity, never silently authorize defaults. SHA-256 supplies no
authentication. The model assumes trusted scratch, stable schema and
prevalidated records. It has no durable revision, boot-health rollback,
attempt ledger or authorization protocol. Identical RC1 bytes cannot identify
a publication. Decide how to bind durable revision and enrollment epoch
atomically or report unknown after restart and reconcile before new grants.
A bad confirmed configuration can still need local console recovery.

## Ownership and transitions

* The fixtures change hostname and port MTU while carrying a synthetic web login, peer,
  endpoint and passkey byte-for-byte. Release keeps login and forwarding,
  removes ownership and requires fresh enrollment. Factory reset uses an
  empty synthetic defaults record. Cuts before commitment retain the prior
  owner. After commitment only the released or reset state may win.
  Require deliberate retry if interrupted before commit. Revoke controller
  eligibility and rotate epochs before reuse. Logical revocation does not
  prove physical sanitization. Scratch holds secrets until erased and must
  be excluded from exports, update readers and diagnostics.
* Route local saves, runtime button and CLI reset in
  [flash_job.c](../../../flash_job.c) and the 10–30 s boot hold in
  [boot.c](../../../boot.c) through the same recovery boundary. Existing
  reset copies only 0x200 default bytes. The negative test shows a completed
  legacy reset followed by replay can restore enrollment. Never let unrelated
  saves promote trials. A release also needs the same protection.
* Drain and verify before upgrade, downgrade, conversion or handoff to a
  legacy reader. Require compatible schema and protected-field semantics,
  disable incompatible opt-in and reconcile before reactivation. Prevent
  stale replay after old firmware saves or resets. Independent XMODEM can
  install an unaware application while redo is pending even where its writes
  miss scratch. Loader uptime and serial image recovery prove neither
  credential continuity nor forwarding. If these transitions cannot be
  gated, exclude them from the guarantee or change the loader contract.
