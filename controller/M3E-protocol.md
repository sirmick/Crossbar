# M3EP • Delivery and startup transaction proposal

Review draft against 3ab3698d. No wire assignments or implementation.
For both compact KeepLink RTL8373 and SWGT024 RTL8372, propose an explicit
local, volatile **one attempt** arm and a separate controller enable.
An operator can inspect the offered target before arming. Consume the arm
when accepting that offer, clear on cancel, reboot or ownership change.
Ordinary enrollment, heartbeat and [M3D](M3D.md) delivery confer no arm.
Losing connectivity after durable success leaves startup and forwarding
alone indefinitely. Preserve local management and recovery throughout.

## Proposed exchange

Keep [M1/M2](../shared/controller.h) and [M3D](../shared/revision.h)
byte compatible. Use a separate discriminator (proposed magic RCMT,
version 1) on unicast EtherType 0x88b5 and UDP 49269 to 49268, reversed
for replies. Dispatch by transport, magic, version, kind and exact size
before legacy parsing. Ignore unknown versions, broadcasts, reflections,
wrong direction, malformed lengths and unsolicited replies. Never fall
back to an older activation protocol.

* Use fixed byte arrays and unsigned big-endian integers, no struct casts.
  Proposed common fields are magic[4], version and kind (one byte each),
  mode[1], switch MAC[6], controller ID[6], key[32], epoch[16] and
  switch challenge[16]. Requests carry the existing enrollment key,
  replies zero it. Use the enrolled controller MAC for L2, stable ID for
  adopted UDP and zero ID plus pinned configured endpoint for static UDP.
  Epoch is a nonsecret unique enrollment generation provisioned at explicit
  enable on both ends. Legacy bindings require this additional pairing.
* QUERY adds machine[32], build[32] per M3D, schema/profile fingerprint[32]
  and current durable revision[8], zero if none. Require a common generated
  fingerprint covering board, codec, schema and feature options. Extend
  publication metadata and publisher eligibility for these fields, epoch
  and L2 enrollment before rollout. A version string alone is insufficient.
  OFFER echoes the target, substitutes published revision and appends bare
  length[2], SHA-256[32] and TFTP port[2] (zero on Ethernet).
* The common identity fields excluding key and kind plus the complete
  OFFER suffix form the transaction ticket. Carry it in every subsequent
  request and reply. Match against the single outstanding phase, endpoint,
  generation and immutable bytes. A new QUERY uses a fresh challenge.
  Require nonreuse across boot, e.g. a durable switch boot generation
  and per-boot counter with wrap refusal. This needs storage review.
  A restarting sequence, uptime or controller-generated ID alone permits
  replay of an entire old conversation. Disable activation if uniqueness
  cannot be established.
* Both sides pin management interface, VLAN context and enrolled mode.
  On L2 check actual source and destination MACs against the binding.
  No IP, gateway, ARP, DHCP or TFTP required. On UDP check interface,
  valid unicast addresses and ports, controller endpoint and most recent
  eligible client IP per M3D. Require a successful REGISTER or HEARTBEAT
  exchange less than 75 s old on that path. Only ordinary liveness renews
  it. Recheck before each send, transfer wake and decision, including
  registry identity, active key, opt-in and current publication. Cancel
  on expiry, replacement, pending registration, revocation or peer change.
  On observing loss, retire the controller ticket permanently. Restored
  eligibility requires a fresh query for activation. Preserve high water and prior
  decisions. A mismatched packet alone cannot retire a valid binding.
  Packets already sent remain subject to switch deadlines and local checks.
  Rate-limit separately from heartbeat. One active ticket per device.
  Reject competing queries while busy. Duplicates retain original deadlines.

The switch pulls one immutable bare RC1, at most 4096 bytes including
header, into RAM. Start a fixed 15 s transfer window with the offer.
Queries and retries cannot extend it. Check lengths before arithmetic.

| Path | Data exchange |
|---|---|
| Ethernet | GET adds a zero-based block[1]. DATA echoes it and exactly min(512, length − 512 × block) bytes. Accept only block 0 through 7 with offset below length. Request one at a time. The next GET implicitly acknowledges the last. Permit a repeat of the last GET or its immediate successor, starting at zero. Ignore stale DATA. Finish by length, including a full last block. |
| UDP | Use M3D's bounded read-only service. RRQ config.bin in octet mode to offered port, pin server TID on valid DATA 1 from that IP, keep client TID fixed. ACK sequential 512-byte blocks, re-ACK duplicates without appending, require short terminator including empty block 9 for 4096 bytes. Dally for lost final ACK. Reject errors, options, wrong TID and overflow. |

No GET or TFTP ACK implies validation. Reject truncation, digest mismatch,
wrong target, noncanonical or empty configuration, CRC errors, unknown,
protected or skipped fields. Require strict cross-field checks and final
size after merging locally owned fields and credentials. Preserve a
known-good rollback source. Require clean OM state and exclusive access
through resolution, including HTTP, CLI, save, reset and upgrade arbitration.
Decline on insufficient resources. Keep callbacks bounded and defer hash,
decode, apply and undo to cooperative steps.

## Decision order and loss

1. **READY → GRANT.** After validation the switch requests activation
   for this ticket. Serialize against publication and registry changes.
   Under the same writer exclusion, compare the positive uint64 revision
   against the maximum attempted and known durable revisions for this MAC.
   Require strictly higher, with no wrap, even across enrollment rotation.
   Persist the new high water and exact granted ticket before sending.
   A dropped READY costs no attempt. A dropped GRANT consumes one.
   Retransmit the same decision only for this live ticket in this phase.
   Daemon restart drops live tickets. Never reconstruct a grant from disk.
2. **Trial.** Accept GRANT once while waiting, with local binding and
   preflight still valid. Start an absolute 30 s undo timer before touching
   hardware. Retain prior running settings and startup. Recheck effective
   hardware state after apply. On failure, cancellation or timeout undo
   and verify. A failed undo enters local recovery with saves and new
   trials inhibited. Never claim forwarding was restored without evidence.
3. **APPLIED → CONFIRM.** Only after successful apply send APPLIED from
   the trial management path. The controller must still hold that live
   grant. Persist authorization before replying. Only receipt of matching
   CONFIRM through the required path before timeout authorizes one save.
   A lost APPLIED or CONFIRM allows bounded repeats with the same decision.
   Neither a heartbeat, local save, loader uptime nor elapsed time confirms.
   Routed mode requires bidirectional UDP on the pinned route endpoints.
   If an IP or VLAN transition breaks that path, roll back. No address
   migration in v1. Ethernet mode proves only the management VLAN and CPU
   path. Report IP as untested. Reject L2-only operation where routed proof
   is required. A broken CPU path defeats both transports.
4. **Persistence.** Atomically leave the trial timer state on acceptance
   of CONFIRM. Use a separate bounded storage operation with a watchdog
   and recovery contract from M3ES. Keep the OM lock. Replace startup
   with the validated merge, retain ownership, verify committed selection
   and read back exact merged bytes and associated ticket. The public
   digest covers only the delivered bytes. Never export a digest of local
   secrets. On definite precommit failure with old startup verified, undo.
   Verified undo returns to idle with the old startup identity and the
   failed revision consumed. Failed undo enters local recovery even if
   old startup is intact. On uncertain outcome skip undo, inhibit writes
   and further trials, report unknown
   and require local verification or boot recovery. Blind retry or undo
   can diverge from the selected startup.
5. **RESULT and reconciliation.** RESULT adds one outcome byte (verified,
   rolled back, unknown or fault). Repeat until receipt or retry limit.
   Record before ACK. Deduplicate by ticket, never regress a verified
   decision on late traffic. Lost RESULT leaves the controller uncertain.
   On reconnect solicit fresh STATUS with a separate controller nonce[16]
   echoed with the actual validated startup ticket and health, or explicit
   local, unknown or fault status. Use current enrollment and liveness
   independently of offer expiry. Only exact matching readback evidence
   for an authorized attempt establishes durable success. Keep historical
   success distinct from current boot state. A verified RESULT, including
   a late duplicate, updates only its exact authorized ticket in history.
   Only fresh STATUS updates the last observed startup. An unmatched or
   local startup clears the managed observation. Neither operation lowers
   high water or restores live authority. A local edit invalidates the
   association. If storage cannot retain it, require operator reconciliation.

Use monotonic local timers, expiry before packet dispatch, no clock sync.
Proposed requests at one second intervals, at most five sends per step
or block, subject to enclosing deadlines. Bound READY and RESULT to 5 s
each. Reserve up to 50 s from offer for live controller decisions including
validation (budget 15 s including fetch), READY and trial. Failure to fit
means abort. Stop serving bytes after transfer expiry even during trial.
Never renew deadlines on duplicates. No automatic new trial after failure.
A decision already in flight may still take effect after remote revocation
or restart. Local invalidation closes acceptance immediately before save.
Once saving, serialize changes behind storage resolution. Remote cancellation
cannot recall a delivered authorization.

## Durability and review gates

Keep a private controller ledger separate from replaceable publication,
with enrollment generation, attempted maximum, ticket, decision and last
verified evidence. Retain decisions by full ticket across later grants.
Allow a higher revision while an earlier RESULT remains unresolved.
A newer timeout can leave that earlier startup selected. Reconcile it
against its own authorization. If ledger capacity runs out, refuse grants
before discarding unresolved evidence. The model assumes unbounded history.
Use writer locking, checked file sync, atomic rename and directory sync
as in publication. Fail closed on ambiguous sync, corruption or missing
initialized state. A stale backup can look valid. Require explicit
reconciliation of both ledgers and device startup after restore or
controller replacement, including a trusted upper bound for lost grants.
If unavailable, disable automated grants. An online controller ledger
avoids switch writes per failed trial at the cost of this dependency.

Reboot drops all volatile authority. Boot the last verified committed
startup offline, including after a lost result. A cut before commit must
leave the old startup usable. A cut at commit requires independent selection
of a complete old or new record. Quarantine torn or unprovable ownership
for local recovery. Discovery cannot restore it. Release, reset, downgrade
and re-enrollment must prevent epoch reuse. Disable incompatible profiles
until explicitly paired again. This design assumes storage guarantees
that [the old overlay experiment](recovery/README.md) cannot supply on
compact boards. Resolve them along with boot freshness, bank budget,
scheduler timing and operator policy before implementation. Plaintext
keys and hashes offer no protection from active forgery. Isolated lab only.

## Reproduce

Run `python3 -B controller/transaction/traces.py` from repository root.
The named tests drive synthetic events, dropping, repeating and delaying
messages. They model the Ethernet receiver and common decisions with a
logical clock. UDP staging substitutes the same byte assembler for TFTP.
Session counters represent unique challenges. Saved tickets stand for
verified association with merged startup. Eligibility, status freshness,
target validation, atomic ledger operations and old/new boot selection
are assumptions. No packet codec, network, NOR, hardware, concurrency,
resource measurements or proof of recovery under torn writes is included.
Next inject these traces at the approved controller, OM and storage
boundaries in M3T, including TID loss, local writer contention and power cuts.
