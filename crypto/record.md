# M4 record experiment

This is a size and correctness experiment using synthetic session inputs.
The release firmware, daemon, TFTP service and web interface have no new
encryption or management operations. Do not install the sim-only images.
For measurements run [the probe checks](probe.md#reproduce). The record
case uses M4_PROBE=record. It shares the ChaCha20-Poly1305 implementation
with the primitive test and executes in place to save memory.

## Contract

A local test harness supplies a fresh 16-byte test root key, a 16-byte
switch contribution, a 16-byte controller contribution, the switch MAC,
the selected path and the local role. The two contributions in that order
are the 32-byte salt for [HKDF-SHA256](https://www.rfc-editor.org/rfc/rfc5869).
The input key material is the binary root key. Each 32-byte expansion
uses the ASCII label RTLPG-M4-CC, six MAC bytes, one path byte (1 for
Ethernet or 2 for UDP) and one sender byte (0 switch or 1 controller).
The expansion block index is 1. The keys differ by direction and path.
The probe accepts one initialization per fresh instance. Inputs must
remain stable until the job finishes.

| Bytes | Meaning |
|---|---|
| 0–1 | ASCII R and binary version 4 |
| 2–3 | Big-endian plaintext length, 0 through 512 |
| 4–7 | Big-endian sequence, 1 through 4294967295 |
| 8 onward | Ciphertext followed by the full 16-byte tag |

The eight-byte header is authenticated as associated data. The nonce is
eight zero bytes followed by the four sequence bytes. A sender reserves
the next counter before processing and refuses wrap. A receiver accepts
only increasing sequences, including gaps. Delayed records are dropped.
Update the receive counter only after successful authentication. Never
release decrypted data to a consumer until the open job succeeds.

The experiment intentionally has no handshake, persistent sequence
counter, device entropy source, key provisioning, key storage policy,
secure erasure guarantee or transport bindings to real interfaces.
A restart with the same root, contributions and context would repeat
keys and nonces. The reboot tests supply new contributions explicitly.
Production use needs authenticated session establishment and reliable
freshness even after reset, backup restore and hardware replacement.
Fail closed if freshness cannot be established. A retransmission design
must account for strictly increasing delivery before integrating TFTP.

## Evidence • 2026-12-18 UTC

Native ASan/UBSan and big-endian QEMU MIPS each checked all 513 lengths
with both local roles and both paths. Python cryptography independently
derives and verifies frames. Each SDCC board exercised both paths, a
reset with fresh salt, all byte positions of a test frame, malformed
lengths, reflection, other keys and contexts, duplicate and delayed
records, counter exhaustion and an altered high counter followed by a
valid message. Rejections preserve the supplied frame and length.

| Board | Free B1/B2/B3 | Total free | XDATA used | Observed stack left |
|---|---|---:|---:|---:|
| KeepLink RTL8373 | 80/121/75 B | 276 B | 38,512 B | 75 B |
| SWGT024 RTL8372 | 72/62/98 B | 232 B | 38,512 B | 75 B |

Both links passed cross-bank and original RAM gates with three bank
warnings each. The combined experiment costs 3,799 banked bytes against
the managed baseline, including test controls. Reusing the frame and
shortening the HMAC buffer saved 139 banked bytes and 1,057 XDATA bytes
over the first record implementation.

| Operation | Active time | Elapsed time | Slices |
|---|---:|---:|---:|
| Derive both traffic keys | 264.1 ms | 983 ms | 99 |
| Seal 52 bytes | 14.8 ms | 110 ms | 12 |
| Seal or open 512 bytes | 78.2 ms | 460 ms | 47 |

The longest measured receiver step was 3.268 ms with zero scheduler
overruns. Results are rounded, simulated and measured without network
load. The timing definition and fixed ChaCha workspace are described in
[the primitive comparison](probe.md). No production integration fits
by inference from these numbers. Measure the replacement of existing
protocol code before adding any new firmware features.
