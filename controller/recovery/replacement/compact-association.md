# Progress-sector follow-up • Compact STATUS option

Alternative to the [full ticket estimate](progress.md) for review. Requires
a change to 970c199f. Neither format is implemented by the cut model.

| Per 4096 B sector, in both home and packed redo | Bytes |
|---|---:|
| Enrollment epoch + revision + SHA-256 of canonical public ticket | 16 + 8 + 32 = 56 |
| Private integrity digest over merged startup and metadata + commit byte | 33 |
| Remaining merged RC1 ceiling including RC1 header | 4007 |
| With one illustrative explicit state byte | 4006 |

This saves 134 B against the 190 B ticket at equal overhead. Version,
framing, sequencing, binding, alignment and counter storage may reduce
both limits. The public ticket digest cannot replace private integrity
over locally merged bytes. Keep that private digest off the wire.

* Freeze the canonical versioned ticket encoding on both ends, including
  challenge, enrolled identity, target, revision and full offer parameters.
  Exclude the credential and message kind. Save the association only with
  authorized startup, atomically covered by selection and readback.
* Under a revised STATUS, echo a fresh controller nonce and return validated
  state, epoch, revision and ticket digest under current enrollment. Match
  all three fields against the exact authorized ledger record for this
  device by recomputing the digest. Keep full immutable tickets across
  publication replacement and restart. Missing, ambiguous or inconsistent
  history means unknown and reconciliation. A digest cannot recover the
  ticket, prove ledger completeness or authenticate a response.
* A deliberate local save, even of identical bytes, commits explicit local
  state with the association cleared while retaining the paired epoch.
  Release or factory reset retires pairing too. Missing or torn state is
  unknown, never evidence of deliberate local invalidation. Preserve
  historical controller high water independently.
* A fresh STATUS nonce does not ensure nonreuse of switch QUERY challenges.
  Unsuccessful attempts can reboot without any association write. The
  [freshness and wear gap](identity.md) and all loader restrictions remain.
