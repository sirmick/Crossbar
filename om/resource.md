# Shared managed schema

For compact `RX=managed` builds the 8051 and the browser consume the
same uncompressed `/schema.bin`. Other profiles keep the linked C tables
and the embedded JavaScript schema. The generator reads the same Python
declarations and stable registry IDs for both. No RC1 change.

## Layout

The web region starts at 0x28000. The image builder appends schema.bin
as a raw, authenticated HTTP asset alongside the individually gzipped
UI files. The schema address comes from html_data.h. The build checks
the index, size, bounds and every packaged byte. The 512-byte read-only
factory area starts at 0x39dfc, with two padding bytes before the CRC16
at 0x39ffe. The loader, update staging and startup sector at 0x7f000
retain their addresses. The application is still 232 KiB.

The first shared builds use 5,765 bytes for the resource, leaving
758 bytes before factory data. They use 37,560 bytes of XDATA including
the restored editor. Keep the reference uncompressed until a measured
need justifies boot-time decoding.

## OMS1

All multibyte numbers are little endian. Counts and offsets describe the
packed SDCC representation. Change the magic for incompatible formats.
This resource is generated per image and is never accepted as a configuration
upload.

| Order | Encoding |
|---|---|
| Header | ASCII OMS1 then four u16 counts for objects, fields, enums and limits |
| Objects | 5 bytes each. Pattern offset u16, object ID, state flag and field count |
| Fields | 6 bytes each, grouped by object. Name offset u16, field ID, type and flags, element offset and argument |
| Enums | u16 string offsets. Words are NUL separated, followed by a second NUL |
| Limits | Pairs of u32 lower and upper bounds. Signed I16 and timezone limits use a 32768 bias |
| Strings | NUL-terminated names, patterns and enum words. All string offsets are relative to this pool |

Type occupies the low five bits. Bits 5–6 encode hardware applicability
and bit 7 marks derived strings. The argument is type-specific. Action
records use a handler index and a text-argument flag in the offset slot.
Actual function pointers, object handlers, binary defaults and error
messages stay in firmware. The generator pins element offsets and total
resource size against the compiler layout.

The firmware reads a compile-time length into XDATA and verifies the
compiled CRC16 before following offsets. It retries once on mismatch,
then emits a UART warning and waits for interrupts. Double Ctrl-R still
works. It never confirms a broken boot or saves settings from the damaged
schema. The loader has its own application CRC. CRCs detect corruption
and provide no authentication.

The browser fetches the resource before starting the UI. Its bundled
metadata pins the size and CRC and supplies presentation details such
as labels and units. The decoder rebuilds the existing SCHEMA structure.
A mismatch stops UI startup. The Schema page uses local types and labels
even when CLI help is disabled. The serial editor uses bounded completion
steps and leaves history disabled.

## Controller help

After building the [managed images](../controller/managed.md), run
`make -C controller schema-help`. For custom output paths set SCHEMA_HELP
to a space-separated list of generated om/schema-help.json files relative
to controller/. Keep each input beside its schema.bin.

The build validates the schema SHA-256, adds front-panel capabilities
and writes one compressed JSON resource for each machine and build under
`controller/build/schema/MACHINE/BUILD.json.gz`. The sidecar contains
field and object descriptions, applicability, IDs, types, bounds,
enum names, default hints, units, labels and diagnostic messages.
Secret defaults are suppressed. Match machine and build, then compare
the sidecar sha256 with the actual schema bytes before using descriptions.
Dirty builds may reuse a version string. Never use the sidecar as
validation authority. It adds no dependencies to the daemon or firmware.

## Checks

Use the images array from [the build recipe](../controller/managed.md).
Node runs the actual minified decoder against the existing JS generator.
The simulator tests use a temporary chip with no hardware or external NIC.

```bash
set -e
for image in "${images[@]}"; do
    python3 -B test/test_om_resource.py "$image" --ovs ../ovs-rtlpg
done
boot=${images[0]/rtlplayground-v/rtlplayground-boot-v}
sudo -n unshare --net python3 -B controller/snapshot_test.py "$boot"
```

Add `--upgrade-from PATH` to the resource test for a previous compact boot
image of the same board. It stages the new application on the old loader,
checks the new firmware version and verifies that the old loader and startup
sector are byte-identical. Also run the managed network matrix, save and
boot checks, and both resource and cross-bank gates. For classical builds
use the original compact layout and embedded help tests.
