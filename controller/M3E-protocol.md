# One operator action, one deployment

This is a simulation contract. No change to the public M1, M2 or M3D wire
formats is implied. A publication is inert until the operator explicitly
chooses Apply for an online, locally opted-in switch.

1. Pin one eligible enrollment, transport and immutable published target.
   Keep the current desired snapshot, the last confirmed snapshot and one
   current outcome. Reject conflicting requests. Use a bounded live attempt
   identifier for response correlation. An interrupted controller process
   cannot resume an attempt. Preserve uncertainty across restart.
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
5. Initially simulate save outcomes. Once shared safe save is qualified,
   save the merged startup once after confirmation and verify readback.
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
