# M3EA serial RAM trial

Run `make -j4 -C controller test-apply-bridge` for standalone controller checks.
Run `make -j4 -C test test-ram-apply` for the host OM tests including failed
apply, failed undo, local command exclusion and preservation of edits.
The host job uses a mock timer. The serial cases below exercise the firmware
scheduler. Blank startup can mark the factory configuration dirty. The
trial permits that state only at boot idle and restores it on rollback.
The host-only shared object exposes [apply.c](apply.c) to Python without
duplicating the publication layout. Eligibility is synthetic. Each fresh
controller fixture publishes revision 1 in memory. Only an explicit start
allows job 6. The public fixture pins the three management settings in
config.txt. Its 36-byte RC1 must match the compact image's factory RC1
byte for byte. The netmask equals the schema default and is elided.
The 99-byte snapshot adds a hostname, VLAN 23, a port name, two PVIDs
and a static LAG on ports 2–3. See [the shared fixture](apply_fixture.py).
The simulator uses PHY 4, front port 1 on SWGT024 and 5 on KeepLink.

Before the positive cases, submit correctly hashed identical, changed-MAC,
missing-VLAN, inconsistent-LAG, password and binding snapshots directly to
the serial receiver. Expect job 10, no flash work and all three OM copies
unchanged. The host tests also cover a port-only change and a busy cfg job.

For integration use an RX=sim checkout with jobs 6–11 implemented. Set
`OVS` to the local simulator checkout. From the repository root run

```bash
set -e
make -j4 -C controller test-apply-bridge
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=1 DIGEST=1 OM_STRICT=1 RX=sim)
    make -j4 "${flags[@]}"
    image=$(make -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    PYTHONPATH="$OVS/tests" python3 -B controller/sim_apply.py "$image" "$OVS/boards/${m,,}.json"
done
```

Each case boots a fresh application-only image without a NIC or persistent
flash backing. Check idle, read the hostname over UART and dispatch one
synthetic Ethernet trial. At job 7 OM is busy, so read the live
`hostname[24]` symbol set by the sys apply handler. Use UART again after
settlement. Only a matching attempt and path accepted by apply_response
can issue job 8.

- Reboot during the trial must restore the original hostname and leave
  the mailbox idle. The controller marks the attempt uncertain.
- Confirmation must report job 9 with the public snapshot length.
  Check the new name and every changed field again after the rollback deadline.
- Silence, wrong ID and wrong path must each yield job 10 after about
  60 seconds and restore the original name. Controller expiry starts at
  dispatch, so the later firmware rollback cannot change that outcome.
- For a valid confirmation delayed until the firmware deadline, stop at
  the first expired tick while job 7 is still visible and deliver job 8.
  Check job 10 and the original hostname. The controller already issued
  confirmation and has no timely result, so it must remain uncertain.
  This tests mailbox arrival at the boundary. Scheduler dispatch may
  observe it on a subsequent tick.

Check scheduler flash job counts before reset and at readback. No save,
production transport, real enrollment, undo fault injection or hardware
qualification is covered.
