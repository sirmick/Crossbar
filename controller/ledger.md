# M3EC isolated attempt ledger

The Linux module in ledger.c is a synthetic trial of the decision boundary
in [M3E-protocol.md](M3E-protocol.md). It uses the existing SHA-256 for
accidental corruption checks. No authentication or rollback detection.
The file encoding, ticket limit and capacity are experimental.

## Integration contract

* Provision a stable private per-MAC parent on persistent storage across
  enrollment changes. Keep it out of publication replacement and registry
  cleanup. Call ledger_init once with a trusted upper bound on prior
  attempts and known durable revisions. Normal startup only uses ledger_open.
  Missing, invalid, busy or ambiguous state disables service. A restored
  snapshot may look valid. After loss, replacement or restore require
  operator reconciliation of history, device startup and the upper bound
  before enabling grants. There is no automatic reset or repair.
* Hold one handle per switch. The nonblocking directory flock excludes
  other ledger writers. Do not inherit a handle across fork. The caller
  must separately serialize registry and publication checks through each
  decision, recheck eligibility and deadlines before sending and retire
  on expiry, loss or cancellation. Filesystem calls are synchronous.
  Check the return value against LEDGER_OK explicitly. ERROR poisons
  the handle. Suppress replies and close it.
* At eligible QUERY persist the known durable floor at idle. Supply the
  positive revision and canonical public ticket bytes (including epoch)
  on READY and APPLIED. The module compares the entire tuple. Only the
  caller can validate canonicalization, enrollment, freshness, phase,
  target, path and opt-in. Never include keys or merged startup bytes.
  Duplicate grants and authorizations require a matching live decision.
  Restart restores history with no live decision.
* Eligible RESULT adds evidence by exact ticket. Flags accumulate so a
  late fault cannot revoke verified history. Only fresh idle STATUS
  changes the last observed managed revision. Supply NULL for local or
  unknown startup. Unmatched or unauthorized tickets clear the observation.
  The observed revision indexes a unique retained ticket. It is historical
  information and cannot establish present liveness or grant authority.

## Durability tradeoff

A fixed snapshot uses 8,635 bytes including the checksum. Two snapshots
can coexist during replacement. At 32 grants the controller refuses new
grants while continuing to record evidence. This conservative limit avoids
compaction and unbounded lookup. Assess capacity, write cost and latency
before rollout.

Within attempts/ create pending exclusively and sync the directory before
writing next. Sync and close next, rename it over state and sync the
directory before removing pending and syncing again. Restart refuses
either leftover name. A cut can require manual review even if the old
state is intact. If only the final cleanup sync fails, no reply is allowed.
On restart either the marker remains or the new state is already durable.
Assumes trusted local writers, stable paths and storage honoring Linux
flock, atomic rename and file and directory fsync.

## Reproduce from repository root

```sh
make -j4 -C controller -f ledger.mk test-ledger test-ledger-sanitize
make -j4 -C controller -f ledger.mk test-ledger-mips
```

Export STAGING_DIR pointing to OpenWrt staging_dir for QEMU MIPS 24Kc
musl. Tests use temporary directories and GNU linker wrappers for short
write, sync and rename failures. They exercise restart and lock contention,
ticket identity, lost decisions, late evidence, floor and capacity limits,
private file checks and damage. No real power cut, flash, board, network,
daemon or transport integration. Remaining M3EC work includes paired epoch
and ticket encoding, publication and registry exclusion, eligibility and
timers, both delivery paths, reconciliation policy and end-to-end fault tests.
