# M3EA serial RAM trial

Run `make -j4 -C controller test-apply-bridge` for standalone checks.
The host-only shared object exposes [apply.c](apply.c) to Python without
duplicating the publication layout. Eligibility is synthetic. Each fresh
controller fixture publishes revision 1 in memory. Only an explicit start
allows job 6. The public RC1 must decode to just a hostname change. The
factory VLAN records remain at defaults. No arbitrary input is accepted.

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
synthetic Ethernet trial. After job 7 verify the new hostname. Only a
matching attempt and path accepted by apply_response can issue job 8.

- Reboot during the trial must restore the original hostname and leave
  the mailbox idle. The controller marks the attempt uncertain.
- Confirmation must report job 9 with the factory fixture's merged length.
  Check the new name again after the rollback deadline.
- Silence, wrong ID and wrong path must each yield job 10 after about
  60 seconds and restore the original name. Controller expiry starts at
  dispatch, so the later firmware rollback cannot change that outcome.

Check scheduler flash job counts before reset and at readback. No save,
production transport, real enrollment, undo fault injection or hardware
qualification is covered.
