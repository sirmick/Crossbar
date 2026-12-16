"""Run directly from the checkout. All state is synthetic and in memory."""
import sys
import unittest
from pathlib import Path

from journal import BLANK, HOME, SECTOR, Journal, Write

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
import layout
import rtlpg_client as codec

COMPACT = layout.read("-DLAYOUT_COMPACT")
STANDARD = layout.read("")
SMALL, LARGE = 512 << 10, 2 << 20
BOARDS = {SMALL: "SWGT024_V2_0_UNMANAGED", LARGE: "KEEPLINK_KP_9000_9XHPML_V1_2"}
# Counterfactual only on SMALL. Requires retiring loader staging.
BASE = {SMALL: COMPACT["LDR_STAGE"], LARGE: 0x100000}


def finish(flash, steps):
    for step in steps:
        step.apply(flash)


def initial(j, old):
    return {j.payload: BLANK, j.meta: BLANK, HOME: old.ljust(SECTOR, b'\xff')}


def records(board):
    schema = codec.Schema(board=codec.Board(board))
    login = ["web.password synthetic"]
    local = login + ["controller.passkey " + "a" * 32, "controller.address 192.0.2.1",
                     "controller.peer 02:00:00:00:00:01"]
    return [codec.txt2bin(schema, lines) for lines in (
        local + ["sys.hostname old"], local + ["sys.hostname new", "port.1.mtu 1500"],
        login + ["sys.hostname new", "port.1.mtu 1500"], [])]


class Replacement(unittest.TestCase):
    def check_cuts(self, j, old, new):
        flash = initial(j, old)
        expected = flash[HOME]
        target = new.ljust(SECTOR, b'\xff')
        for step in j.replace(flash, new):
            for count in range(len(step.data) + 1):
                cut = flash.copy()
                step.apply(cut, count)
                if step.address == j.meta and step.offset == SECTOR - 1 and count:
                    expected = target
                # Compare the whole local record, including protected fields.
                self.assertTrue(j.startup(cut) == expected)
                finish(cut, j.recover(cut))
                self.assertTrue(cut == initial(j, expected))
            step.apply(flash)
        self.assertTrue(flash == initial(j, target))

    def test_replace_release_and_reset(self):
        for size, board in BOARDS.items():
            old, new, released, factory = records(board)
            for sectors in (1, 2):
                j = Journal(size, BASE[size], sectors)
                for before, after in ((old, new), (new, released), (new, factory)):
                    self.check_cuts(j, before, after)

    def test_capacity_and_repeated_interruption(self):
        for size in BOARDS:
            for sectors in (1, 2):
                j = Journal(size, BASE[size], sectors)
                target = b'b' * j.limit
                self.check_cuts(j, b'a' * SECTOR, target)
                flash = initial(j, b'a' * SECTOR)
                for invalid in (b'', target + b'x'):
                    with self.assertRaises(ValueError):
                        next(j.replace(flash, invalid))
                for step in j.replace(flash, target):
                    step.apply(flash)
                    if step.address == HOME:
                        break
                for count in (100, 50, 32, 1):
                    with self.assertRaises(ValueError):
                        next(j.replace(flash, target))
                    next(j.recover(flash)).apply(flash, count)
                    self.assertTrue(j.startup(flash) == target.ljust(SECTOR, b'\xff'))
                finish(flash, j.recover(flash))
                self.assertTrue(flash == initial(j, target))

    def test_recut_retirement_and_reuse(self):
        for size in BOARDS:
            for sectors in (1, 2):
                j = Journal(size, BASE[size], sectors)
                flash = initial(j, b'a' * SECTOR)
                target = b'b' * j.limit
                clean = initial(j, target)
                following = b'c' * j.limit
                retired = []
                for step in j.replace(flash, target):
                    if step.erase and step.address != HOME:
                        retired.append(step.address)
                        for prefix in range(SECTOR + 1):
                            cut = flash.copy()
                            step.apply(cut, prefix)
                            self.assertTrue(j.startup(cut) == clean[HOME])
                            # Recut the first remaining erase at 4075 bytes
                            # (inside the digest when erasing metadata).
                            if cut != clean:
                                retry = next(j.recover(cut))
                                self.assertTrue(retry.erase and retry.address != HOME)
                                retry.apply(cut, 4075)
                                self.assertTrue(j.startup(cut) == clean[HOME])
                            finish(cut, j.recover(cut))
                            self.assertTrue(cut == clean)
                            finish(cut, j.replace(cut, following))
                            self.assertTrue(cut == initial(j, following))
                    step.apply(flash)
                self.assertEqual(retired, [j.meta] if sectors == 1 else [j.meta, j.payload])

    def test_failed_readback(self):
        j = Journal(LARGE, BASE[LARGE], 2)
        for fail in range(5):  # data, digest, commit, home erase, home program
            flash = initial(j, b'old')
            with self.assertRaises(IOError):
                for i, step in enumerate(j.replace(flash, b'new')):
                    if i != fail:
                        step.apply(flash)
            finish(flash, j.recover(flash))
            self.assertTrue(flash == initial(j, b'old' if fail < 3 else b'new'))

    def test_geometry(self):
        c = COMPACT
        self.assertEqual((c['CONFIG_LEN'], c['CONFIG_START']), (SECTOR, HOME))
        # UPDATE_PROGRESS is not exported by tools/layout.py.
        bounds = [0, c['IMAGE_SIZE'], c['LDR_DATA_END'], c['FIRMWARE_UPLOAD_END'],
                  c['LDR_STAGE'] + c['LDR_LOADER_LEN'], HOME, HOME + SECTOR]
        self.assertEqual(bounds[1], c['LDR_DATA'])
        self.assertEqual(bounds[2], c['UPLOAD_START'])
        self.assertEqual(bounds[3], c['LDR_STAGE'])
        self.assertEqual(bounds[-1], SMALL)
        self.assertEqual([b - a for a, b in zip(bounds, bounds[1:])],
                         [n * SECTOR for n in (58, 6, 58, 4, 1, 1)])
        self.assertLessEqual(STANDARD['FIRMWARE_UPLOAD_END'], BASE[LARGE])
        self.assertLessEqual(c['MDATA_START'] + c['MDATA_LEN'], BASE[LARGE])
        self.assertGreater(c['LDR_ALIAS_HIGH'], LARGE)
        for size, address in ((SMALL, BASE[LARGE]), (LARGE, HOME),
                              (SMALL, 1), (1 << 20, BASE[SMALL])):
            with self.assertRaises(ValueError):
                Journal(size, address, 2)

    def test_in_place_and_pre_application_writers(self):
        self.assertEqual(COMPACT['UPLOAD_START'] + 0x4000, 0x44000)
        for size in BOARDS:
            old, new, _, factory = records(BOARDS[size])
            # Test packed redo at both proposed addresses alongside the earlier
            # two-sector counterexamples in staging and upper flash.
            packed = HOME - SECTOR if size == SMALL else BASE[LARGE]
            for address, sectors in ((packed, 1), (0x44000, 2),
                                     (COMPACT['LDR_STAGE'], 2), (BASE[LARGE], 2)):
                if address >= size:
                    continue
                j = Journal(size, address, sectors)
                flash = initial(j, old)
                for step in j.replace(flash, new):
                    step.apply(flash)
                    if step.address == HOME:
                        break
                self.assertEqual(flash[HOME], BLANK)  # in-place or legacy boot loses both
                reset = flash.copy()
                Write(HOME, factory).apply(reset)  # unaware reset while redo is pending
                finish(reset, j.recover(reset))
                self.assertTrue(reset == initial(j, new))  # resurrected ownership
                # XMODEM abort after first erase at +16 KiB, then separately
                # consider a full compact application + appended loader.
                for end in (0x45000, COMPACT['LDR_STAGE'] + COMPACT['LDR_LOADER_LEN']):
                    interrupted = flash.copy()
                    for sector in range(COMPACT['UPLOAD_START'], end, SECTOR):
                        if sector in interrupted:
                            Write(sector, BLANK, erase=True).apply(interrupted)
                    finish(interrupted, j.recover(interrupted))
                    if address < end:
                        self.assertEqual(interrupted[HOME], BLANK)
                    else:
                        self.assertTrue(interrupted == initial(j, new))


if __name__ == "__main__":
    unittest.main()
