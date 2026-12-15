# M3EV RAM validation experiment

The strict decoder alone fits both compact targets. With debug enabled the
remaining 1,580–1,630 banked bytes are split three ways. Budget the receiver,
digest, transaction and storage work together before adopting the design.

## Contract

`OM_STRICT=1` adds a probe with no caller in firmware. Starting from an
idle OM, fill `om_input` once and call `om_strict_step(total)` once per fresh
scheduler step until it returns zero (reject) or the merged RC1 size including
the eight-byte header (success). One means more work. Keep running and input
immutable and own the engine exclusively throughout. The caller must drain
the job. There is no cancellation or transaction integration. Treat the
stage as sensitive scratch, invalid after rejection or the next start.

- `om.c` directs instance access to a fourth configuration. Key allocation
  can reuse all slots even when running has 64 unrelated VLANs. The ordinary
  boot salvage path remains separate. Skips, short reads, controller records
  and secrets fail the strict job. The validator checks the port range before
  formatting a value through the board map.
- `OM_CHECK_CFG` in the six handler files selects staged data during strict
  checks. The agent's controller check reads the real pending candidate, so
  the strict job excludes it. It trusts the already validated running binding.
  Enrollment eligibility and durable versus unsaved local state need a
  decision before integration. Audit new check handlers and protected fields
  as the schema evolves.
- The first save walk compares every public byte and the CRC against the
  input. This rejects normalization, duplicates, explicit defaults and
  noncanonical ordering without another wire buffer. Only then copy the
  running controller object and web password. A second walk measures the
  actual merged size, including shared object headers and default elision.
  Neither walk writes to the flash buffer. CRC validation thus happens
  after bounded parsing. Check target, revision and digest outside this API.
- Shared OM cursors keep code size down but require serialization. A future
  caller must arbitrate CLI, save, configuration jobs and rollback, clear
  sensitive scratch on disposal and measure worst-case step time and stack.
  In particular a full replacement may reuse slots with different keys.
  Review VLAN apply and undo ordering before any promotion to a transaction.

## Reproduction from the repository root

```sh
make -j4 -C controller all test-import test-compile
make -j4 -C test -f om_strict.mk strict
make -j4 -C test build/test_om_codec.ok build/nohelp/test_om.ok
make -j4 -C test BUILDDIR=build/local-strict CC='gcc -DOM_STRICT=1' build/local-strict/test_om.ok
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    for dbg in 1 0; do
        make -j4 MACHINE="$m" LAYOUT=compact OM_DBG="$dbg" OM_STRICT=1 || exit 1
    done
done
```

Host ASan/UBSan passed 108 synthetic vectors per board plus two with a
100-byte synthetic ceiling (exact fit and one byte over). The harness uses
the generated configuration schema, real public check handlers, board
port maps and Python codec. Other callbacks abort. It checks running,
candidate, rollback and the shared CRC on every step, pending state and
skip count at completion. Dense public → merged bytes were 3783 → 3851
on KeepLink and 3267 → 3335 on SWGT024. The generator bounds the current
schema at 3881 bytes. Local OM passed 1306 checks with the probe off and
on, 1277 without help, and 94 codec checks. Import and compiler suites passed.

Patched SDCC compact builds with help and cross-bank checks passed.
Free bytes from banks.txt, XDATA and internal stack capacity from the
application .mem, relative to [the baseline](../controller/M3E.md).

| Board | OM_DBG | B1 free | B2 free | B3 free | XDATA used | Stack capacity |
|---|---:|---:|---:|---:|---:|---:|
| KeepLink RTL8373 | 1 | 538 | 537 | 555 | 31721 | 151 |
| SWGT024 RTL8372 | 1 | 519 | 535 | 526 | 31721 | 151 |
| KeepLink RTL8373 | 0 | 1761 | 1825 | 1799 | 31690 | 152 |
| SWGT024 RTL8372 | 0 | 1754 | 1780 | 1801 | 31690 | 152 |

All four add 1493 banked bytes and 6536 XDATA bytes (4096 input,
2432 stage, 8 state). With debug enabled XINIT ends at 0x3b18 and
17398 XDATA bytes remain before the fixed crash record. These are link
measurements. No rtlsim timing, stack paint, transport, hardware, live
apply, persistence or power-cut qualification is included.
