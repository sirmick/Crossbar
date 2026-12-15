"""Differential tests for a native or QEMU-hosted rtlpg-compile."""
from pathlib import Path
import random
import resource
import signal
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import rtlpg_client as rc

COMMAND = sys.argv[1:] or [HERE / "build/rtlpg-compile"]
KEEP = "KEEPLINK_KP_9000_9XHPML_V1_2"
SWGT = "SWGT024_V2_0_UNMANAGED"
SCHEMAS = {m: rc.Schema(board=rc.Board(m)) for m in (KEEP, SWGT)}


def declarations(s, defaults):
    """Cover every public field on every applicable instance."""
    special = {
        "mgmt.vlan": "2", "vlan.members": "1-4", "vlan.tagged": "1,3",
        "lag.members": None, "port.speed": "100m", "port.pvid": "2",
        "port.mtu": "1500", "stp.hello_s": "1", "stp.maxage_s": "18",
        "stp.fwd_delay_s": "14", "stp.port.priority": "240", "stp.lag.priority": "16",
    }
    for o in s.objs:
        if o.regname == "controller":
            continue
        for ix in ([(1,)] if o.regname == "vlan" else s.instances(o)):
            for f in o.cfields:
                t = f.typ
                if t.code == "SECRET" or not s.board.when(f.when, s.lport(o, ix)):
                    continue
                if defaults:
                    val = s.fmt(o, f, s.default(o, f, dict(o.entries).get(1)))
                elif o.regname + "." + f.name in special:
                    val = special[o.regname + "." + f.name] or str(ix[0]+1)
                elif t.code == "STR":
                    val = "x" * t.arg
                elif t.code == "ENUM":
                    val = next(w for w in reversed(t.words) if w != f.default)
                elif t.code == "FLAGS":
                    val = t.words[0]
                elif t.code == "BOOL":
                    val = "off" if f.default else "on"
                elif t.code.startswith("U"):
                    val = str(t.hi)
                else:
                    val = {"IPV4": "192.0.2.12", "MASK4": "255.255.240.0", "TZ": "-03:30",
                           "MAC": "02:12:34:56:78:ab", "PMASK": "1-3", "PORT": "6"}[t.code]
                yield "set " + s.path(o, ix, f) + " " + val


class Compiler(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.src = Path(tmp.name) / "config.om"
        self.dst = self.src.with_suffix(".bin")

    def run_tool(self, machine, result):
        proc = subprocess.run([*COMMAND, machine, self.src, self.dst],
                              capture_output=True, timeout=10)
        self.assertEqual(proc.returncode, result, proc.stderr)
        self.assertFalse(proc.stdout)
        for marker in (b"PRIVATE", b"Sanitizer", b"runtime error"):
            self.assertNotIn(marker, proc.stderr)

    def compare(self, machine, lines, eol="\n"):
        s = SCHEMAS[machine]
        expected = rc.txt2bin(s, lines)
        self.src.write_bytes((eol.join(lines)+eol).encode())
        self.run_tool(machine, 0)
        self.assertEqual(self.dst.read_bytes(), expected)
        self.assertEqual(self.dst.stat().st_mode & 0o777, 0o600)
        skipped = []
        rc.bin2txt(s, expected, secrets=False, skipped=skipped)
        self.assertEqual(skipped, [])

    def test_all_fields(self):
        for m, s in SCHEMAS.items():
            self.compare(m, list(declarations(s, True)))
            lines = list(declarations(s, False)) + ["set vlan.2.members all"]
            random.Random(123).shuffle(lines)
            self.compare(m, lines, "\r\n")
            self.compare(m, lines[::-1])
            dense = list(declarations(s, False))
            for v in range(2, 65):
                dense.extend(f"set vlan.{v}." + f for f in
                             ("members all", "tagged all", "name " + "x"*15))
            self.compare(m, dense)

    def test_keyed(self):
        for m, s in SCHEMAS.items():
            ports = s.board.fronts()
            self.compare(m, ["set vlan.4094.name ", "set vlan.50.members 1-3",
                             "set port.1.isolate 1-4,cpu", "set ntp.server ",
                             "set port.2.name Work  bench", "set ntp.timezone +05:45",
                             f"set port.{ports[-1]}.speed 10g"])
            self.compare(m, ["set mgmt.vlan 0", "del vlan.1"] +
                         [f"set port.{p}.pvid 0" for p in ports])
            self.compare(m, [f"set vlan.{v}.members all" for v in range(65, 1, -1)] +
                         ["set mgmt.vlan 2", "del vlan.1"] +
                         [f"set port.{p}.pvid 2" for p in ports])

    def test_import(self):
        root = self.src.parent
        device = root / "02abcd000001"
        device.mkdir(mode=0o700)
        key = device / "passkey"
        key.write_bytes(b"a"*32)
        key.chmod(0o600)
        raw = ["del vlan.1", "vlan.42.members 1-6", "vlan.99.name ", "mgmt.vlan 42",
               "port.1.name Work  bench", "ntp.server ", "port.1.isolate 1-3,cpu"]
        raw += [f"port.{n}.pvid 42" for n in range(1, 7)]
        subprocess.run([HERE / "build/rtlpg-import", root, "02:ab:cd:00:00:01"],
                       input=("\n".join(raw)+"\nok\n").encode(), check=True)
        self.src = device / "config.om"
        self.run_tool(SWGT, 0)
        expected = rc.txt2bin(SCHEMAS[SWGT], self.src.read_text().splitlines())
        self.assertEqual(self.dst.read_bytes(), expected)

    def test_short_write(self):
        self.compare(KEEP, ["set sys.led off"])
        original = self.dst.read_bytes()
        self.src.write_text("set sys.hostname replacement\n")

        def limit():
            signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
            resource.setrlimit(resource.RLIMIT_FSIZE, (8, 8))

        result = subprocess.run([*COMMAND, KEEP, self.src, self.dst],
                                preexec_fn=limit, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn(b"cannot publish", result.stderr)
        self.assertEqual(self.dst.read_bytes(), original)
        self.assertEqual(set(self.src.parent.iterdir()), {self.src, self.dst})

    def test_preserve(self):
        self.compare(KEEP, ["set sys.hostname original"])
        original = self.dst.read_bytes()
        bad = [
            "", " ", "save", "sys.led off", "set sys.reset on", "set state.port.1.link up",
            "set port.1.cabletest on", "set web.password PRIVATE",
            "set controller.passkey PRIVATE", "set controller.peer auto",
            "set controller.port 1", "set controller.address 192.0.2.1",
            "set sys.hostname bad name", "set sys.mac 01:02:03:04:05:06",
            "set port.1.name " + "a"*32, "set port.1.enabled 1", "set port.1.mtu 63",
            "set port.1.bw_in_kbps 4294967296", "set port.1.bw_out_kbps 17",
            "set port.1.storm.bcast.rate 1048576", "set port.1.duplex full",
            "set port.1.speed 5g", "set port.9.speed 10m", "set port.9.eee on",
            "set port.0.name x", "set port.10.name x", "set port.1.storm.bad.rate 2",
            "set mirror.port 10", "set mirror.enabled on", "set mirror.port 1\nset mirror.rx 1",
            "set vlan.0.name a", "set vlan.4095.members 2", "set vlan.2.members cpu",
            "set vlan.2.members 3-2", "set vlan.2.members 1-10", "set vlan.2.name 1",
            "set vlan.1.members 1\nset vlan.1.tagged 2", "set vlan.2.tagged 1",
            "del vlan.1", "del vlan.2 extra", "del port.1", "set vlan.1",
            "del vlan.2\nset vlan.2.name a", "set vlan.2.name a\ndel vlan.2",
            "set mgmt.vlan 3", "set port.1.pvid 3", "set mgmt.ip 256.0.0.1",
            "set mgmt.netmask 255.0.255.0", "set ntp.timezone +14:30",
            "set lag.1.hash none", "set lag.1.hash smac,", "set lag.5.mode off",
            "set lag.1.mode static\nset lag.1.members 1-2\nset port.1.pvid 0",
            "set lag.1.mode static\nset lag.1.members 1\nset lag.2.mode lacp\nset lag.2.members 1",
            "set stp.hello_s 10", "set stp.lag.1.priority 1",
            "set sys.led off\nset sys.led on", "set sys.led off\x00",
            "set port.1.name a\rb", "set port.1.name a\tb", 'set port.1.name "x"',
            "\n".join(f"set vlan.{v}.name x" for v in range(2, 66)),
        ]
        for item in bad:
            with self.subTest(item=item):
                self.src.write_bytes((item+"\n").encode())
                self.run_tool(KEEP, 1)
                self.assertEqual(self.dst.read_bytes(), original)
        for raw in (b"", b"set sys.led off", b"set port.1.name \xff\n"):
            self.src.write_bytes(raw)
            self.run_tool(KEEP, 1)
        for line in ("set port.7.name x", "set port.5.enabled on", "set vlan.1.members 1-7"):
            self.src.write_text(line+"\n")
            self.run_tool(SWGT, 1)
        self.src.write_text("set sys.led off\n")
        self.run_tool("unknown", 1)
        self.assertEqual(self.dst.read_bytes(), original)
        self.dst.unlink()
        self.dst.symlink_to(self.src)
        self.run_tool(KEEP, 1)
        self.assertTrue(self.dst.is_symlink())
        self.assertEqual(self.src.read_text(), "set sys.led off\n")


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
