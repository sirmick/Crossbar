"""Check the packed managed UI and optional rtlsim serial path. Run from root."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import zlib


def check_artifacts(image):
    base = image.parent
    raw = image.read_bytes()
    om = base / "om"
    blob = (om / "schema.bin").read_bytes()
    sidecar = json.loads((om / "schema-help.json").read_text())
    machine = sidecar["machine"]
    assert image.name.startswith("rtlplayground-" + sidecar["build"] + "-" + machine + "-")
    assert sidecar["sha256"] == hashlib.sha256(blob).hexdigest()
    assert sidecar["format"] == "OMS1" and blob[:4] == b"OMS1"
    assert len(raw) == 0x3a000 and raw[0x39dfc:].startswith((base / "default.cfg").read_bytes())
    assert raw.count(blob) == 1 and raw.index(blob) >= 0x28000
    assert raw.index(blob) + len(blob) <= 0x39dfc
    assert sidecar["objects"]["sys"]["fields"]["hostname"]["tip"]
    for o in sidecar["objects"].values():
        assert all(f["default"] is None for f in o["fields"].values() if f["type"] == "SECRET")
    app = zlib.decompress(raw[0x28000:], 31)
    assert app == (base / "html_min/app.js").read_bytes()
    assert b"var SCHEMA={" not in app and b"/schema.bin" in app
    assert not (base / "html_min/schema-help.json").exists()
    # Compare with the independent JS path, including this scheduler build.
    with tempfile.TemporaryDirectory() as tmp:
        ref = Path(tmp) / "reference.js"
        subprocess.run([sys.executable, "-B", "tools/om_gen.py", "-s", "schema", "-x",
                        "state_dbg.py", "-s", str(base / "sched/om"), "--js", str(ref)],
                       check=True, stdout=subprocess.DEVNULL)
        subprocess.run(["node", "test/test_om_resource.js", str(base), str(ref)], check=True)
    return machine, blob


def serial(image, machine, blob, ovs):
    sys.path.insert(0, str(ovs / "tests"))
    from rtlsim_ctl import Sim
    opts = dict(board=str(ovs / "boards" / (machine.lower() + ".json")),
                map=str(image.parent / "rtlplayground.map"), args=("--quiet",))
    with Sim(str(image), **opts) as sim:
        assert sim.run_until_uart(r"\n> $", max_ms=30000) is not None
        sim.run(10)
        sim.uart_read()
        assert sim.peek("om_data", len(blob)) == blob
        def command(keys, expected):
            sim.uart_write(keys + "\r")
            assert sim.run_until_uart(r"\nok\n\n\*?> $", max_ms=5000) is not None, keys
            sim.run(10)
            assert expected in sim.uart_text(), keys
        command("g\tsys.ho\t", "\nsys.hostname RTLPlayground-")
        command("get sys.\t\tled", " hostname  led  mac ")
        command("get port.2.storm.b\trate", "\nport.2.storm.bcast.rate ")
        command("get state.sy\tversion", "\nstate.sys.version ")
        command("dep\ts\t", "\ndeploy idle\n")
        command("set vlan.300.members 2-3", "\nok\n")
        command("get -c vlan.3\tmem\t", "\nvlan.300.members 2-3\n")
        command("discard", "\nok\n")
        command("get state.sched.overruns", "\nstate.sched.overruns 0\n")
    # Exercise the actual reset copy at its new source address. Only
    # the 512-byte factory area belongs in the erased startup sector.
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "factory.flash"
        app = image.read_bytes()
        path.write_bytes(app.ljust(2**21 if machine.startswith("KEEP") else 2**19, b"\xff"))
        with Sim(flash=str(path), **opts) as sim:
            assert sim.run_until_uart(r"\n> $", max_ms=30000) is not None
            sim.run(10)
            sim.uart_read()
            sim.uart_write("do sys.factory_reset\r")
            assert sim.run_until_uart("Written default config to flash", max_ms=5000) is not None
            sim.run(100)
            stored = path.read_bytes()
            assert stored[:len(app)] == app
            assert stored[0x7f000:0x80000] == app[0x39dfc:0x39ffc] + b"\xff" * 3584
    # Direct application boot bypasses the loader's outer CRC. Prove its
    # independent check runs before interpreting even one field offset.
    with tempfile.TemporaryDirectory() as tmp:
        bad = bytearray(image.read_bytes())
        bad[bad.index(blob) + 12] ^= 1
        path = Path(tmp) / "bad.bin"
        path.write_bytes(bad)
        with Sim(str(path), **opts) as sim:
            assert sim.run_until_uart("Schema CRC failed", max_ms=30000) is not None
            assert sim.peek("fl_kind", 1) == b"\0"
            sim.run(50)
            sim.uart_read()
            sim.uart_write(b"\x12\x12")
            assert sim.run_until_uart("Schema CRC failed", max_ms=30000) is not None
    print(machine, "boot, UART completion and CRC rejection passed")


def upgrade(previous, image, machine, ovs):
    """Boot an existing compact loader with a staged new application."""
    sys.path.insert(0, str(ovs / "tests"))
    from rtlsim_ctl import Sim
    assert previous.name.startswith("rtlplayground-boot-") and machine in previous.name
    assert previous.stat().st_size == 0x80000
    board = str(ovs / "boards" / (machine.lower() + ".json"))
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / "upgrade.flash"
        path.write_bytes(previous.read_bytes().ljust(2**21 if machine.startswith("KEEP") else 2**19, b"\xff"))
        def boot():
            return Sim(flash=str(path), board=board, args=("--quiet",))
        def cli(line):
            sim.uart_write(line + "\r")
            assert sim.run_until_uart(r"\nok\n\n\*?> $", max_ms=10000) is not None, line
            sim.run(10)
            return sim.uart_text()
        with boot() as sim:
            assert sim.run_until_uart(r"\n> $", max_ms=30000) is not None
            sim.run(10)
            sim.uart_read()
            cli("set sys.hostname previous")
            cli("set port.2.name bench")
            cli("apply")
            cli("save")
            assert "state.cfg.save done\n" in cli("get state.cfg.save")
        old = path.read_bytes()
        with path.open("r+b") as fh:
            fh.seek(0x40000)
            fh.write(image.read_bytes())
        with boot() as sim:
            assert sim.run_until_uart(r"\n> $", max_ms=120000) is not None
            sim.run(10)
            assert "Installed\n" in sim.uart_text()
            version = json.loads((image.parent / "om/schema-help.json").read_text())["build"]
            assert version in cli("get state.sys.version")
            assert "sys.hostname previous\n" in cli("get sys.hostname")
            assert "port.2.name bench\n" in cli("get port.2.name")
            assert "state.cfg.load.skipped 0\n" in cli("get state.cfg.load.skipped")
            assert "state.cfg.dirty off\n" in cli("get state.cfg.dirty")
        new = path.read_bytes()
        assert old[:0x4000] == new[:0x4000] and old[0x7f000:0x80000] == new[0x7f000:0x80000]
    print(machine, "staged upgrade retained loader and startup sector")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--ovs", type=Path, help="also run the serial checks in this rtlsim checkout")
    parser.add_argument("--upgrade-from", type=Path, help="previous same-board compact boot image")
    args = parser.parse_args()
    if args.upgrade_from and not args.ovs:
        parser.error("--upgrade-from needs --ovs")
    machine, blob = check_artifacts(args.image)
    if args.ovs:
        serial(args.image, machine, blob, args.ovs)
        if args.upgrade_from:
            upgrade(args.upgrade_from, args.image, machine, args.ovs)
