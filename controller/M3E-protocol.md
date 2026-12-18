# One operator action, one deployment

For the operator-controlled profile see [managed Apply](managed.md).
The following describes the original simulation contract. No change to the public M1, M2 or M3D wire
formats is implied. A publication is inert until the operator explicitly
chooses Apply for an online, locally opted-in switch.

1. Pin one eligible enrollment, transport and immutable published target.
   Keep the current desired snapshot, the last confirmed snapshot and one
   current outcome. Reject conflicting requests. Use a bounded live attempt
   identifier for response correlation. An interrupted controller process
   cannot resume an attempt. Treat missing evidence as an unknown outcome
   after restart. A durable attempt record is optional.
2. Transfer at most 4096 bytes via native L2 blocks or standard TFTP over IP.
   Check the offered machine, compatible build and profile, exact length,
   SHA-256 and RC1. Reject noncanonical or protected records. Preflight the
   full merge with local credentials and controller binding. Never overwrite
   pending local edits. One active owner controls OM scratch and the trial.
3. Apply in RAM with a 60-second rollback deadline. Confirm only after a
   fresh response on the selected path for this attempt after apply. A prior
   heartbeat cannot confirm. Ethernet confirms L2 connectivity only. Keep
   the management VLAN and CPU path reachable. For routed mode require
   working IP. No silent transport fallback or local confirmation of a
   managed trial.
4. Before confirmation, timeout, invalidation or apply failure triggers
   undo. Report a failed undo as a fault and inhibit further changes pending
   recovery. Keep the rollback copy until the operation settles. Preserve
   ordinary local CLI access and recovery.
5. In the opt-in save simulation, run the existing OM save once after
   confirmation. Write records first and the RC1 header last. Verify
   length and CRC by readback. Never save a failed or unconfirmed trial.
   Report durable success only on that evidence. A lost result or ambiguous
   write leaves the outcome unknown. Inspect actual startup before retry.
   A successful RAM trial alone never establishes persisted state.

Bound retransmissions inside the current attempt. Never automatically
start another trial. Failed, expired and uncertain outcomes require operator
action. No revision history ledger, background reconciliation or counter
writes on boot. These choices give up automatic resolution after a lost
reply. Plaintext and unkeyed digests do not prevent forgery or replay.
Keep all tests isolated and reserve authenticated delivery for M4.

Test idle publication, duplicate Apply, conflicting snapshots, exact block
multiples, local edits, controller restart, lost confirmation, late or lost
result, failed undo, switch reboot and reconnect. Verify none starts an
unrequested deployment. Run network cases only in fresh test namespaces.

## M3EL native Ethernet receipt experiment

Use [l2_config.h](../shared/l2_config.h) on the existing management VLAN
with explicit opt-in at both ends. Send one query after a recent enrolled
M1 check-in. Pin one publication, interface, peer, target and sequence for
at most 15 seconds. Serve blocks only while binding, publication and
liveness remain current. Allow the next block or a bounded repeat of
the last. Start at zero and finish by offered length. Check the same
SHA-256 and strict RC1 in RAM. No activation, boot writes or deployment.
No IP addresses required for transport. This is an isolated lab experiment
with plaintext enrollment and no protection against impersonation.

## Full snapshot trials

Strict RC1 validation constructs a complete configuration from schema
defaults and public records. Omitted public fields revert to defaults.
The switch restores the local controller binding and web password, checks
the merged size and rejects an identical configuration. Trials preserve
the switch MAC. Both network profiles also pin the management VLAN.
Routed trials pin the IP mode and configured address because confirmation
must arrive on the original endpoint. Moving that endpoint needs a separate
confirmation design. Ethernet confirmation alone cannot prove IP access.

The receiver compares at most one 512-byte chunk per tick until it finds
a change. It claims the existing cfg job before queuing stage to candidate,
running to rollback and candidate to running. A rejection or cancellation
before the claim leaves all three copies intact. The job drains these
copies in chunks before it walks the changed instances. No new config
buffer, journal or transport message is required.

## M3EX • One trial over the virtual Ethernet bridge

Simulation only. Keep existing binaries and receipt profiles unchanged.
One fresh daemon and switch instance per case. Use the M3EL metadata and
GET/DATA exchange. A test-only controller binary build/rtlpgd-ram takes
the M3EL arguments and accepts one line on stdin, `apply 1`, after an
eligible M1 heartbeat and explicit publication of revision 1. Pin that
publication and call apply_start. Emit `armed 1` on stdout after success.
The harness locally opts the simulator in by writing sim_job 6 only then.
The one-use attempt ID and first QUERY sequence are both 1. A subsequent
attempt needs a new fixture. No automatic trigger or retry across reboot.

Build RX=l2ram with DIGEST=1 OM_STRICT=1 OM_DBG=0 OM_HELP=0 LAYOUT=compact.
Use version suffix -l2ram and application filename suffix -rx-l2ram.bin.
Verify the merged snapshot retains the synthetic M1 binding.
A newly applied binding is unsaved in this fixture. Establish eligibility without weakening rejection
of unrelated edits. Keep all trials volatile and block local confirmation.
Use job 2 for busy, 7 for the confirmation window, 9 for confirmed RAM,
10 for rejection or rollback and 11 for failed undo. Never consume job 8
as confirmation in this profile.

After the OM apply succeeds, send a unicast rc_l2_get-sized message
(kind 10 APPLIED, block 0), carrying the switch MAC, sequence and offered
revision from GET, zero key and reserved bytes. The daemon must verify the
enrolled peer and active attempt, published snapshot, path and deadline.
Only a fresh matching apply_response permits the reverse frame (kind 11
CONFIRM, otherwise identical). Require a matching response before the
60-second firmware deadline. Duplicate or stale messages cannot restart
a trial. The harness observes settlement independently. The controller
cannot infer settlement or persistence from sending confirmation.
No saved settings, no new credentials and no production wire commitment.
