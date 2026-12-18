# Managed Apply bench candidate

Use this opt-in profile only on an isolated management network. It sends
the enrollment credential in plaintext. The digest detects corruption.
The transport cannot establish peer identity against an observer on the LAN.

## Build

From the repository root in Bash, build the two boards sequentially.

```bash
set -e
make -C controller all build/rtlpgd-managed test-managed
make -C test test-managed-apply
images=()
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_HELP=0 OM_DBG=0 DIGEST=1 OM_STRICT=1 RX=managed)
    make -j4 "${flags[@]}"
    make "${flags[@]}" gate check-banks
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    images+=("$image")
done
```

Current builds end in `-s-managed`. They share [one binary schema](../om/resource.md)
between the browser and CLI. After building both boards, run
`make -C controller schema-help` for the optional controller metadata.
Match it by machine, version and schema digest. It is separate from
the switch update and never required to recover.

The managed build enables ordinary local save and the confirmed OM
save path. The earlier dualram and SAVE=sim builds are for simulation
only. Keep the normal daemon, service unit and default firmware builds
unchanged. For OpenWrt set STAGING_DIR and run
`make -C controller test-managed-mips` to build the managed daemon
and run the offline test under QEMU.

## Operator sequence

1. Verify the board, compact layout, loader, recovery image and existing
   configuration. Use a dedicated interface and the original registry.
   The daemon locks its registry, so run one instance per registry. It
   needs CAP_NET_RAW. Use the same service account for publication.
2. Run one foreground process with private registry and runtime directories.
   Supply either Ethernet or a static routed IPv4 endpoint. The managed
   daemon reads commands from stdin. Keep stdin open.

```sh
controller/build/rtlpgd-managed INTERFACE SWITCH-MAC REGISTRY RUNTIME --l2-config
controller/build/rtlpgd-managed INTERFACE SWITCH-MAC REGISTRY RUNTIME BIND-IPV4 TFTP-PORT
```

3. Use the existing saved switch binding. For a fresh enrollment follow
   [adoption](README.md) and apply and save locally first. The private
   device mode must be explicitly marked `l2` or `static`. An unmarked
   legacy M1 key works for heartbeat with the ordinary daemon. Confirm
   ownership and record the documented [mode](daemon-m2.md) before using
   managed delivery. Never automatically infer delivery permission from a
   legacy key. Routed discovery is outside this candidate.
4. Inspect `get state.sys.version`, `get state.controller.status`,
   `get state.cfg` and `diff`. Resolve pending or unsaved local changes.
   Wait for an acknowledged heartbeat after registration. Review the
   complete public snapshot in REGISTRY/DEVICE/config.om. DEVICE is the
   lowercase switch MAC without separators. Omitted public settings return
   to schema defaults. The local password and binding survive the merge.
5. Publish a positive, increasing decimal revision for the exact machine
   and running build. Use the first form for Ethernet or the second for IP.

```sh
controller/build/rtlpg-publish --l2 REGISTRY SWITCH-MAC MACHINE BUILD REVISION
controller/build/rtlpg-publish REGISTRY SWITCH-MAC MACHINE BUILD REVISION
```

6. At daemon stdin enter `apply 42` for revision 42. Wait for `armed 42`.
   On the switch UART enter `deploy`. The serial command starts one
   asynchronous attempt. It is unavailable through the web CLI. The
   controller budget starts at arming and lasts 60 seconds. The switch
   allows 15 seconds for receipt and has its own 60-second rollback
   window after Apply. No automatic dispatch, fallback or retry.
7. Check `deploy status` on the serial console. While OM is busy it
   returns an applying error. After settlement check `get state.cfg`
   and verify expected settings. The status describes this boot only.

| Result | Meaning |
|---|---|
| idle | No deployment recorded this boot |
| saved | Confirmation received and local save readback succeeded |
| aborted | Refused, expired or successfully rolled back |
| rollback_failed | Undo failed. Use local recovery |
| save_failed | Running changes may be volatile. Inspect startup locally |

A confirmation sent by the daemon does not prove a save. The controller
has no durable outcome log. After a timeout or interruption inspect the
switch and startup before another request. After the controller window
expires, `retry 42` explicitly acknowledges inspection and re-arms the
same unchanged publication. Use `retry N` with a newer publication after
inspection to change the target. A restarted process has no active arm.
The switch uses a nonzero 16-bit sequence per request within a boot.
The managed query uses kind 12 so legacy read-only servers ignore it.
The sequence is for correlation only. The original MAC and management
VLAN stay pinned, as do routed mode and IPv4 address.

## Simulation

Use the image array above and [M3T prerequisites](M3T.md). The harness
flag `--save` requests save verification. The managed tests issue the
serial command and only observe the job counters. Each test saves an
enrollment locally, reboots, publishes revision 42 and checks both
operator actions. The Ethernet confirm case first tests an unarmed
request and then a second request without a reboot.

```bash
for image in "${images[@]}"; do
    python3 -B controller/save_boot_test.py "$image" --reader "$image"
    for test in l2_rx_test routed_ram_test; do
        extra=powercut
        if [ "$test" = routed_ram_test ]; then extra=queued-ack; fi
        for scenario in confirm lost wrong-seq reconnect restart-before restart-after restart-lost "$extra"; do
            sudo -n unshare --net python3 -B "controller/$test.py" "$image" --save --dense --ram-case "$scenario"
        done
    done
done
```

A power cut may require factory reset and re-enrollment. Local recovery
must work without the daemon. The tests do not establish physical timing
or that a particular bench switch can safely take an upgrade.

## Web update regression

The existing firmware page uploads a compact install image over HTTP.
It contains a 232 KiB application and 16 KiB loader. In the compact
layout, application staging occupies 0x40000–0x79fff and the loader
stage occupies 0x7a000–0x7dfff. The progress sector and startup sector
remain separate. Moving the schema inside the application did not grow
the upload. The M4 probes are simulation-only and have no install target.

From the project root with the virtual network prerequisites, use a
previous same-board compact managed boot image to initialize simulated
flash. Supply the new shared-schema install image as the second argument.
Use a fresh namespace per board.

```bash
sudo -n unshare --net python3 -B controller/web_upgrade_test.py "$old_boot" "$new_install"
```

The test sets a disposable password and saves a hostname, uploads through
the same multipart /upload endpoint as the web page and verifies the boot,
application bytes, original loader and startup sector. It signs in again
and compares the served schema with the build artifact. It then checks a
CRC failure and a second valid upload on the upgraded firmware. Both
KeepLink and SWGT024 passed in rtlsim. The test never contacts real hardware.
