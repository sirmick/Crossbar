# rtlpgd • local Ethernet adoption

See [the plan](PLAN.md). M1 runs one explicitly nominated switch per daemon instance. It records ownership and liveness only. No configuration deployment, DHCP integration, cryptographic authentication or encryption yet. Use an isolated bench VLAN. A participant on this segment may read or replay credentials, impersonate a peer or disrupt adoption. An ACK is a liveness indication, not proof of identity.

## Run the daemon

From the firmware repository root on Linux, build with `make -C controller`. Run `controller/build/rtlpgd INTERFACE SWITCH-MAC PRIVATE-DIR RUNTIME-DIR` with CAP_NET_RAW and private writable directories. Supply an untagged interface in the switch management VLAN, or a VLAN subinterface. The nominated MAC is the switch's active management MAC. For M1 the controller identity is its interface MAC, so keep it stable. A switch MAC override requires updating the registry mapping.

The optional systemd unit runs /usr/local/sbin/rtlpgd with a dynamic user. Its /etc/rtlpgd.conf has two lines, INTERFACE= and SWITCH_MAC=. Status is at /run/rtlpgd/<12 lowercase hex digits>. The time is monotonic seconds since boot. Treat status as valid only while the daemon is running. /var/lib/rtlpgd/switches/<id>/pending becomes passkey on the first valid registration. Both files are secrets, mode 0600. Preserve the directory across upgrades. The daemon never automatically transfers an existing registration to a new owner.

## Switch CLI

An unmanaged switch sends discovery every 15 seconds, with a first attempt after three seconds. Check the peer MAC against the controller's NIC out of band. Offers expire in 60 seconds.

```
get state.controller
do controller.accept
get -c controller.peer
apply
get state.controller
save
```

Check for pending before accepting and online before saving. An acceptance stages one change. Use discard to cancel before apply. The switch keeps its local configuration. Pending OM edits and timed apply windows block adoption. Use `do controller.reject` for a 60-second pause. To unbind locally use `do controller.release`, `apply`, `save`. To re-enroll, retire the old registry entry on the controller as a separate administrative action while the service is stopped.

The ctrl task wakes once per second. Registration retries every five seconds, acknowledged peers check in every 30 seconds, and a missing ACK for 75 seconds means offline. The owner persists until released or reset. Inspect `get state.sched.task.ctrl` for maximum execution time. The binding currently occupies OM records in the normal startup sector, excluded from text configuration exports. A factory reset, replacing the sector or applying defaults can remove it. Move ownership to independent storage before remote config deployment.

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
