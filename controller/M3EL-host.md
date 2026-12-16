# M3EL controller receipt experiment

Use synthetic fixtures in the isolated simulator bridge only. Build with
`make -j4 -C controller all`. The two opt-ins in controller/build are

```
rtlpgd IFACE MAC REGISTRY RUNTIME --l2-config
rtlpg-publish --l2 REGISTRY MAC MACHINE BUILD REVISION
```

Enroll normally via M1. An existing enrollment must have explicit mode
`l2`. Use the exact simulated machine and build including its `-l2` suffix.
Publication compiles the same private config.om as M3D. The file format
and per-device revision floor are shared. The L2 binding hashes the M3D
input followed by ASCII `l2` to prevent cross-mode reuse.

Only a successful M1 check-in ACK enables queries for up to 75 seconds.
An accepted query pins the snapshot and sequence for 15 seconds. Queries
are limited to one eligible lookup per second. A fresh sequence may start
after the last block or expiry. Each block allows two repeats until the
next block. Registry or publication invalidation stops delivery. There is
no TFTP listener in this mode. Plaintext offers no replay protection.
Nothing activates or saves the received configuration.

Offline gates passed with STAGING_DIR pointing at OpenWrt staging_dir.

```
make -j4 -C controller all test-import test-compile test-publish test-publish-sanitize test-publish-mips test-l2 test-l2-mips
```

The host tests exercise synthetic wire payloads and filesystem state.
The isolated bridge, real M1 exchange and board simulator checks belong
to l2test. No physical or live management traffic.
