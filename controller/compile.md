# Compile a managed snapshot

Run from the repository root. Choose the exact machine from the switch inventory.

```sh
make -C controller
controller/build/rtlpg-compile KEEPLINK_KP_9000_9XHPML_V1_2 config.om config.bin
```

The other supported machine is `SWGT024_V2_0_UNMANAGED`. The output is a
little-endian RC1 stream including its eight-byte header, at most 4096 bytes.
RC1 carries no target identity, revision or authentication. Keep those checks
outside this tool. A successful compile says nothing about reachability after
applying the settings. The tool does no networking or flash operations.

Use a trusted directory and a single writer. The compiler writes a private
temporary file alongside the destination, syncs and closes it, then renames
it over the destination. A reported failure leaves the previous file intact.
A crash can leave a temporary file. Directory durability across power loss is
outside this compilation step. Check exit status before using the output.

## Accepted input

Supply the [importer's](import.md) newline-terminated declarations, one
`set path value` or `del vlan.N` per line. LF and CRLF work. The limits are
1024 lines and 132 bytes per line excluding line endings. Empty strings keep
the space after the field. Spaces inside a port name are literal. Trailing
spaces in nonempty values are rejected because the Python reference strips
them. Duplicate fields, delete/set conflicts, comments, blank lines, implicit
sets, controller paths, secrets, state and actions are rejected. The compiler
expects canonical decimals and signed HH:MM timezone offsets.

Final-state checks follow the firmware's om_check functions. Nonzero PVIDs
and management VLANs must exist. Tagged ports must be members. The firmware
allows a port to have a PVID without egress membership in that VLAN. Active
LAGs cannot overlap and each group's ports must share a PVID. The compiler
also checks speed, duplex, bandwidth, storm limits, STP, mirror and name/MAC
constraints. The Python encoder alone does not enforce these checks.

## Build and verification

Python runs only during generation and tests. The generator imports the
reference schema and board readers, excludes private fields and emits the
instance order, wire IDs, field types, masks and defaults. Expanding the
fixed instances costs some read-only space and avoids a runtime path grammar.
VLAN keys remain dynamic. Review the C validation rules whenever firmware
checks or schema types change.

```sh
make -C controller test-compile
STAGING_DIR=/home/mick/src/openwrt/staging_dir make -C controller test-compile-mips
```

Both suites compare whole binaries with rtlpg_client.txt2bin on both boards,
including defaults, all public fields, dense VLAN tables, keyed removals and
reordered declarations. They also exercise a native importer snapshot,
malformed input, protected fields and short writes. The MIPS target uses
qemu-mips with the OpenWrt 24Kc musl toolchain and keeps the native binary.

For an independent compatibility check, pass compact boot images to the
simulator test in KeepLink, SWGT024 order. It seeds a temporary simulated
flash file with the compiled RC1 sector, checks each field on the console,
changes the hostname and compares the firmware save with a fresh compile.
It does not flash hardware or activate a managed overlay.

```sh
python3 -B controller/compile_sim_test.py "$keep_boot" "$swgt_boot"
```
