# M4 symmetric footprint and timing

The [M4 plan](../controller/M4.md) starts with a comparison on the same
managed application. These are offline experiments. The ordinary images
still use the existing plaintext protocol. Never install a probe image.
The test API accepts raw synthetic keys and nonces supplied by the harness.
It has no pairing, freshness, replay state, secure erasure or packet parser.

## Reproduce

From the repository root, with the patched SDCC, Python cryptography,
a sibling ovs-rtlpg checkout and the OpenWrt 24Kc musl staging directory:

```sh
export STAGING_DIR=/absolute/path/to/openwrt/staging_dir
sh crypto/check_probe.sh
```

OVS overrides the simulator path. Without STAGING_DIR the script explicitly
skips QEMU. The script also runs [the authenticated record experiment](record.md).
Each suite builds in its own directory under output/. Use
M4_PROBE=chacha or M4_PROBE=aes with the managed flags. The application
name starts with sim-only-. Normal builds omit the probe. No real controller,
NIC or persistent flash is involved. The AEAD and HMAC code has one owner.
The simulator calls probe_step from the existing rxsim slot, with a sleep
request of 5 ms between calls. The caller must hold all inputs stable
until completion. Every successful open verifies all 16 tag bytes before
decrypting in place. A mismatch leaves the buffer as ciphertext.

## Measured 2026-12-18 UTC

Both compact targets used the same managed feature set, with help and
debug off. The incremental cost includes the simulator controls and the
different version suffix. Existing SHA-256 is included in the baseline.
Each build passed cross-bank checks and the original RAM baseline.

| Build | Added banked bytes | KeepLink free B1/B2/B3 | SWGT024 free B1/B2/B3 | XDATA used |
|---|---:|---|---|---:|
| Managed | 0 | 1362/1358/1355 | 1331/1347/1353 | 37560 |
| ChaCha20-Poly1305 + HMAC | 2764 | 430/420/461 | 395/421/451 | 38899 |
| AES-128-GCM + HMAC | 2595 | 474/488/518 | 500/480/456 | 39103 |

XDATA is the linker allocation to the 44 KiB gate. ChaCha also uses 128
bytes in the existing reserved workspace at 0xbf00, outside that count.
The probe reuses the 8051 assembly for the block function, including
block zero, and translates the key and nonce to its word order. The
portable host implementation uses little-endian loads and stores. Poly1305
uses byte limbs and bounded 16-bit intermediates. AES uses a 256-byte
S-box, an expanded key and bit-serial GHASH. AES consumed one additional
direct RAM byte. Neither implementation has had a side-channel review.

| Operation | Active ms | Elapsed ms | Slices |
|---|---:|---:|---:|
| ChaCha seal, 52 bytes + 64 AAD | 19.9 | 140 | 15 |
| AES seal, 52 bytes + 64 AAD | 71.5 | 215 | 18 |
| ChaCha seal, 512 bytes + 63 AAD | 83.2 | 490 | 50 |
| AES seal, 512 bytes + 63 AAD | 308.0 | 915 | 74 |
| HMAC-SHA256, 64 bytes | 109.8 | 403 | 41 |
| HMAC-SHA256, 512 bytes | 263.3 | 963 | 97 |

AAD means additional authenticated data. Active time sums the intervals
from probe_step entry to the scheduler step-end hook, including any
interrupts in those intervals. Elapsed time also includes intervening
tasks and sleeps. These are simulated measurements with no network load.
Peak AEAD step time was 2.156 ms for ChaCha and 6.733 ms for AES.
With HMAC the ChaCha peak rose to 3.170 ms. Minimum observed stack
headroom was 78 and 77 bytes respectively, with zero scheduler overruns.

## Verification and decision

For each suite the native ASan/UBSan and QEMU MIPS runs each covered
1,014 AEAD inputs. Each SDCC board run covered 16 inputs per suite.
The tests check ciphertext and tags against Python cryptography,
published known answers, every tag-byte position, changes to key, nonce,
AAD and ciphertext, and oversize inputs. HMAC checks include RFC 4231
case 1 and SHA padding boundaries. The fixed HMAC input key is 32 bytes.
The probe limits are 64 bytes of AAD and 512 bytes of payload. These
limits also bound the counter increments in both implementations.

Prefer ChaCha for the next integration measurement. Its 169-byte cost
over AES buys much shorter active times. Only 1,267 banked bytes remain
on SWGT024, split across three banks. Budget framing, key derivation,
freshness and failure handling before adding device operations. A TLS
handshake, P-256, credentials and live deployments are outside this result.

References include [RFC 8439 section 2.8](https://www.rfc-editor.org/rfc/rfc8439#section-2.8),
[RFC 4231](https://www.rfc-editor.org/rfc/rfc4231),
[FIPS 197](https://nvlpubs.nist.gov/nistpubs/FIPS/NIST.FIPS.197-upd1.pdf)
and [SP 800-38D](https://nvlpubs.nist.gov/nistpubs/Legacy/SP/nistspecialpublication800-38d.pdf).
