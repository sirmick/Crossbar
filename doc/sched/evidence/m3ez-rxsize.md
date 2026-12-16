# M3EZR receiver and RAM trial size experiment

Measurement only on controller/m3e-size-rxsize against e3344ea4. The
retained prototype frees 38 banked bytes routed and 22 on Ethernet,
plus 4 XDATA bytes on each board. **SWGT024 routed bank 1 drops from
14 to 4 bytes free** with automatic placement. KeepLink routed goes
from 6 to 12 minimum. No variant provides comfortable expansion room.

## Compact full links

Free bytes B1/B2/B3 and their sum. K is KeepLink RTL8373 and S is
SWGT024 RTL8372. All links passed check-banks and the explicit 8x gate
with three bank warnings each. Only baseline S routed used the best-fit
fallback. No placement, layout, thresholds or features changed.

| RX | Board | e3344ea4 | Retained | Trial only plus receiver | With DHCP helper |
|---|---|---|---|---|---|
| routedram | K | 6/74/72 = 152 | 12/75/103 = 190 | 12/75/88 = 175 | 12/125/77 = 214 |
| routedram | S | 14/42/52 = 108 | 4/47/95 = 146 | 4/47/80 = 131 | 4/67/99 = 170 |
| l2ram | K | 286/206/237 = 729 | 292/242/217 = 751 | 292/242/213 = 747 | 237/207/283 = 727 |
| l2ram | S | 224/268/193 = 685 | 230/269/208 = 707 | 230/269/204 = 703 | 185/269/229 = 683 |

Common end (exclusive), bytes left to 0x3f80, direct/overlay/bit
storage and stack capacity are invariant within each profile across
boards and variants. XDATA is used bytes. Gate limits are 90/8/3,
120 minimum stack and 45056 maximum XDATA.

| RX | Common end / left | Direct/overlay/bit | Stack | XDATA baseline / retained / trial only plus receiver / with DHCP |
|---|---|---|---:|---|
| routedram | 0x3a23 / 1373 | 87/8/3 | 149 | 32174 / 32170 / 32172 / 32170 |
| l2ram | 0x39f2 / 1422 | 89/8/3 | 147 | 32170 / 32166 / 32168 / 32166 |

## Source choices and risks

- The smaller experiment shares the signed trial deadline check at
  send and confirmation, reads the stable cfg_rx_in.length directly
  and computes remaining OM comparison length once. The serialized
  descriptor must remain unchanged throughout cfg_rx_data, as required
  by M3EF. The OM config already fits the 16-bit cursor. No chunk,
  validation, duplicate, cancellation or state transition changes.
- The retained version also shares the routed retry/dally time test
  and makes the step result automatic. Each check still samples the
  clock separately in the original condition, including strict expiry
  at equality. In the KeepLink routed SDCC listing the two helpers add
  a nested LCALL around sched_ticks (2 return bytes). The result lives
  across the post-step retry check with two extra register pushes.
  Allow for 4 extra transient stack bytes there and call latency near
  a tick edge. On both boards and both transports, agent.asm also
  pushes ar7 and ar6 across the post-step eligible() call. These two
  bytes are live at a different point. Do not add them to the four
  above. Measure both paths when checking peak stack use.
- Factoring the DHCP readiness ternary in eligible and controller_udp
  into a static uint8_t function on top of the retained changes saved
  another 24 bytes routed but cost 24 on Ethernet. Dropped to avoid
  touching ordinary UDP operation and regressing Ethernet size.
- A separate object probe replacing the static block length with an
  automatic uint16_t saved 12 code bytes against baseline but added
  2 direct bytes on KeepLink routed. That spill would exceed the L2
  allowance if repeated there. Direct descriptor reads saved 8 code
  bytes with no direct growth. Compiler and placement effects make
  extrapolation to other builds unreliable.

## Reproduction and scope

Run from the repository root at the baseline and prototype separately.
Patched toolchain/sdcc-1397895099, SDCC 4.6.0 #16555. Build sequentially
because version.h is shared. For the smaller variant restore the original
receipt_tick and omit before_retry. For the DHCP variant use the retained
source plus the extraction above.

```bash
set -e
for rx in routedram l2ram; do
  for m in KEEPLINK_KP_9000_9XHPML_V1_2 SWGT024_V2_0_UNMANAGED; do
    flags=(MACHINE="$m" LAYOUT=compact OM_DBG=0 OM_HELP=0 DIGEST=1 OM_STRICT=1 RX="$rx" GIT_VERSION=e3344ea4)
    make -j4 "${flags[@]}"
    make "${flags[@]}" check-banks
    d="output/$m-compact-nohelp-nodbg-digest-1-strict-rx-$rx"
    python3 -B tools/resource_gate.py "$d" --baseline doc/sched/baseline/gate-8x.json
  done
done
make -C controller all test-import test-compile
make -j4 -C test -f om_strict.mk strict RX=1
make -j4 -C test test-ram-apply
make -j4 -C test build/test_om build/nohelp/test_om
(cd test && build/test_om && build/nohelp/test_om)
```

Controller build, 7 import and 5 compile tests passed. Sanitized host
receiver replay passed 108 vectors per board and 2 reduced-sector cases.
Host OM passed 1329 RAM trial, 1311 ordinary and 1282 no-help checks.
These cover the receiver and mock OM paths. Network callbacks were
compiled and linked only. No network, simulator timing or stack paint,
MIPS, physical switch, flash or deployment work. Before considering
integration, recheck placement at the intended version and exercise
both network fixtures under simulator load with stack paint and timing.
