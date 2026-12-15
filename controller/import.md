# Initial saved configuration import

After enrollment, verify the active MAC, apply and save local changes, and
check that no edits remain outstanding. Use a trusted local console or an
existing authenticated session to capture just the reply to `get -s`. Exclude
the command echo and prompt. Keep the capture private. Run as the registry
owner on Linux, substituting the enrolled MAC and registry path.

```
make -C controller
controller/build/rtlpg-import /private/registry 02:ab:cd:00:00:01 < saved.reply
```

The importer requires an existing private registry and device directory, a
private 32-byte lowercase hex passkey and an absent (legacy), `l2`, `static`
or `udp` mode. UDP discovery also requires the persistent controller ID.
The daemon can stay running. Keep registry administration and credential
changes separate from import. The importer trusts the operator to match the
reply to the correct switch. It never contacts the switch.

Supply LF or CRLF lines ending in a newline-terminated `ok` and EOF.
An empty export (including just `ok`) leaves the switch without a snapshot.
Limits are 32 KiB per reply, 1,024 records and 128 bytes per line excluding
line endings. The public field list in `import.c` covers current configuration
fields except controller and secret fields. Update it deliberately when
schema tests detect additions. String values are literal data. Avoid putting
sensitive information in public fields such as port descriptions. Full
board and cross-field validation belongs to the M3 compiler.

Success creates `/private/registry/02abcd000001/config.om` with mode 0600.
The file contains OM commands. Never source it in a shell. Import leaves
existing files untouched, including operator edits. The registry filesystem
must support hard links and directory fsync. Concurrent attempts can publish
only one snapshot. A crash can leave a private `.import.PID` temporary file.
After a publication error inspect the directory before retrying, since a
failed directory sync can leave a visible snapshot with uncertain durability.

Run `make -C controller test-import` for native tests. To exercise a cross
build run `python3 -B controller/import_test.py qemu-mips -L "$tc" "$binary"`
with the OpenWrt toolchain root and target binary.

## Integration check

With the sibling simulator and tests described in [routed tests](routed-tests.md)
and curl installed, build both tools and run the following from the repo root.
Use a compact KeepLink boot image from the same branch.

```sh
make -C controller all
sudo unshare --net python3 -B controller/snapshot_test.py "$image"
```

The test compares the authenticated HTTP download with the serial export,
tests publication and refusal to overwrite an edit, and checks the candidate
before and after local CLI replay. It then reboots and verifies the original
controller credential, nondefault web login and edited file. This is a
read-only import. Only the test operator replays commands on the simulator.
