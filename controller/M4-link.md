# M4 link simulation

`M4_PROBE=link` selects `agent_m4.c` in place of the managed agent. This
image is for rtlsim only. It has no install target. The ordinary managed
application and Linux daemon continue to speak M3.

## Enrollment and lifecycle

An unbound switch announces its MAC. A local administrator sets one
controller MAC or IPv4 endpoint and a fresh 16-byte switch key encoded
as 32 lowercase hex characters, then applies and saves. The simulator
uses synthetic values over UART. The ordinary export omits ownership.
An old passkey can load at boot but grants no authority. Release the
old binding locally before provisioning a new key. The link schema
reserves RC1 field 20.5 and omits the accept and reject actions.

The controller supplies 16 random bytes. The switch generates its 16
public bytes locally. Timer 2 seeds a two-byte xorshift16 state that
advances four times per session. Each word is mixed with a new RLDP
sample and raw timer bytes. The [scheduler clock](../doc/sched/hardware.md)
already counts every 96 ns. No extra timer setup or flash writes are needed.

Upstream's [PTP experiment](https://github.com/logicog/RTLPlayground/blob/697fae53517ba06b31b6f587c0e83ce03ec60c5c/crypto/random.c)
uses the PTP clock, RLDP and packet counters for session IDs. This probe
keeps PTP disabled. Neither clock resolution nor the generator guarantees
unique contributions after reset. A repeated boot sequence and replayed
controller hello could recreate old traffic keys. Keep this in simulation.

A cold ARP cache may consume a UDP hello, so the switch can repeat that public
hello within the five-second window. The hello alone establishes no
authority. Only a verified reply to an encrypted ping marks the peer
online. See [record format and derivation](../crypto/record.md).

Ethernet and UDP share a single outstanding request, a 22-byte message
header and 480-byte numbered blocks. Replies echo the request sequence.
Local `deploy` requests metadata for the board and build. The existing
SHA-256 check, strict RC1 decoder and local ownership rules precede trial
Apply. The switch saves only after a valid confirmation for the applied
revision within the trial window. There is no TFTP or plaintext fallback.

## Controller peer

The [C peer](link_peer.c) is a C11 and libc-only test executable. It
uses the switch record code, Linux getrandom, the controller SHA-256
implementation and the existing Apply state machine. Each process owns
one synthetic enrollment, one immutable compiler fixture and a single
attempt. This matches the record engine's global workspace. A daemon
serving multiple switches will need separate session state.

The harness supplies the simulated monotonic clock and local approval
through a private pipe. It handles Ethernet and UDP and checks every
accepted encrypted response against Python cryptography before delivery.
Lost and damaged confirmations are injected after that comparison.
An authenticated post-Apply response authorizes a single confirmation.
There is no final save receipt, so the controller cannot report persistence.
The tests independently inspect startup on the simulated switch.

## Reproduce

Use the [network prerequisites](routed-tests.md), Python cryptography,
the sibling rtlsim build and a shell with access to fresh namespaces.
Run from the repository root. Build the two boards sequentially.

```bash
set -e
make -C controller all test-link-peer
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1
           OM_STRICT=1 RX=managed M4_PROBE=link CI=1)
    make -j8 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(OUTPUT)' print-app)
    python3 -B tools/resource_gate.py "$(dirname "$image")" --baseline doc/sched/baseline/gate-8x.json
    for mode in l2 udp; do
        for case in confirm lost corrupt interrupt; do
            sudo -n unshare --net python3 -Bu controller/link_test.py "$image" "$mode" "$case"
        done
    done
done
```

For OpenWrt, export an absolute `STAGING_DIR` and run
`make -C controller test-link-peer-mips`. Repeat the loop with
`--peer sanitize` or `--peer mips`. For MIPS, pass
`env STAGING_DIR="$STAGING_DIR"` between `unshare --net` and `python3`.

## Results on 2026-12-18

| Board | Free bytes by bank | Total free | Cost vs ordinary managed |
|---|---|---:|---:|
| KeepLink RTL8373 | 1087 / 1045 / 1051 | 3183 B | 892 B |
| SWGT024 RTL8372 | 1031 / 1068 / 1040 | 3139 B | 892 B |

Both passed resource gates with 38,399 bytes of XDATA used. Across
the two boards and both carriers, all 16 cases passed on each of native
Linux, ASan/UBSan and QEMU MIPS. A dense 2,048-byte
snapshot reached trial in 7.36–7.45 simulated seconds. Confirmed saves
survived reboot. Missing and damaged confirmations rolled back without
saving. Reset during an unconfirmed trial restored the original startup.
Confirmation runs ignored the first hello window and required a changed
contribution on reconnect. They also checked inert legacy enrollment and
rejection of an old authenticated reply with a fresh controller contribution
after reboot. The harness no longer injects switch randomness.

Ethernet uses direct virtual NIC injection. UDP crosses a namespace
router. These tests cover neither a cut during flash programming nor
a physical forwarding fabric. Offline tests include explicit approval,
wrong targets, altered records, sequence and block checks, exact and
partial block boundaries, 4 KiB transfers and expiry at 60 seconds.
The MIPS executable uses 11,898 bytes of text, 92 bytes of data and
10,144 bytes of BSS. Before hardware use, resolve fresh session input across
power loss and qualify recovery on the target.
