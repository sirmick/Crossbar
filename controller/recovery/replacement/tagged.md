# M3EJ • Tagged startup and query freshness

Host experiment on 3df7b5a7. No allocation, format decision or firmware
changes. Run from the repository root with Python 3.8+ and a C preprocessor.

```sh
python3 -B -W ignore::ResourceWarning controller/recovery/replacement/test_tagged.py -v
```

The seven tests use synthetic in-memory sectors and the [earlier fixtures](README.md).
They exercise compact SWGT024_V2_0_UNMANAGED (512 KiB) and
KEEPLINK_KP_9000_9XHPML_V1_2 (2 MiB) with conditional progress reuse,
and the latter with an alternative upper erase unit. No board boot, network,
timing, code size, physical wear measurement or hardware qualification.

## What survives

Both copies contain exactly the same 4096 bytes after replay and before
retirement. The first bytes remain 00 52 43 31, including on release
and reset. See the [progress discriminator](progress.md) for the bit argument.
The illustrative trailer is fixed width, big endian after RC1.

| Field | Bytes |
|---|---:|
| Merged RC1 including header, padded with FF | 3978 |
| TAG1, externally expected installation identity, transaction serial | 4 + 16 + 8 |
| Explicit local or managed, epoch, revision, SHA-256 of public ticket | 1 + 16 + 8 + 32 |
| Private SHA-256 over all preceding bytes, final zero marker | 32 + 1 |

The [compact association](compact-association.md) requires a revised STATUS.
Hash the 190-byte [proposal](../../M3E-protocol.md) common fields without
kind or key and complete OFFER suffix, including challenge. On a fresh,
nonce-bound STATUS under current enrollment, compare epoch, revision and
ticket hash against exactly one retained authorization for this device and
target. Missing, duplicate or mismatched history means unknown. Retain
history and attempted high water across publication and pairing changes.
A lost RESULT need not lose association. The tests vary revision with
identical merged bytes and distinguish different challenges for one revision.
The model assumes canonical validated tickets, authorization, nonce checks,
RC1 validation, protected-field merge, exclusive OM access and successful
confirmation upstream. It models storage and matching only. Do not export
the private hash or scratch contents. Neither digest authenticates data.

Pairing commits an externally issued fresh nonzero epoch with the binding.
Require agreement on both ends before queries. Local edits retain the epoch
and clear association even for identical RC1. Release removes binding but
keeps login and forwarding. Reset uses the synthetic empty defaults record.
Both clear epoch and association while preserving serial progression.
Binding replacement needs a fresh epoch. A missing tag cannot prove an edit.
Use an independent installation identity scoped to device, compatible
machine/profile and provisioning lifetime, available even with blank home.
The model supplies it as input. It cannot detect restored snapshots or
establish a trustworthy identity source on today's boards.

## Cut boundary

Start only with a verified tagged home and qualified exclusive scratch.
Program and read back the redo body and digest before writing its marker.
Until commit the old home wins. A valid commit selects the successor,
including while home is erased. Require adjacent serials when both differ
and validate. Copy back, verify every byte, erase and verify scratch, then
allow readers, success or another transaction. Reboot always runs recovery
first. Unknown evidence or failed verification inhibits further operations
pending reconciliation. Never infer failure from a lost reply.

The lifecycle test cuts at every byte prefix of every write and erase in
pairing, query reservation before and after managed success, two confirmations,
identical local save, release and reset. Compare complete selected bytes and
clean state after replay. Other checks recut recovery, omit each write,
reject foreign valid records and stale redo, and serialize reset behind
recovery. The test uses the earlier Journal recovery and Write semantics.
A partially erased committed redo must match the corresponding home suffix.
A torn prepare can also be partially erased again. These classifications
assume stable reads, independent sectors, ordered byte-prefix faults, no
unrelated writes, latent corruption or collisions. Real erase/program faults
can violate these assumptions. A damaged marker can resemble an unfinished
prepare. The prefix checks cannot establish provenance or first-use safety.

## Cost and choices for M3ED

* **Capacity.** Check final merged length before apply and for every local
  save. The measured 3851 B dense merge leaves 127 B here. Tests exercise
  lengths with opaque CRC-valid bodies, including 3978 accepted and 3979
  and 4096 refused. A 4096 B public transfer limit cannot guarantee a fit.
  Existing larger homes require a separate migration decision. A full ticket
  with epoch and revision reused would cost another 134 B, leaving 3844 B,
  seven short of that fixture even before page alignment.
* **Freshness.** Every transaction advances the positive uint64 serial.
  Before first QUERY after losing volatile state, commit and verify an
  otherwise identical successor. Use that serial and a positive volatile
  uint64 counter as the 16-byte challenge. A cut before verified cleanup
  sends nothing. A cut after send leaves the reservation durable even when
  every trial failed. Skip unused generations. A changed startup requires
  another reservation. Refuse wrap, discard volatile authority on uncertainty,
  and require intervention before serial exhaustion blocks all writes.
  Loader boot counts cannot substitute for this state.
* **Wear.** Two offline boots, then ten querying boots with twenty queries
  and zero saves cost ten erases **per sector**. A successful save adds
  another erase to each. For B reservations and S saves per day, ideal
  endurance E erases per unit gives E/(B+S) days before the first limit
  at equal endurance. Restarts during cleanup, interrupted attempts, other
  users and partial-page restrictions can reduce life. No endurance or
  reset-rate assumption is qualified. Decide if rewriting credentials on
  every active boot is acceptable, or require a separate counter log or
  a qualified entropy source and changed nonreuse contract.
* **512 KiB.** No spare erase unit. Borrowing 0x7e000 requires the entire
  [admission and writer audit](progress.md), including verified completed
  conversion, no UPD1/CNV1 or pending job, blank full scratch on first entry,
  proved upload bounds and independent lifecycle evidence. The qualified
  flag stands for those prerequisites. RTLB or erased bytes alone cannot
  establish them. Bootstrap from bare startup remains unsolved here.
  Without exclusive storage and safe migration, decline activation.
* **2 MiB.** Moving redo alone to 0x100000 avoids progress contention but
  leaves identical home wear and capacity. Require verified nonaliasing
  geometry, board reservation, prior-use and installer audit. For full RC1,
  evaluate [separate payload and alternating descriptors](identity.md),
  potentially with a separate two-sector generation log. That adds recovery
  ordering, reclamation and migration work outside these tests. Decide
  whether to accept divergent layouts for the same external semantics.

Keep Mick's compatible rescue policy. All readers including serial rescue
must recover before consuming startup or handling boot-button, CLI or
runtime reset. Preserve loader and serial access. Forced unaware serial
images during pending work are outside the guarantee and the loader cannot
enforce this. Drain and verify both sectors, check compatibility, retire
pairing and ensure no stale replay before planned incompatible downgrade.
Requalify before re-entry. Unaware saves can erase all freshness evidence.
Raw restores, loader self-update and arbitrary legacy writers remain outside
the model. The [legacy reset counterexample](README.md) still applies.
