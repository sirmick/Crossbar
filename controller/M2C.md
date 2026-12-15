# M2C • Snapshot the saved configuration and keep ownership local

M2 enrollment never grants permission to rewrite a switch. Initial import is an explicit operator step after adoption and save. Do not fetch a switch password through the enrollment protocol. Use a trusted local console or existing authenticated session to read `get -s`. Check that no edits are outstanding first. A newly enrolled device with no snapshot stays online with no desired revision.

## Host boundary

Build a native C11 libc-only `controller/build/rtlpg-import REGISTRY SWITCH-MAC`. Read one exact OM saved reply on stdin (LF or CRLF, final line `ok`, no command echo or prompt). Accept firmware path/value lines, including spaces in values, and keyed VLAN deletions. Emit canonical `set path value` or `del vlan.N` lines. No shell commands. Reject errors, truncated, malformed, empty or oversized input, action and state paths, all controller fields, web.password and any other secret. Do not log input or tokens. The schema-aware RC1 compiler will do full board validation in M3.

Only create REGISTRY/<12 lowercase MAC hex digits>/config.om in a valid already enrolled private directory. Require its passkey and valid mode (or unmarked legacy). Refuse pending, inconsistent or unknown entries. Never overwrite, append to or follow an existing config, even under races. Write with 0600, fsync, publish atomically without replacement, fsync directory. Preserve a user's config.om and leave the switch untouched. No automatic reconciliation, credentials in argv, login in daemon, or new network listener.

## Firmware boundary

Preserve startup RC1 as an independent local baseline. On compact boards 0x7f000 is local-only. Do not carve space out of the loader or update staging and do not relocate or duplicate secret material on 512 KiB boards. Remote configuration must never erase this sector. The future M3 managed overlay needs independent staging and rollback. No overlay writes in M2.

Keep adoption and web credentials local across an ordinary managed `load default` + reapply of imported lines. Derive protected fields from the running binding, not unsaved candidate edits. Keep explicit local release and physical/factory reset functional. Existing unowned defaults and M1 startup records remain compatible. Document this change. Verify nonsecret `get -s` including keyed VLAN removals and zero skipped fields. Save, reboot and prove that changing ordinary settings does not drop the binding. No changes to the stored layout, binary schema or enabled board list. Keep the firmware footprint bounded.

## Integration

Use isolated rtlsim, a nominated Ethernet switch, and a private temporary registry. Adopt, save a distinctive nondefault setting, import through the native tool, verify text and file mode, verify an edited file survives repeated import. Check original saved state and reconnect after restart. Test no snapshot for blank input. Never include the plaintext serial command log in failures. No hardware updates or publishing.
