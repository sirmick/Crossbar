# The CLI: get, set, apply, save

The serial console and the web (`POST /cli`, doc/api.md) take the same lines.
The configuration, the switch's state and its actions are one tree of paths:
`port.3.speed` (config), `state.port.3.speed` (state), `do port.3.cabletest`
(an action). Every line is a verb and a path. Its output ends with one status
line: `ok`, or `err <path>: <reason>`.

```
> get port.3
port.3.name uplink
port.3.enabled on
port.3.speed auto
...
ok
> set port.3.pvid 5000
err port.3.pvid: 0-4094
```

## The verbs

| Verb | Does |
|---|---|
| `get [path]` | Every field under the path, from running (what the switch does now). No path: the top-level names. `get -c path`: from the candidate. `get -d [path]`: only what differs from the default. `get -s`: the saved config without secrets or the controller binding. `get -a path`: the bulky objects too (below). |
| `set path value` | Changes the candidate. A wildcard index sets every instance: `set port.*.eee off`. `set path` alone empties a text field (`set sys.hostname`: derived again). The value's type and range are checked at once. |
| `del path` | A field back to its default, in the candidate. |
| `diff` | The candidate against running: `- path old` and `+ path new` lines. `diff -s`: running against saved (what `save` would write). |
| `apply [seconds]` | Checks the whole candidate, then makes it running, object by object. With seconds: a confirm window (below). |
| `confirm` | Keeps a change applied with a window. |
| `discard` | Candidate back to running. |
| `load saved\|default` | Replace the candidate with saved settings or defaults (see ownership below), then `diff`, `apply`. |
| `save` | Running to flash. Refused while the candidate differs (`err save: apply or discard first`) or a window is open. |
| `do path [arg]` | An action, now: `do sys.reset`, `do sys.factory_reset`, `do port.3.cabletest`, `do mgmt.dhcp_renew`, `do ntp.sync`, `do sched.clear`, `do l2.delete K`, `do dns.lookup NAME`. |

A `set` changes nothing on the switch until `apply`, and nothing survives a
restart until `save`. The prompt shows the state: `*>` while the candidate has
changes (`state.cfg.pending` counts them), and `[confirm N]` while a window
runs. There's one candidate, shared by the console and every web session.

### Bulky objects

Two state objects are large: the MAC table, `state.l2` (one entry per MAC the
switch has learned, thousands on a busy network), and the hardware counters,
`state.port.N.mib` (55 per port). A `get` of a path above one of them leaves
it out and prints a hint instead, so `get state` stays a snapshot of a
couple of seconds on the console:

```
state.l2: not shown, get state.l2
state.port.N.mib: not shown, get state.port.N.mib
```

Name it to see it: `get state.l2`, `get state.port.3.mib`. On the serial
console, `get state.l2` prints a page of 64 entries and then how to see the
next (`more: get state.l2.K-`); over the web it prints them all. `get -a`
takes everything as before: `get -a state`, and `get -a state.l2` whole on
the console too.

## Values

`on`/`off`; decimal numbers (range checked: the error gives the range); one
word of a list (the error lists the words); `a.b.c.d` addresses; text to the
end of the line, printable, without `"` or `\`; port lists as front-panel
numbers, `1-4,9`, `none`, `all`, and `cpu` where a field allows it. A Secret
(`web.password`) is set like text, and `get` prints it as `*`.

## The confirm window

`apply 60` applies, then waits up to 60 s for `confirm`. Without it the switch
goes back to what it had, by itself. Use it for any change that can cut you off:
the management address or VLAN (`mgmt.*`), your own port, isolation of the
CPU. `state.cfg.confirm_s` counts down; `state.cfg.apply` says `confirm` while
it waits, then `done`, or `rolled_back`. A reset during the window boots the
saved config, which is why `save` waits for the window to close.

```
> set mgmt.ip 192.168.10.20
> apply 60
ok
                  (reconnect to 192.168.10.20 within 60 s)
> confirm
ok
> save
ok
```

## Save, load, the factory default

The saved config is the fields that differ from the default, as binary
records in one flash sector. The text export from `get -s` omits secrets and
the controller binding. To restore ordinary settings, run `load default`,
replay the exported fields with `set` and any `del vlan.N` lines as written,
then review `diff`, `apply` and `save`.

- On an enrolled switch, even offline, `load default` keeps the running
  controller binding and web password. It replaces pending edits, including
  a staged release. On an unowned switch it loads all defaults.
- To release ownership locally, finish or discard pending changes, then run
  `do controller.release`, `apply` and `save`. The web password stays in place.
- `do sys.factory_reset` and the factory reset button procedure write the
  full factory configuration and reset the switch. This clears enrollment
  and restores the factory web password with the stock image.
- `load saved` + `apply` drops unsaved changes.
- The factory default is the board's `config.txt` at build time (the address
  192.168.10.247/24, gateway .10.1), over the schema's defaults. A switch whose
  saved sector is blank, bad, or old text from firmware before the object
  model boots on it (`state.cfg.format` says which). An old switch keeps its
  config across the update only through `tools/fwupdate.py`, which converts
  it (doc/automation.md).

## The web UI's CLI page

The CLI page is this console in the browser: the same lines over `POST /cli`,
the same prompt (`*>`, `[confirm N]`), Up and Down for the history, and Tab
completion done in the page from the schema the UI carries (the verbs, paths
a segment at a time, ports, VLANs, an enum's words after `set`; a second Tab
lists the choices). Its Startup configuration tab shows `get -s`: edit it,
load a file, or download it; Load into candidate sends `load default` and
each line as a `set`, shows what was refused and the `diff`, and Apply and
Save in the top bar make it running and saved.

## Managed deployment

Only the [managed build](../controller/managed.md) accepts `deploy` on
the serial console. Save the local enrollment and resolve local edits
first. Arm the exact publication on the controller before issuing
`deploy`. An initial `ok` means the request was accepted. Check
`deploy status` after settlement and verify `get state.cfg`.
Ordinary `apply` and `save` remain local.

## Serial editing

Use Left and Right to move, Backspace to erase the previous character and
Delete to erase the next one. The managed builds ending in `-s-managed`
also complete verbs and path segments at the end of the line. Try
`get sys.ho<Tab>` or `get port.2.storm.b<Tab>`. A second Tab after an
ambiguous prefix lists candidates. Values are left alone. Completion
is unavailable while OM or a managed deployment is busy. A bell
means the line could not be extended. Up and Down remain disabled on
serial. The browser CLI retains its own completion and history.

## Help

`h`, `help` and `?` are one command. Alone, one line per verb. With a path
(`help port.2.speed`), the object's tip and one line per field; `help -a`,
every path (the web UI's Schema page reads it). The lines have a fixed format other tools parse, after a first
`help 1` line naming its version:

```
<path> <type> <form> [default <v>] [unit <u>] "<tip>"
port.*.speed enum auto|10m|100m|1g|2g5|5g|10g default auto "Auto, or forced; 5g/10g on 10G ports only"
```

English only. An image built with `OM_HELP=0` has no help (3.5 KB of text
in flash outside the banks, 0.9 KB of code): `help` answers
`err help: not in this build`.

## What is on the model

Everything you configure: `sys` (hostname, LEDs, MAC), `mgmt` (address, mode,
VLAN), `dns`, `ntp`, `syslog`, `web` (password, session timeout), `vlan.V`
(name, members, tagged), `lag.L` (mode off/static/lacp, members, hash), `stp`
with `stp.port.N` and `stp.lag.L`, `igmp`, `lldp`, `loop`, `mirror`, `port.N`
(name, enabled, speed (an SFP cage's too), duplex, mtu, pvid, ingress, ingress
filter, LLDP, EEE and its speeds, isolation, bandwidth limits) and
`port.N.storm.T` (storm control); and every `state.*` path, `state.sched`'s
runs a second (`.rate`) and `state.sched.load` among them. The switch's MAC
is `sys.mac` (`auto`: the board's own; `state.sys.mac` the one in use): set
it with a confirm window (`apply 60`), since your host's ARP entry for the
switch goes stale.

`dns lookup <name>` is `do dns.lookup <name>` (the answer in `get
state.dns.lookup`). `l2 forget` is `do l2.flush` (it flushes the
learned MAC entries; the table itself is `get state.l2`), and `do l2.delete K` deletes entry K. The debugging
tools stay: `regget`, `regset`, `phyget`, `physet`, `sdsget`, `sdsset`,
`leds`, `flash`; `sds`, `gpio` and `igmp show` are `get state.dbg` (the SerDes
modes, the GPIO inputs, each port's IGMP_PORT_CFG, as raw words). An image
built with `OM_DBG=0` (for release) has none of them: they answer
`Error: Unknown command`. `leds` also needs `OM_DBG_LEDS=1` (off by default:
its dump is 2.5 KB and one long step). Removed, with no command:
`ip`, `gw`, `netmask`, `hostname`, `passwd`, `session`, `led`, `ntp ...`,
`syslog ...`, `dns server`, `pvid`, `ingress`, `isolate`, `eee`, `mtu`,
`port N ...`, `reset`, `health`, `history`, `time`, `version`. Use their
paths, or `get state.sys` for the version. Any other word: `Error: Unknown command`.
