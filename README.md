# Crossbar

**Crossbar OS** is experimental firmware for 2.5 GbE switches built around the
Realtek RTL8372 and RTL8373. Configure a switch from its web UI or serial
console, review the changes, try them with a rollback timer, then save them
to flash. **Crossbar Controller** runs on Linux and is optional. The switch
boots, forwards traffic and accepts local changes with the controller offline.

Crossbar grew out of [RTLPlayground](https://github.com/RTLPlayground/firmware).
We're grateful to **logicog and the RTLPlayground contributors** for making
these switches programmable, from bringing up the 8051 and the switch silicon
to documenting the differences between boards sold under the same name.
Crossbar still uses that work every time it boots. Special thanks to **DrDoof**
for the [loader and XMODEM recovery work](https://github.com/RTLPlayground/firmware/pull/852)
that made the compact update path possible.

[Try it in simulation](#try-crossbar-in-simulation) · [Configure a switch](#configure-a-switch) ·
[Use the controller](#crossbar-controller) · [Migrate from RTLPlayground](#moving-from-rtlplayground) ·
[Build and install](#build-and-install)

![Crossbar's browser console showing a staged change to port 3 and the corresponding Diff, Discard and Apply controls](doc/images/crossbar-cli.png)

*The KeepLink firmware running in rtlsim. The console and the toolbar show the same pending edit.*

## What changed from RTLPlayground

| Area | Crossbar's approach | What changes for you |
| --- | --- | --- |
| Configuration | One [object model](om/README.md) describes settings, live state and actions. | The browser, serial CLI and scripts share the same paths and candidate configuration. |
| Storage | The switch saves binary records keyed by [stable field IDs](schema/registry.txt) in one startup sector. | Export text for editing and migration. Older startup scripts need conversion. |
| Management | An optional Linux controller tracks explicitly enrolled switches. | You can adopt a switch without replacing its local settings. Deployment is a separate opt-in operation. |
| Scheduling | [Cooperative tasks](doc/sched/README.md) split long operations into small steps. | The switch can service LACP and spanning tree while printing the MAC table or receiving an update. |
| Flash and builds | A compact 232 KiB application, a 16 KiB recovery loader and [automatic code bank placement](tools/place_banks.py). | Compatible 512 KiB boards can receive web updates once converted. The programmer and web images differ. |

The scheduler change came from a concrete problem. A 1,000-entry MAC dump
could stall the old loop for 3.2 seconds. In the [simulator comparison](doc/sched/README.md),
the longest gap between LACP packets during the dump fell from 3.86 seconds
to 1.03 seconds.

## Try Crossbar in simulation

You can log in to the web UI before opening a switch. The simulator runs
the compiled firmware, including its HTTP server. Start in the Crossbar
repository with [ovs-rtlpg](https://github.com/sirmick/ovs-rtlpg) and
[rtlpg-tests](https://github.com/sirmick/rtlpg-tests) checked out alongside it.
See [build prerequisites](#build-and-install) for the firmware toolchain.

```sh
make -C ../ovs-rtlpg -j4
board=KEEPLINK_KP_9000_9XHPML_V1_2
make -j4 MACHINE="$board" LAYOUT=compact
PYTHONPATH=../rtlpg-tests/oldnew python3 tools/ui_sim.py "output/$board-compact" --ovs ../ovs-rtlpg
```

Open the local URL the simulator prints and sign in with the default password
`1234`. The proxy selects the newest boot image in that directory. Rebuild
after editing `html/`. This exercises the firmware and browser together.
Forwarding tests use [Open vSwitch](https://github.com/sirmick/ovs-rtlpg) to
model the ports and cables.

## Configure a switch

On hardware, start on an isolated management network. The supplied
[factory configuration](config.txt) uses `192.168.10.247/24`. Connect over
HTTP or use the serial console at **115200 8N1**. Change the default password
under **System** and save it. Management traffic is plaintext.

### The object model

The object model (OM) gives each setting, reading and action a path.
Port numbers match the labels on the front panel. For example,
`get port.3.speed` reads the configured speed, `get state.port.3.speed`
reads the negotiated speed and `do port.3.cabletest` starts a test immediately.

| Copy | Inspect it | Change it |
| --- | --- | --- |
| Candidate | `get -c port.3`, `diff` | `set` and `del` stage edits. `discard` resets the candidate to running. |
| Running | `get port.3`, `diff -s` | `apply` checks the whole candidate and makes it live. |
| Saved | `get -s` | `save` writes the running settings for the next boot. |

**There is one candidate per switch.** Every browser session and the serial
console share it. Check `diff` before applying or discarding anything. A save
is refused while edits are pending or a confirmation timer is running.

### One change from the CLI

Open **CLI → Console** in the browser or use the serial prompt. Start with
a clean candidate and give port 3 a name.

```text
get state.port.3.link
get port.3.name
set port.3.name uplink
get -c port.3.name
diff
```

The prompt changes to `*>` and the toolbar shows one staged change. To
abandon it, use `discard`. To try it for a minute, run the following.

```text
apply 60
get port.3.name
```

Verify the result while the timer runs. For an IP or VLAN change, reconnect
through the new management path before confirming. If you lose access, the
switch rolls back when the timer expires. To keep a successful change, run

```text
confirm
save
get state.cfg
```

Look for `state.cfg.pending 0`, `state.cfg.dirty off` and
`state.cfg.save done`. A reset during the confirmation window boots the
previously saved configuration.

### Web UI and scripts

- **Ports**, **VLANs** and **LAG** show interface and membership settings.
  Use **Diff** to inspect staged edits, **Apply** to activate them and
  **Save to flash** to keep them. Some controls, such as front-panel LEDs,
  take effect immediately. Follow the confirmation prompt when shown.
- **Schema** lists the fields the running build exposes. **CLI → Console**
  supports Tab completion. **CLI → Startup configuration** lets you edit
  saved text and load it into the candidate for review.
- **Scripts** can send the same lines to authenticated `POST /cli` requests.
  Check each command's final `ok` or `err` line. HTTP 200 alone doesn't tell
  you whether the command succeeded.

See the [CLI reference](doc/cli.md), [HTTP API](doc/api.md) and
[automation examples](doc/automation.md). Developers can follow a field
from its [schema](schema/) to its [firmware handler](om/README.md).

## Crossbar Controller

Use the controller for enrollment, heartbeats and configuration snapshots.
The ordinary `rtlpgd` service leaves configuration changes under local control.
**Use an isolated lab network.** The current transport exposes credentials
and configuration to participants on the segment. The [encrypted link
experiment](controller/M4-link.md) runs in simulation only.

### Enroll one switch over Ethernet

1. On the switch, run `get state.sys.mac`, `get state.controller` and
   `diff`. Start with an unbound switch, no pending edits and no active
   confirmation window.
2. On Linux, build the tools and start the daemon on the switch's management
   VLAN. Replace the sample interface and MAC with your own. Run as a
   service account with `CAP_NET_RAW` and two private directories it owns
   (mode `0700`). Use one daemon per registry.

   ```sh
   make -C controller
   controller/build/rtlpgd eth0 02:ab:cd:00:00:01 /var/lib/rtlpgd/switches /run/rtlpgd
   ```

3. Run `get state.controller` again. Wait for `pending` and verify the
   offered peer against the controller's interface MAC out of band.
   On the switch, stage and inspect the binding.

   ```text
   do controller.accept
   get -c controller.peer
   diff
   ```

4. If the peer matches, run `apply`. Wait for `get state.controller` to
   report `online`, then run `save`. After 75 seconds without an
   acknowledgment, the switch reports `offline` and retains its binding.

Back up the private registry separately. A `get -s` export omits secrets
and controller ownership. To release a switch locally, run
`do controller.release`, review the change, then `apply` and `save`.
See [controller setup](controller/README.md) for systemd and re-enrollment,
and [routed adoption](controller/daemon-m2.md) for UDP and DHCP discovery.

### From a saved configuration to managed deployment

After enrollment, capture the switch's `get -s` reply, including the final
`ok` and excluding the prompt. As the registry owner, import it once.

```sh
controller/build/rtlpg-import /var/lib/rtlpgd/switches 02:ab:cd:00:00:01 < saved.reply
```

The [importer](controller/import.md) creates `02abcd000001/config.om` under
the registry and refuses to overwrite an existing snapshot. Treat it as a
**complete configuration**. Omitted public fields return to defaults during
deployment. The switch retains its local password and binding.

**Managed Apply is an experimental bench profile.** It requires a matching
`RX=managed` firmware build and `rtlpgd-managed`. Follow the
[managed deployment guide](controller/managed.md) for build flags, registry
mode and publication. Publishing, booting and reconnecting never apply a
configuration automatically.

For example, once the managed daemon is running and the switch has checked
in, publish revision 42 for Ethernet delivery. Set `machine` and `build`
before running the command. Use the firmware's `MACHINE` build target
(such as `KEEPLINK_KP_9000_9XHPML_V1_2`) and the exact version returned by
`get state.sys.version`. The dashboard's hardware label can differ from
the build target. Choose a revision higher than the current one.

```sh
controller/build/rtlpg-publish --l2 /var/lib/rtlpgd/switches 02:ab:cd:00:00:01 "$machine" "$build" 42
```

Enter `apply 42` in the daemon terminal. Wait for `armed 42`, then enter
`deploy` on the switch's **serial** console within 60 seconds. Check `deploy status` there.
Only `saved` confirms that the switch verified the flash write. If interrupted, inspect running
and saved state before an explicit retry. There is no automatic retry.

## Moving from RTLPlayground

- **Commands and API.** Replace old commands such as `port 5 1g` with
  `set port.5.speed 1g` followed by `apply`. Update scripts that read the
  old JSON pages to use [the CLI API](doc/api.md).
- **Configuration.** Back up the old configuration before upgrading.
  A plain upload from pre-OM firmware can leave the switch at factory
  defaults. Preview conversion with [fwupdate.py](tools/fwupdate.py)
  and `--dry-run`. Review any lines it cannot translate before proceeding.
- **Names that remain.** Firmware files keep the `rtlplayground-` prefix,
  DHCP option 60 remains `RTLPlayground`, and derived hostnames keep their
  original prefix. The controller executable is still `rtlpgd`.

## Build and install

**Match the PCB revision and flash size before choosing an image.** Start with
the [device notes](doc/supported_devices.md) and [machine registry](machine/machines.json).
A board definition alone does not establish hardware qualification for a
particular Crossbar build. Keep a verified backup of the original flash and
a way to restore it before changing firmware.

<details>
<summary>Build prerequisites and options</summary>

On Debian 12 or 13 the build uses these packages.

```sh
sudo apt install git make gcc g++ pkg-config bison flex libboost-dev patch bzip2 curl ca-certificates xxd jq python-is-python3 libjson-c-dev zlib1g-dev
```

The first firmware build downloads, patches and builds SDCC in `toolchain/`.
Use the [project patches](sdcc/) to avoid known code generation problems.
They also fix a parallel build race that could leave `bfd.h` missing.
For a container build, use the [Dockerfile](Dockerfile).

```sh
docker build -t crossbar-dev .
docker run --rm -v "$PWD:/workspace" crossbar-dev make MACHINE=KEEPLINK_KP_9000_9XHPML_V1_2 LAYOUT=compact
```

The default layout is `standard`. Select `LAYOUT=compact` explicitly for
the loader images below. Use `CONFIG=lab.txt` to replace the factory
`set` lines in `config.txt`. See the [Makefile](Makefile) for `PCB`,
`OUTPUT_DIR`, `OUTPUT_PREFIX`, `OUTPUT_NAME` and `OUTPUT` overrides.
Build boards sequentially because they share generated files.

</details>

```sh
board=KEEPLINK_KP_9000_9XHPML_V1_2
make -j4 MACHINE="$board" LAYOUT=compact
make MACHINE="$board" LAYOUT=compact gate check-banks
```

Look in `output/<machine>-compact/` for the selected build.

<a id="4-installation-through-the-web-interface-software-way"></a>

### Web updates

| Starting point | Image or procedure |
| --- | --- |
| Compatible compact firmware | Upload `rtlplayground-install-*.bin` on the **Firmware** page. It contains the application and loader. |
| Standard layout on at least 1 MiB of flash | Review the [bridge image tool](tools/bridge_image.py) for conversion to compact. Check whether the board needs separate machine data. |
| Standard layout on 512 KiB of flash | The standard updater cannot stage the conversion. Use a programmer. |
| Original OEM firmware | Only use the [OEM installer](installer/) where the board guide explicitly supports it. Verify the standard application selected by `output/rtlplayground.bin` before `make -C installer`. |

The plain `rtlplayground-v*.bin` is the application. The separate
`rtlplayground-loader-*.bin` belongs to the loader update control.
Keep board-specific data such as PoE firmware when migrating.

<a id="5-flashing-the-rom-directly-hardware-way-but-also-only-way-to-rescue"></a>

### Programmer and recovery

For direct programming of a compact build, use `rtlplayground-boot-*.bin`.
It contains the loader, application and metadata. Never upload it through
the web interface. Consult the [board notes](doc/supported_devices.md)
for flash access and preserve any device-specific regions outside the
image. Keep the original full dump private. If the loader is intact,
follow its serial prompt for [XMODEM recovery](loader/loader.c).

## Development and testing

Development happens on `main`. Start with the host tests, then exercise the
built firmware against the simulator and the relevant board.

```sh
make -C test -j4 quick
make -C test -j4
make -C controller all test-import test-compile
```

- [Build CI](.github/workflows/build.yml) and [simulator CI](.github/workflows/rtlsim.yml)
  cover different failure modes. Simulation cannot establish physical
  flash timing, signal integrity or line rate.
- [Adding a board](doc/adding-a-device.md) · [Writing a scheduler task](doc/sched/howto.md) ·
  [Memory limits](doc/sched/memory.md) · [Controller development](controller/PLAN.md)
- [VLANs](doc/vlan.md) · [Spanning tree](doc/stp.md) · [LACP](doc/lacp.md) ·
  [IGMP](doc/igmp.md) · [SFP+](doc/sfp.md) · [MAC learning](doc/l2.md)

Crossbar carries forward RTLPlayground's [MIT license and contributor copyright](LICENSE).
