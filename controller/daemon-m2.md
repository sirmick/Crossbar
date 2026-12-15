# rtlpgd on an isolated management network

Build with `make -C controller` on Linux. The daemon requires libc, CAP_NET_RAW,
one nominated active switch management MAC, and two distinct private directories.
Keep the registry on durable storage and runtime status under /run.

```
controller/build/rtlpgd INTERFACE SWITCH-MAC REGISTRY RUNTIME-DIR [BIND-IPV4]
```

Omit the final argument for M1 Ethernet only. For routed adoption, supply a
unicast IPv4 address already configured on INTERFACE. The daemon also keeps
listening on Ethernet. It binds UDP port 49268 to that address and interface,
and replies to the requesting IPv4 address on port 49269. The interface
must have a return route to the switch. The M1 systemd unit remains Ethernet
only. A UDP unit needs the extra argument and AF_INET and AF_NETLINK in
RestrictAddressFamilies for UDP and interface address enumeration.

Restrict routing and ingress to the isolated lab. The daemon checks the
source address for unicast and allows switch IP changes across DHCP leases.
It identifies the switch by the nominated MAC inside the datagram. Anyone
with access to the segment can spoof that MAC, observe or replay plaintext
tokens, or interfere with enrollment. The six-byte ID is public and provides
no authentication. No configuration writes are performed.

## Registry and provisioning

Run one instance per registry. Use service-user ownership, directory mode
0700 and file mode 0600. The first UDP startup generates a random local
unicast ID in REGISTRY/controller-id (six raw bytes). Back up the entire
registry together. Losing that ID breaks existing UDP bindings even if the
passkeys survive. Changing the NIC leaves the UDP identity intact.

Each device directory is named for its active MAC in twelve lowercase hex
digits without separators. Discovery reuses the same private pending token
across retries, restarts and transports. Verify the offered ID against
`od -An -tx1 REGISTRY/controller-id` for UDP or the NIC MAC for Ethernet
before accepting on the switch.

The private device file `mode` contains exactly one ASCII value without a
newline. The daemon checks it on startup and enforces it for every REGISTER
and HEARTBEAT, even when both transports are listening.

| Mode beside passkey | Accepted transport | Required six-byte field |
| --- | --- | --- |
| `l2` or absent (legacy M1) | Ethernet only | Zero |
| `udp` | UDP only | Persistent controller ID |
| `static` | UDP only | Zero |

On first valid REGISTER the daemon durably writes `l2` or `udp` before
renaming `pending` to `passkey`. If interrupted between writes, it waits for
a matching REGISTER retry on the pinned transport. It sends no further
offers and rejects heartbeats until promotion completes. Omitting the bind
address leaves UDP entries offline. Enabling UDP with a pinned UDP entry
requires the original controller-id file.

Startup rejects malformed modes, both keys present, mode without a key,
static mode with a pending key, and the obsolete experimental `discovered`
marker. Retire ambiguous experimental entries and re-enroll. Preserve
`mode` with the passkey when restoring backups. An unmarked passkey is
always Ethernet-only, including keys installed before explicit static mode.

For explicit static provisioning, stop the daemon and use a fresh device
directory. Retire any old entry separately. As the service user, with the
private registry already created, generate the secret directly into its file.
For example, from the registry directory for switch 02:00:00:00:00:22, run

```sh
umask 077
mkdir 020000000022 &&
  printf %s static >020000000022/mode &&
  python3 -c 'import secrets,sys; sys.stdout.write(secrets.token_hex(16))' >020000000022/passkey
```

The passkey file must contain exactly 32 lowercase hex characters with no newline.
Provision the same value privately through the switch's local controller
passkey setting, set the controller address and port 49268, apply and save.
Keep the secret out of process arguments, logs and exported configuration.
Start rtlpgd with the selected IPv4 address. Static requests with a zero ID
receive zero-ID ACKs. Registered switches get no further discovery offers.

Read RUNTIME-DIR/&lt;device&gt; while the process is running. States are
waiting, pending, offline and online. A valid registration or heartbeat
refreshes liveness for 75 seconds. Check-ins normally arrive every 30 seconds.
The daemon limits replies to one per monotonic second per transport.

## Local validation

The namespace tests create isolated veth pairs. The UDP test uses Python
3.12 or newer for network namespace switching. Run from the repository root.

```sh
make -B -C controller
sudo unshare --net python3 controller/daemon_test.py
sudo unshare --net python3 controller/udp_test.py

export STAGING_DIR=/home/mick/src/openwrt/staging_dir
"$STAGING_DIR"/toolchain-mips_24kc_*/bin/mips-openwrt-linux-gcc \
  -Os -std=c11 -Wall -Wextra -Werror -s -o controller/build/rtlpgd-mips controller/rtlpgd.c
```

With STAGING_DIR exported and qemu-mips installed, run
`controller/check-mips.sh` to exercise both network suites on the big-endian
MIPS binary. The UDP test also routes an otherwise valid request to the same
listener address over a second interface and checks that no pending
credential is created. Removing SO_BINDTODEVICE must fail that test.
