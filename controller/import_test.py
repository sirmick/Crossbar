"""Local-only tests. Pass an alternate executable (optionally with QEMU) as argv."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os
import stat
import subprocess
import sys
import tempfile
import threading
import unittest

HERE = Path(__file__).resolve().parent
COMMAND = sys.argv[1:] or [HERE / "build/rtlpg-import"]
MAC = "02:AB:cd:00:00:01"
KEY = b"abcdef01" * 4
GOOD = b"port.1.name Lab uplink\nok\n"


def private(path, data):
    path.write_bytes(data)
    path.chmod(0o600)


class Import(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.device = self.root / "02abcd000001"
        self.device.mkdir(mode=0o700)
        self.key = self.device / "passkey"
        self.config = self.device / "config.om"
        self.mode = self.device / "mode"
        private(self.key, KEY)

    def invoke(self, data=GOOD, mac=MAC, root=None):
        result = subprocess.run([*COMMAND, root or self.root, mac], input=data,
                                capture_output=True, timeout=10)
        self.assertIn(result.returncode, (0, 1, 2))
        self.assertFalse(result.stdout)
        self.assertFalse(KEY in result.stderr or b"Lab uplink" in result.stderr)
        self.assertFalse(b"runtime error" in result.stderr or b"Sanitizer" in result.stderr)
        return result.returncode

    def reject(self, *args, **kwargs):
        self.assertNotEqual(self.invoke(*args, **kwargs), 0)
        self.assertFalse(os.path.lexists(self.config))
        self.assertFalse(list(self.device.glob(".import.*")))

    def test_exports(self):
        lines = [b"sys.hostname lab", b"sys.mac 02:12:34:56:78:90", b"del vlan.1",
                 b"vlan.4094.name ", b"vlan.4094.members 1-3,5,9", b"vlan.4094.tagged none",
                 b"mgmt.ip 192.0.2.1", b"ntp.timezone -03:30", b"web.session_timeout_s 60",
                 b"lag.4.hash spa,smac,dip", b"port.9.name Lab  uplink",
                 b"port.1.storm.umcast.rate 200", b"port.1.eee_speeds 100m,2g5",
                 b"stp.lag.2.edge auto", b"stp.port.9.filter on", b"mirror.port 9"]
        expected = b"".join((b"" if s.startswith(b"del ") else b"set ") + s + b"\n"
                            for s in lines)
        for mode in (None, b"l2", b"static", b"udp"):
            if mode:
                private(self.mode, mode)
            if mode == b"udp":
                private(self.root / "controller-id", b"\x02abcde")
            for newline in (b"\n", b"\r\n"):
                data = newline.join(lines + [b"ok", b""])
                self.assertEqual(self.invoke(data), 0)
                self.assertEqual(self.config.read_bytes(), expected)
                self.assertEqual(stat.S_IMODE(self.config.stat().st_mode), 0o600)
                self.config.unlink()

    def test_public_schema(self):
        examples = {
            "BOOL": "on", "IPV4": "192.0.2.1", "MASK4": "255.255.255.0",
            "TZ": "+05:30", "MAC": "auto", "PMASK": "1-3", "PORT": "2",
            "Enum(speed)": "2g5", "Enum(duplex)": "full", "Enum(ingress)": "all",
            "Enum(lldp)": "permit", "Enum(dst)": "eu", "Enum(mgmtmode)": "dhcp",
            "Enum(led)": "ports_off", "Enum(lagmode)": "lacp", "Enum(stpver)": "rstp",
            "Enum(stpcost)": "short", "Enum(stpbpdu)": "filter", "Enum(stpedge)": "off",
            "Enum(stpguard)": "root", "Enum(stpp2p)": "auto", "Enum(bwmode)": "drop",
            "Enum(sunit)": "kbps", "Flags(eee)": "1g,5g", "Flags(laghash)": "dip",
            "U8": "1", "U16": "100", "U32": "200",
        }
        lines = []
        for row in (HERE.parent / "schema/registry.txt").read_text().splitlines():
            if not row.startswith("field "):
                continue
            _, _, path, kind = row.split()
            if path.startswith("controller.") or kind.startswith("Secret"):
                continue
            parts = path.split(".")
            for index in reversed(range(len(parts)-1)):
                if parts[index] in ("vlan", "lag", "port"):
                    parts.insert(index+1, "1")
                elif parts[index] == "storm":
                    parts.insert(index+1, "bcast")
            value = "lab" if kind.startswith("Str") else examples[kind]
            lines.append((".".join(parts) + " " + value + "\n").encode())
        self.assertEqual(self.invoke(b"".join(lines) + b"ok\n"), 0)
        self.assertEqual(self.config.read_bytes(), b"".join(b"set " + line for line in lines))

    def test_bad_replies(self):
        for data in (b"", b"\n", b"ok\n", GOOD[:-1], GOOD[:-3], GOOD + GOOD,
                     GOOD + b"> ", GOOD + b"\n", b"get -s\n" + GOOD,
                     GOOD.replace(b"\n", b"\r"), GOOD.replace(b"ok", b"err get: bad"),
                     b"".join(b"vlan.%d.name TestNet\n" % i for i in range(1, 2001)) + b"ok\n"):
            self.reject(data)
        for line in (b"", b"ok", b"err get: bad", b"set sys.led off", b"del port.1",
                     b"del vlan.0", b"del vlan.4095", b"del vlan.01", b"del vlan.1.name",
                     b"del vlan.1 ", b"del vlan.1\nvlan.1.name Lab", b"sys.led on\nsys.led off",
                     b"port.1.name repeated", b"port.2.name", b"port.2.name ", b"port.*.name x",
                     b"port.1.storm.any.rate 3", b"port.1.speed full", b"lag.1.hash spa,spa",
                     b"stp.port.0.cost 0", b"stp.lag.5.enabled on", b"mgmt.ip 1.2.3.256",
                     b"vlan.2.members 1-2,", b"port.1.mtu 65536", b"port.1.mtu  2",
                     b"port.2.name " + b"x"*129, b"port.2.name x\x00y", b"port.2.name x\ry",
                     b"port.2.name x\ty", b"port.2.name x\xff", b'port.2.name "x"',
                     b"port.2.name a\\b", b"sys.reset now", b"ntp.sync now", b"state.cfg.format ok"):
            self.reject(GOOD[:-3] + line + b"\nok\n")

    def test_secrets(self):
        paths = ["future.token", "port.1.secret", "web.Password", "controller.accept",
                 "state.controller.peer", "foo.password", "web.password.extra"]
        for row in (HERE.parent / "schema/registry.txt").read_text().splitlines():
            if row.startswith("field "):
                _, _, path, kind = row.split()
                if path.startswith("controller.") or kind.startswith("Secret"):
                    paths.append(path)
        for path in paths:
            for secret in (b"a", KEY):
                self.reject(GOOD[:-3] + path.encode() + b" " + secret + b"\nok\n")

    def test_registry(self):
        for mac in ("00:00:00:00:00:00", "01:ab:cd:00:00:01", MAC+" ", MAC[1:], MAC.replace(":", "/")):
            self.reject(mac=mac)
        alias = self.root / "alias"
        alias.symlink_to(self.root)
        self.reject(root=alias)
        self.reject(root=str(alias) + "/")
        self.reject(root=self.root / "missing")
        self.assertFalse((self.root / "missing").exists())
        self.reject(mac="02:00:00:00:00:02")
        self.assertFalse((self.root / "020000000002").exists())
        for path in (self.root, self.device, self.key):
            original = stat.S_IMODE(path.stat().st_mode)
            path.chmod(original | 0o040)
            self.reject()
            path.chmod(original)
        self.key.unlink()
        self.reject()
        for key in (KEY.upper(), KEY[:-1], KEY+b"\n", KEY[:-1]+b"\0"):
            private(self.key, key)
            self.reject()
        private(self.key, KEY)
        for path in (self.device / "pending", self.device / "discovered", self.mode, self.key):
            path.unlink(missing_ok=True)
            path.symlink_to("missing")
            self.reject()
            path.unlink()
            private(path, KEY)
            if path != self.key:
                self.reject()
                path.unlink()
        for mode in (b"", b"l2\n", b"staticX", b"udp\x00", b"unknown", b"udp"):
            private(self.mode, mode)
            self.reject()
        for identity in (b"abc", b"\x03abcde"):
            private(self.root / "controller-id", identity)
            self.reject()
        self.mode.unlink()
        real = self.device.rename(self.root / "real")
        self.device.symlink_to(real)
        self.reject()

    def test_existing(self):
        private(self.config, b"operator edit\n")
        inode = self.config.stat().st_ino
        self.assertEqual(self.invoke(), 1)
        self.assertEqual(self.config.stat().st_ino, inode)
        self.assertEqual(self.config.read_bytes(), b"operator edit\n")
        self.config.unlink()
        for target in ("passkey", "missing"):
            self.config.symlink_to(target)
            self.assertEqual(self.invoke(), 1)
            self.assertTrue(self.config.is_symlink())
            self.config.unlink()
        self.assertEqual(self.key.read_bytes(), KEY)
        self.assertFalse((self.device / "missing").exists())

    def test_concurrent(self):
        gate = threading.Barrier(12)

        def attempt(i):
            line = b"sys.hostname switch%d\n" % i
            gate.wait(timeout=10)
            return self.invoke(line + b"ok\n"), b"set " + line

        with ThreadPoolExecutor(12) as pool:
            results = list(pool.map(attempt, range(12)))
        winners = [data for status, data in results if status == 0]
        self.assertEqual(winners, [self.config.read_bytes()])
        self.assertEqual(set(self.device.iterdir()), {self.config, self.key})


if __name__ == "__main__":
    unittest.main(argv=sys.argv[:1])
