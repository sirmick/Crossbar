# M3ES follow-up • Identity costs for M3EP at 970c199f

[The cut model](README.md) at 9d4dec4d erases its journal after copying
bare startup home. **Neither tested variant retains the proposed ticket,
enrollment generation or boot counter.** Its five passing tests cannot
establish protocol freshness or durable STATUS after reboot. This is
capacity analysis only, with no selected layout.

## What must survive

* Keep the provisioned 16-byte enrollment epoch with the local binding,
  including before the first managed save and after a local edit. Changing
  binding, release and factory reset must atomically retire the old pairing.
  After interrupted pairing reconcile both ends before enabling. Erasing
  an epoch cannot ensure nonreuse. Require a trustworthy fresh issuance
  source across restores, downgrade and re-enrollment, or inhibit activation.
  Legacy bindings alone cannot supply this. Controller per-MAC attempted
  high water must survive rotation independently.
* Persist the exact authorized ticket with the merged image. Read back both
  after selection. Two revisions can deliver identical bytes and two merges
  can share the same public digest. A local save must atomically clear the
  association even if bytes happen to match. Distinguish explicit local
  state from missing or torn evidence. Preserve offline forwarding with
  verified ownership, report unknown on unprovable association and require
  reconciliation. Never reconstruct success from a grant or expose a hash
  over private startup. A ticket hash alone cannot echo the ticket after
  reboot without a protocol change.
* Boot freshness is independent of the last success. A cut after QUERY
  but before any save must still consume that challenge. The one-attempt
  arm and outstanding tickets remain volatile.

## Illustrative byte budgets

Counting magic and version, common fields without kind and key take
4 + 1 + 1 + 6 + 6 + 16 + 16 = 50 B. OFFER suffix takes
32 + 32 + 32 + 8 + 2 + 32 + 2 = 140 B. The 190 B ticket already contains
epoch, challenge and revision. Reuse the epoch field in a local-only record
with an explicit state discriminator. Separately encoding epoch costs at
least another 16 B. Exclude keys from the ticket.

* If both home and packed redo reserve a trailer for ticket and a 33 B
  integrity/commit tag, at most **3873 B** remain per merged RC1 before
  state, framing, counter or alignment costs. Cover ticket, state and
  merged bytes together. This changes home semantics. Legacy saves erase
  the trailer. Budget against final merged size before trial.
* With full-size RC1, a possible accounting is home plus redo payload
  plus two alternating metadata sectors (three extra sectors). Keep the
  current descriptor valid while preparing the next with ticket, generation,
  private image digest, integrity and commit state. After commit, recover
  from redo until home verifies, then retain the new descriptor across
  cleanup. Selection needs explicit ordering, safe retirement, interrupted
  reuse handling and migration. The tested journal's cleanup would destroy
  that evidence. A shared append log might reduce space but needs safe
  reclamation. Neither arrangement protects against an unaware reset or
  old writer. Even identical-byte rewrites can leave false associations.
* The 512 KiB profile has no dedicated spare sector. Three would consume
  most of the four-sector loader stage even before freshness storage,
  inheriting every conflict in the review. On verified 2 MiB boards the
  upper range could fit additional sectors subject to the same reservation
  and installer audit. Neither geometry solves rollback of an old snapshot.

## Challenge lifetime and wear

For example split 16 B into a durable 64-bit generation and a 64-bit
in-memory QUERY counter. Reserve and verify a fresh generation before
the first query of each boot that needs one, including after any reset
of volatile counter state. Skip unused reservations on cuts. Never send
before verification, reuse on uncertain recovery, or wrap either field.
An offline boot that never queries can avoid this write. Loader boot
marks can be cleared on successful uptime or install and cannot serve
as a monotonic source.

An illustrative 32 B append record allows at most 128 reservations per
4 KiB erase unit without headers or page restrictions. With two dedicated
alternating sectors, ideal steady state is one sector erase per 128 active
boots across the pair, versus rewriting a sector each active boot.
Reserve the successor durably before reclaiming the predecessor. Torn
slots, repeated restarts, page program limits and readback faults reduce
capacity. Verify actual endurance and boot rate before estimating life.
Two independent counter sectors plus three extra startup sectors would
exceed even the entire compact loader stage. Sharing metadata couples
wear and reclamation to startup recovery and must preserve increments
through failed trials, release and update. A qualified random source
would trade deterministic nonreuse for collision risk and needs explicit
protocol agreement and entropy evidence. Neither source is established.

Future cut gates should include counter rollover and reclamation, cut
immediately after first send, pairing interrupted on either side, two
tickets for identical startup, a byte-identical local save, lost RESULT,
and reset or downgrade between commit and cleanup. Fail closed on lost
freshness or incompatible identity while retaining local recovery.
