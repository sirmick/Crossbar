# Crossbar Controller

The `rtlpgd` daemon handles Ethernet and routed adoption for Crossbar OS.

See [the plan](PLAN.md). Each daemon instance manages one explicitly nominated switch. It records ownership and liveness. After enrollment the operator can [import a first saved snapshot](import.md) without overwriting an existing file. The [M3D simulation](M3D.md) exercises explicit publication and read-only transfer. Authenticated and encrypted transport remains pending. Use an isolated bench VLAN. A participant on this segment may read or replay credentials, impersonate a peer or disrupt adoption. An ACK is a liveness indication, not proof of identity.

## Managed Apply candidate

For explicit deployment, see the [managed bench profile](managed.md).
It uses a separate foreground daemon and a serial command on the switch.
The regular daemon and systemd service below do not arm deployments.
For the optional static help catalog, see [schema sidecars](../om/resource.md#controller-help).

## Run the daemon

From the firmware repository root on Linux, build with `make -C controller`. Run `controller/build/rtlpgd INTERFACE SWITCH-MAC PRIVATE-DIR RUNTIME-DIR` with CAP_NET_RAW and private writable directories. Supply an untagged interface in the switch management VLAN, or a VLAN subinterface. The nominated MAC is the switch's active management MAC. For M1 the controller identity is its interface MAC, so keep it stable. A switch MAC override requires updating the registry mapping.

The optional systemd unit runs /usr/local/sbin/rtlpgd with a dynamic user. Its /etc/rtlpgd.conf has two lines, INTERFACE= and SWITCH_MAC=. Status is at /run/rtlpgd/<12 lowercase hex digits>. The time is monotonic seconds since boot. Treat status as valid only while the daemon is running. /var/lib/rtlpgd/switches/<id>/pending becomes passkey on the first valid registration. Both files are secrets, mode 0600. Preserve the directory across upgrades. The daemon never automatically transfers an existing registration to a new owner.

To enable UDP, append an IPv4 address assigned to the nominated interface. See [registry modes and service requirements](daemon-m2.md) and the [routed test recipe](routed-tests.md). The supplied systemd unit remains Ethernet-only.

## Switch CLI

An unmanaged switch sends discovery every 15 seconds, with a first attempt after three seconds. For Ethernet, check the offered peer MAC against the controller's NIC out of band. For DHCP, compare the address, port and persistent controller ID with the daemon registry before accepting. Offers expire in 60 seconds.

```
get state.controller
do controller.accept
get -c controller.peer
apply
get state.controller
save
```

Check for pending before accepting and online before saving. An acceptance stages one change. Use discard to cancel before apply. The switch keeps its local configuration. Pending OM edits and timed apply windows block adoption. Use `do controller.reject` for a 60-second pause. To unbind locally use `do controller.release`, `apply`, `save`. To re-enroll, retire the old registry entry on the controller as a separate administrative action while the service is stopped.

The ctrl task wakes once per second. Registration retries every five seconds, acknowledged peers check in every 30 seconds, and a missing ACK for 75 seconds means offline. The owner persists until released or reset. Inspect `get state.sched.task.ctrl` for maximum execution time. The binding currently occupies OM records in the normal startup sector, excluded from text configuration exports. On an enrolled switch, ordinary load default preserves the active binding and web password. Explicit release and factory reset still remove ownership. The local startup sector is reserved for local settings and must never be overwritten by the controller.

### DHCP-assisted adoption

Configure the DHCP server for vendor class `RTLPlayground` (option 60). Send the controller hint in option 43. For example, the shared C encoder produces the following value for 192.0.2.2 port 49268. Supply only the value, excluding the outer option number and length.

```text
01:04:c0:00:02:02:02:02:c0:74:03:01:01
```

On the serial console use `set mgmt.mode dhcp`, `apply`, then check `get state.mgmt` for a lease. Changing addressing can disconnect a web session. Review and accept the controller as above. A subsequent DHCP hint cannot replace a saved binding. If the lease server disappears during renewal, this firmware can continue using the old address beyond expiry. Keep this on a controlled network.

### Explicit static enrollment

Provision the daemon's private static entry first. On an unbound switch set `controller.address` to the server's IPv4 address and `controller.passkey` to the matching 32 lowercase hex characters. The port defaults to 49268. Leave `controller.peer` at `auto`. Apply, check `get state.controller` for online status and save. This path uses no discovery or accept action. Serial input is visible on the terminal, so stop console recording before entering the key.

## Validation on devel

```sh
make -C controller
make -j8 -C test
make -j8 MACHINE=KEEPLINK_KP_9000_9XHPML_V1_2 LAYOUT=compact
sudo unshare --net python3 controller/daemon_test.py
sudo unshare --net python3 controller/sim_test.py path/to/rtlplayground-boot-image.bin
```

The simulator test needs sibling ovs-rtlpg and rtlpg-tests checkouts. Pass the compact **boot** image built above. For actual hardware with a compact loader, use the corresponding **install** image. Never use the boot image as a web upgrade.

Cross-build from the same root with the OpenWrt SDK compiler and STAGING_DIR exported. For example, `make -B -C controller CC=mips-openwrt-linux-gcc LDFLAGS=-s`. Rebuild natively before running host tests.
