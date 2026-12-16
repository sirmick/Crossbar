"""Synthetic NOR request consumer for the isolated SDCC cost probe."""
import ctypes as c
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[3]
sys.path.insert(0, str(HERE.parent))
from journal import BLANK, HOME, Journal, Write
from test_journal import BOARDS, SMALL, initial, records

(IDLE, HASH, CHECK_EMPTY, STAGE, VERIFY_STAGE, MARK, VERIFY_MARKED,
 ERASE_HOME, CHECK_HOME_EMPTY, COPY_HOME, VERIFY_HOME, RETIRE,
 CHECK_RETIRED, DONE, FAULT) = range(15)
OK, WAIT, ERROR = range(3)


class Redo(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with tempfile.TemporaryDirectory() as d:
            lib = Path(d) / "mock.so"
            subprocess.run([os.getenv("HOSTCC", "cc"), "-std=c11", "-O2", "-Wall",
                            "-Wextra", "-Werror", "-shared", "-fPIC", "-I", ROOT,
                            "-I", HERE, ROOT / "crypto/digest.c", "-x", "c", "-",
                            "-o", lib], check=True, text=True, input="""
#include "redo.c"
uint8_t image[4096];
void fresh_fixture(void) { phase = IDLE; }
""")
            cls.mock = c.CDLL(str(lib))
        cls.mock.redo_step.argtypes = [c.c_uint8]
        cls.mock.redo_begin.argtypes = [c.c_uint16, c.c_uint8]
        cls.mock.redo_step.restype = cls.mock.redo_begin.restype = c.c_uint8
        cls.image = (c.c_uint8 * 4096).in_dll(cls.mock, "image")
        cls.offset = c.c_uint16.in_dll(cls.mock, "redo_offset")
        cls.fixtures = {size: records(board) for size, board in BOARDS.items()}

    def run_save(self, size, old, new, fail=None, dirty=False, lost_marker=False):
        j = Journal(size, 0x7e000 if size == SMALL else 0x100000, 1)
        flash = initial(j, old)
        if dirty:
            flash[j.meta] = BLANK[:-1] + b'\x00'
        target = new.ljust(4096, b'\xff')
        packed = target[:4063] + hashlib.sha256(target[:4063]).digest()
        self.image[:] = target
        step = self.mock.redo_step
        begin = self.mock.redo_begin
        self.assertEqual(begin(len(new), 1), 1)
        self.assertEqual(begin(len(new), 1), 0)
        phase = HASH
        for _ in range(512):
            self.assertEqual(phase, HASH)
            phase = step(OK)
        expected = initial(j, old)[HOME]
        for op in range(CHECK_EMPTY, DONE):
            single = op in (ERASE_HOME, RETIRE, MARK)
            for pos in ([4095 if op == MARK else 0] if single else range(0, 4096, 64)):
                self.assertEqual((phase, self.offset.value), (op, pos))
                self.assertEqual((step(WAIT), self.offset.value), (op, pos))
                addr = HOME if ERASE_HOME <= op <= VERIFY_HOME else j.meta
                end = min(pos + 64, 4095 if op == STAGE else 4096)
                chunk = bytes(self.image[pos:end])
                result = OK
                if op == fail:
                    result = ERROR
                elif op in (STAGE, MARK, COPY_HOME):
                    Write(addr, chunk, pos).apply(flash)
                    if op == MARK:
                        expected = target
                elif op in (ERASE_HOME, RETIRE):
                    Write(addr, BLANK, erase=True).apply(flash)
                else:
                    if op in (CHECK_EMPTY, CHECK_HOME_EMPTY, CHECK_RETIRED):
                        chunk = BLANK[pos:end]
                    if flash[addr][pos:end] != chunk:
                        result = ERROR
                if op == VERIFY_STAGE:
                    self.assertTrue(flash[addr] == packed + b'\xff')
                if op == MARK and result == OK:
                    self.assertTrue(flash[addr] == packed + b'\x00')
                self.assertTrue(j.startup(flash) == expected)
                if lost_marker and op == MARK:
                    # The byte reached NOR, but the caller lost completion.
                    self.assertEqual(result, OK)
                    self.assertTrue(flash[HOME] == initial(j, old)[HOME])
                    self.assertEqual((step(ERROR), step(OK), begin(len(new), 1)),
                                     (FAULT, FAULT, 0))
                    self.assertTrue(j.startup(flash) == target)
                    for write in j.recover(flash):
                        write.apply(flash)
                    self.assertTrue(flash == initial(j, new))
                    return
                phase = step(result)
                if result == ERROR:
                    self.assertTrue(op == fail or (dirty and op == CHECK_EMPTY and pos == 4032))
                    self.assertEqual((phase, step(OK), begin(len(new), 1)), (FAULT, FAULT, 0))
                    return
        self.assertFalse(dirty or fail or lost_marker)
        self.assertTrue(flash == initial(j, new))
        self.assertEqual((phase, step(OK)), (DONE, DONE))

    def test_saves(self):
        self.mock.fresh_fixture()
        for size, (old, new, released, reset) in self.fixtures.items():
            for before, after in ((old, new), (new, released), (released, reset),
                                  (reset, b'\x00RC1' + b'x' * 4059)):
                self.run_save(size, before, after)

    def test_lost_marker_completion(self):
        for size, (old, new, _, _) in self.fixtures.items():
            with self.subTest(size=size):
                self.mock.fresh_fixture()
                self.run_save(size, old, new, lost_marker=True)

    def test_refusals(self):
        self.mock.fresh_fixture()
        for length, qualified in ((7, 1), (4064, 1), (8, 0), (8, 2)):
            self.assertEqual(self.mock.redo_begin(length, qualified), 0)
            self.assertEqual(self.mock.redo_step(OK), IDLE)
        for size, (old, new, _, _) in self.fixtures.items():
            self.mock.fresh_fixture()
            self.run_save(size, old, new, dirty=True)
            for op in range(CHECK_EMPTY, DONE):
                self.mock.fresh_fixture()
                self.run_save(size, old, new, fail=op)


if __name__ == "__main__":
    unittest.main()
