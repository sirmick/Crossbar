"""Exercise the firmware engine one cooperative step at a time."""
import ctypes as c
import hashlib
import os
from pathlib import Path
import subprocess
import tempfile
import unittest


class Digest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as directory:
            lib = Path(directory) / "digest.so"
            subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=c11", "-O2",
                            "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
                            Path(__file__).with_name("digest.c"), "-o", lib], check=True)
            cls.engine = c.CDLL(str(lib))
        cls.engine.digest_begin.argtypes = [c.c_void_p, c.c_uint16]
        cls.engine.digest_step.argtypes = [c.c_void_p]
        cls.engine.digest_begin.restype = cls.engine.digest_step.restype = c.c_uint8

    def check_message(self, msg):
        out = c.create_string_buffer(b"?" * 32, 32)
        self.assertEqual(self.engine.digest_begin(msg, len(msg)), 1)
        steps = ((len(msg) + 72) // 64) * 8
        for _ in range(steps - 1):
            self.assertEqual(self.engine.digest_step(out), 0)
            self.assertEqual(out.raw, b"?" * 32)
        self.assertEqual(self.engine.digest_step(out), 1)
        self.assertEqual(out.raw, hashlib.sha256(msg).digest())
        self.assertEqual(self.engine.digest_step(out), 0)

    def test_vectors(self):
        self.check_message(b"abc")
        data = bytes(range(256)) * 16
        for size in [*range(130), 511, 512, 513, 838, 4031, 4032, 4087, 4088, 4095, 4096]:
            with self.subTest(size=size):
                self.check_message(data[:size])

    def test_restart_and_rejection(self):
        out = c.create_string_buffer(32)
        for data, size in [(None, 1), (b"x", 4097), (b"x", 65535)]:
            self.assertEqual(self.engine.digest_begin(b"abc", 3), 1)
            self.assertEqual(self.engine.digest_step(out), 0)
            self.assertEqual(self.engine.digest_begin(data, size), 0)
            for _ in range(10):
                self.assertEqual(self.engine.digest_step(out), 0)
        self.assertEqual(self.engine.digest_begin(None, 0), 1)
        self.assertEqual(self.engine.digest_step(out), 0)
        self.check_message(b"restarted")


if __name__ == "__main__":
    unittest.main()
