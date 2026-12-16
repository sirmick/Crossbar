# M3EUB offline startup and recovery

Run from the repository root with the patched SDCC and a trusted local
rtlsim checkout supporting control mode. The test accepts one compact
application with its adjacent rtlplayground.map and sched/sched_gen.h.
Use `--ovs PATH` to override /home/mick/src/ovs-rtlpg. No root, NIC,
daemon, loader or physical switch participates.

```bash
set -e
for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0)
    make -j4 "${flags[@]}"
    image=$(make -j4 -s "${flags[@]}" --eval='print-app: ; @echo $(BUILDDIR)/rtlplayground-$(FILENAME_EXTENSION).bin' print-app)
    python3 -B controller/save_boot_test.py "$image"
done
```

For each integrated save profile append `DIGEST=1 OM_STRICT=1 RX=l2ram SAVE=sim`
or `DIGEST=1 OM_STRICT=1 RX=routedram SAVE=sim` inside the flags array.
For split builds pass the absolute application path directly. Existing
RAM trial images reject CLI save and are excluded.

The harness creates a private temporary flash from the application and
erased bytes. It pins the compact factory RC1 to the three project
management settings. The CPU receives an ephemeral static binding and a
hostname over UART. Ordinary CLI apply and save generate both valid
startup fixtures. Each save must report done and clean, have a valid RC1
CRC and leave bytes outside the startup sector unchanged. After each
sim.reset() the controller remains absent. The expected status is
`connecting` because no ACK has ever arrived. The OM copies must agree
and retain the binding across the single hostname change.

| Startup at 0x7f000 | Expected state.cfg.format | Expected settings |
| --- | --- | --- |
| Complete old or new save | ok | Corresponding hostname and binding |
| Interrupted record programming | blank | Factory, unbound |
| Erased sector | blank | Factory, unbound |
| First four header bytes only, records intact | bad | Factory, unbound |
| One flipped CRC bit, records intact | bad | Factory, unbound |

The interrupted run starts from the old save. After FL_SAVE advances
fl_addr into the new records, powercut() restarts the simulated CPU.
The test checks for a partial prefix of the new records and an erased
header. The ordinary writer programs the header last. Boot classifies
an erased first byte as blank even with programmed records behind it.

On every boot the test waits for a UART prompt, checks the version,
samples idle flash counters and (on save profiles) zero sim_job and
sim_result over 1.2 simulated seconds, then checks CLI and OM state and
the complete flash contents. Fallback must match the initial factory
configuration, with dirty running state, no binding and searching status.
Each injected erased, torn-header or CRC case must remain byte-identical
until explicit CLI save, then yield the factory RC1 and reboot cleanly.

This samples one timed cut in rtlsim and specific damaged sectors.
It provides no atomicity guarantee, retention guarantee for enrollment
after damage, hardware qualification, or evidence of managed confirmation
or job 12. The serial test never dispatches a managed job.

Both ordinary compact applications at 5762dbb3 passed the matrix on
KeepLink RTL8373 (2 MiB) and SWGT024 RTL8372 (512 KiB). Ordinary builds
lack sim_job and sim_result, so only the save profiles check those symbols.
