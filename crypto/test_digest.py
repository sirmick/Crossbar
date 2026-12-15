"""Check synchronous and sliced SHA-256 against hashlib."""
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
            root = Path(__file__).resolve().parents[1]
            subprocess.run([os.environ.get("HOSTCC", "cc"), "-std=c11", "-O2",
                            "-Wall", "-Wextra", "-Werror", "-fPIC", "-shared",
                            root / "crypto/digest.c", root / "controller/sha256.c",
                            "-o", lib], check=True)
            cls.engine = c.CDLL(str(lib))
        cls.engine.sha256.argtypes = [c.c_void_p, c.c_size_t, c.c_void_p]
        cls.engine.sha256.restype = None
        cls.engine.digest_begin.argtypes = [c.c_void_p, c.c_uint16]
        cls.engine.digest_step.argtypes = [c.c_void_p]
        cls.engine.digest_begin.restype = cls.engine.digest_step.restype = c.c_uint8

    def check_host(self, msg):
        out = c.create_string_buffer(32)
        self.engine.sha256(msg, len(msg), out)
        self.assertEqual(out.raw, hashlib.sha256(msg).digest())

    def test_host_lengths(self):
        # M3D checksum covers 108 bytes of metadata plus up to 4096 bytes.
        data = bytes(range(256)) * 257
        for size in (4097, 4204, 8192, 65535, 65536, 65537):
            with self.subTest(size=size):
                self.check_host(data[:size])
        self.check_host(b"a" * 1_000_000)

    def check_message(self, msg):
        self.check_host(msg)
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
