# M3EDS • Isolated packed redo cost

At fd603253 the cooperative sequencer alone costs **293 banked bytes**.
Neither routed RAM trial has that much free in total. Both Ethernet
trials would need different placement even before adding any callers.
Keep managed saves disabled. This probe cannot establish eligibility.

## Reproduce from the root

Use the project's patched SDCC 4.6.0 #16555 (patch checksum 1397895099).
Set SDCC to its absolute executable path when using a shared toolchain.
Both compact targets use the same mcs51 flags for these board-independent
sources. No firmware build or link.

```sh
(
  set -eu
  cost=controller/recovery/replacement/cost
  python3 -B -W ignore::ResourceWarning "$cost/test_redo.py" -v
  d=$(mktemp -d)
  trap 'rm -f "$d"/*.asm "$d"/*.lst "$d"/*.rel "$d"/*.sym && rmdir "$d"' EXIT
  for src in "$cost/redo" crypto/digest; do
    "${SDCC:-toolchain/sdcc-1397895099/bin/sdcc}" -mmcs51 -I. --Werror \
      --codeseg BANKED --constseg BANKED -c "$src.c" -o "$d/${src##*/}.rel"
  done
  grep '^A ' "$d"/*.rel | grep -v 'size 0 '
)
```

All three host tests passed. The warning filter covers existing schema reads.
The .rel sizes are hexadecimal. Counts below are decimal bytes excluding
the shared register bank 0 declaration.

| Object | BANKED | Direct | Overlay | Bit | XDATA |
|---|---:|---:|---:|---:|---:|
| redo | 293 (0x125) | 1 | 0 | 0 | 3 |
| digest already in trials | 2811 (0xafb) | 3 | 5 | 0 | 149 |

The parameter byte charges direct RAM. Offset and phase occupy XDATA.
The caller lends one exclusive writable 4096 B XDATA sector, with a
validated 8–4063 B merged RC1 and FF padding already supplied. Reuse its
tail for the digest and marker, restoring FF before copying home.
No second snapshot. Serialize access to the shared digest through completion.

[Compact measurements](../../../M3E.md) at 375ad800, help and debug off.
Subtract only redo from the sum of bank margins. Last column uses the
separate M3EZ combined prototypes, which have no placement guarantee here.

| Board | Trial | Free B1/B2/B3 | Remaining total | M3EZ remaining total |
|---|---|---|---:|---:|
| KeepLink RTL8373 | routed | 6/74/72 | -141 | 198 |
| SWGT024 RTL8372 | routed | 14/42/52 | -185 | 154 |
| KeepLink RTL8373 | Ethernet | 286/206/237 | 436 | 759 |
| SWGT024 RTL8372 | Ethernet | 224/268/193 | 392 | 715 |

With no other changes, routed and Ethernet project to 88/8/3 and
90/8/3 direct/overlay/bit bytes against 90/8/3. XDATA would reach
32177 and 32173 B with reuse, or 36273 and 36269 B with a new buffer.
Both totals are below the fixed 0xbf00 workspace boundary. Contiguity,
buffer lifetime, stack depth, bank placement and timing require integration
measurements. Preserve common space for recovery.

## Scope and failure boundary

The host alone maps requests to two synthetic sectors. Home is 0x7f000.
SWGT024 512 KiB assumes proven completed loader conversion and exclusive
0x7e000 ownership. KeepLink 2 MiB assumes audited reservation at 0x100000.
Both assume verified geometry, valid home, compatible rescue, exclusive
writers and confirmed authorization. The qualification byte represents
all premises together. Refuse on any unknown before trial. Never infer
ownership from blank bytes or a loader signature.

One step advances eight SHA rounds or consumes one mock completion.
An uninterrupted save takes 512 hash steps, eight 64-request scans
(including two program passes), two erase requests and one marker program.
WAIT holds position. The mock limits transfers to 64 B, programs just
63 B in the final staging block, and programs zero separately after full
comparison. It compares again after commit, checks home erase, verifies
all home bytes before retirement and checks scratch erase. Any reported
error latches FAULT, requiring external reconciliation. No automatic retry.
A caller must supply timeouts for a stuck device.

Tests check every request boundary against journal.py startup selection,
independent hashlib bytes, synthetic replacement, release, reset and a
4063 B capacity pattern without schema semantics. They exercise waits,
bad lengths, denied qualification, dirty last byte and errors in each
I/O phase. The Python oracle inspects RAM only. No cut sweep inside a
request, hardware, network, persistent writes or ordinary boot activity.

Excluded costs include admission and bootstrap, RC1 validation, merge and
padding, caller dispatch, locking, recovery classification and replay,
compatible rescue enforcement, actual I/O (addresses, page splitting,
polling, timeouts, readback buffers and comparisons), scheduling and
result reporting. No transaction history or durable proof of success
after a lost reply. Next budget those functions before selecting features.

## Additional placement and lost completion checks

The integration check repeated the object build above and copied the
original .rel and .asm inputs for each 8526b5a0 compact RAM trial to
temporary directories. Append redo.rel before the -- separator on each
tools/place_banks.py invocation. Preserve input order and relative paths.
The existing placer fits the object in Ethernet bank 3 on KeepLink
(155/148/133 free) and bank 2 on SWGT024 (148/109/135 free). Neither
routed profile fits. This is placement only. There is no caller, link,
boot recovery or driver cost in these results.

The lost-completion test programs the final zero marker, then reports
ERROR instead of success. The sequencer latches FAULT and refuses another
save. Home still contains the old record. The independent Python oracle
selects the committed new record and completes verified recovery on both
synthetic sizes. The C probe itself does not implement recovery. Ordinary
identical saves still erase home in the sequencer. Account for that wear
or skip identical writes after verified comparison in a future design.
