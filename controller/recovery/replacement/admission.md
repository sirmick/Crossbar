# M3EDQ • Conditional startup recovery

The [host model](admission.py) can preserve startup **only under an
independently trusted lifecycle**. Neither profile is qualified for use.
The original [Journal](journal.py) assumes reserved media and clears
uncommitted residue. Use the admission wrapper before any such write.

Run from the repository root with Python 3.8+ and a host C preprocessor.

```sh
cd controller/recovery/replacement
python3 -B -W ignore::ResourceWarning test_admission.py -v
python3 -B -W ignore::ResourceWarning test_journal.py -v
```

Nine admission tests and six existing journal tests passed. Admission
checks every first byte-prefix cut (65,560 per board) and samples recuts during recovery,
including inside a digest during cleanup. It checks the entire padded
startup for local and confirmed managed edits, release and reset. It also
omits each write, tests readback failure and checks refusals before the
first write is yielded. The original suite sweeps every byte prefix at
its own experimental addresses. All bytes are synthetic and in memory.

## Premises supplied by the caller

Both compact profiles require independently verified capacity, addressing
without aliasing, isolated 4096 B erase units and home at 0x7f000.

| Profile | Temporary sector | Additional proof |
|---|---|---|
| SWGT024 RTL8372, 512 KiB | 0x7e000 | Completed loader conversion and exclusive retirement of progress use. RTLB alone is insufficient. |
| KeepLink RTL8373, 2 MiB | 0x100000 | Audited reservation across all writers and installers, with prior uses reconciled. |

Require trusted installation and migration, matching schema and loader,
compatible serial rescue, stable reads and exclusive control before any
startup reader or competing writer. No copy, conversion, upload, loader
job, reset or conflicting edit may intervene. Hold these premises through
verification. Stop on I/O uncertainty and requalify independently. See
[the progress audit](progress.md) for the boot ordering hazards.

First use accepts only a valid canonical padded home and **all** scratch
bytes erased. This check emits no writes. Establish exclusive lifecycle
control across resets before admitting a save. The model supplies that
fact externally as `trusted`. It never infers it from a clean inspection.
Unknown history, including after a raw restore or incompatible image,
blocks recovery and saves. Drain and verify clean before planned handoff.

## Classification under those premises

| Observation | Action |
|---|---|
| UPD1 or CNV1 in scratch | Stop for legacy handling. Never erase progress here. |
| Blank scratch, valid home | Use home. No normal boot writes. |
| Uncommitted preparation or interrupted discard, valid home | Keep home and finish erasing scratch. |
| Zero marker, matching SHA-256 and canonical RC1 | Use redo even with torn home. Copy back if different, verify, then retire. |
| Prefix erase of the packed verified home copy | Keep home and finish retirement. |
| Missing proof, failed validation or unexplained state | Preserve evidence. No automatic defaults or new save. |

The 4063 B body includes the RC1 header and FF padding. SHA-256 covers
the body. The final zero byte follows verified preparation. A cut after
the byte lands can select the new startup even before acknowledgement.
Only verified cleanup completes the save. A lost result remains uncertain.

For an uncommitted prefix write followed by prefix erases, every byte
between the first and last non-FF byte survived programming. Check all
magic bytes in that interval, including interior FF. A surviving length
high byte bounds the possible record end even if the low byte was erased.
Reject lengths outside the packed body, lengths too short for mandatory
keyed resets and non-FF padding beyond every possible end. When both
length bytes survive and programming demonstrably reached the declared
end, restore only the known magic in RAM and check CRC, canonical encoding
and any visible digest prefix. The tests cover each cut through the new
fixture and each header erase prefix, including cuts before the digest.

These are necessary checks. They do not search for a valid completion
of partial records or infer erased variable bytes. Trailing FF alone
cannot prove programming reached the end. If cleanup erased the length,
fragment contents may be unverifiable. Only trusted lifecycle evidence
permits discarding such fragments with a verified home.

The distinction between interrupted discard and foreign residue depends
on history. A second erase can remove the whole header and leave only
digest fragments. Even perfect committed bytes beside factory home could
mean enrollment over defaults (outside this edit model) or an unaware reset over stale
ownership. Trusting the latter would restore old credentials. The two
sectors cannot prove intent, device identity, authorization or freshness.
No extra flags, counters, epochs or transaction history are stored.

Ordinary edits preserve the fixture's web password and all controller
fields. Managed saves also require an existing peer and passkey plus
explicit authorization and confirmation. Caller evidence stands in for
eligibility, path, trial, validation of the public input and final merge.
Check merged size before trial. Release removes only controller fields.
Reset uses empty synthetic defaults. Both require explicit local action
after recovery. Keep scratch as private as home until verified erased.

The model assumes byte-prefix operations and negligible digest collisions.
It does not qualify arbitrary bit tears, independent corruption, physical
NOR behavior, firmware timing or rescue enforcement. Next establish how
to enforce exclusive lifecycle and compatible rescue across every writer
on each board. Until then refuse managed persistence.
