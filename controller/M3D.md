# M3D • Explicit publication and transport

Isolated simulation only. No remote apply, no flash writes. Existing four- and five-argument daemon invocations stay unchanged. One enrolled UDP switch per registry. TFTP is disabled by default. This plaintext protocol does not provide authenticated delivery. Even the hash only detects corruption.

## Publisher

Run `rtlpg-publish REGISTRY SWITCH-MAC MACHINE BUILD REVISION` locally as the private registry owner. Use the exact machine names in compile.md and the exact version string that the firmware reports in state.sys.version (no embedded whitespace, 1–31 safe ASCII bytes, reject truncation). Use strictly increasing positive decimal uint64 revisions per device. Read the private regular config.om from the enrolled MAC directory, compile with the existing compiler code and validation rules. Never publish arbitrary binary input. Reject pending, inconsistent or non-UDP enrollment. No secrets in argv, exports, logs or served bytes. No implicit publication on import or restart.

Publish one bounded private file named published, metadata and compiled bytes together. Serialize writers, fsync file, atomic rename, fsync directory. Protect the old revision against invalid input and interrupted writes. Bind the publication to active device MAC and credential with a non-secret digest so a changed credential invalidates it. Verify all metadata and payload for accidental corruption. Implement publication.h. Use libc only and a small self-contained SHA-256 implementation with known-answer tests. Keep staging files private. Do not use the daemon's registry lock, since publishing while it runs is required. Registry administration remains offline. M3D assumes a trusted local operator. Never put credentials into config.bin.

## Controller

The optional final argument to `rtlpgd INTERFACE SWITCH-MAC REGISTRY RUNTIME-DIR BIND-IPV4 TFTP-PORT` explicitly opts into read-only transfers. Use a nonzero unprivileged port separate from the control ports. Keep M1/M2 packets unchanged. After a recent valid UDP REGISTER or HEARTBEAT exchange, the same switch can send a separate rc_query (shared/revision.h) to the existing control endpoint. Validate the exact interface, last eligible source IP, source port, MAC, key, mode-specific ID and target. Do not let queries refresh liveness. Bound query processing separately from the heartbeat rate limiter. Reject unsuitable addresses including the interface's directed broadcast.

If the publication matches machine and build and is newer than the requested current revision (zero means none), start the immutable single-peer transfer and reply with rc_revision. Echo switch MAC, sequence, magic, version, mode-specific controller ID, machine and build. Kind RC_REVISION, all-zero reply key, published revision, bare RC1 length, TFTP port, SHA-256. Otherwise no offer or listener. Only serve config.bin to the eligible switch. An old offer is not permission to fetch a replacement. Stop promptly on expiry (75 s since last check-in), loss of eligibility, changed client IP, registry revocation or publication change, or transport failure. Check before processing each TFTP wake. Bound the offer window and release sockets when idle. Verify that malformed requests do not disturb valid enrollment. Do not log tokens.

## Gates

Native, MIPS and negative tests including no default listener, no stale offers or peer changes, revision monotonicity, target matching and atomicity. Integrate publisher and daemon with a synthetic peer in isolated namespaces. Actual firmware deployment and durable ledger work follow separately.
