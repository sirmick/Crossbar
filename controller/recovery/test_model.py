import unittest
from dataclasses import replace
from pathlib import Path

from model import BOARD, CACHE, LARGE, SECTOR, SMALL, Nor, Offer, PowerLoss, Switch, codec
import layout


class Recovery(unittest.TestCase):
    def setUp(self):
        self.devices = [Switch(size, ("epoch", BOARD, "v1")) for size in (SMALL, LARGE)]
        for d in self.devices:
            d.enabled = True
            # Distinctive opaque pattern over every existing low flash region.
            d.nor.data[:CACHE] = b'\x55' * min(CACHE, len(d.nor.data))
        self.blob = codec.txt2bin(self.devices[0].schema, ["sys.hostname lab"])
        self.one = Offer.make(1, self.devices[0].target, self.blob)
        self.two = replace(self.one, revision=2)

    def tearDown(self):
        for d in self.devices:
            self.assertEqual(d.nor.data[:CACHE], b'\x55' * min(CACHE, len(d.nor.data)))

    def test_validation_before_writes(self):
        for d in self.devices:
            before = bytes(d.nor.data)
            self.assertFalse(d.apply(self.one, self.blob))
            d.enabled = False
            self.assertFalse(d.apply(self.one, self.blob, authorized=True))
            d.enabled = True
            for index in range(3):
                target = list(d.target)
                target[index] += "x"
                self.assertFalse(d.apply(replace(self.one, target=tuple(target)),
                                         self.blob, authorized=True))
            for line in ("controller.address 192.0.2.1", "web.password sample"):
                data = codec.txt2bin(d.schema, [line])
                self.assertFalse(d.apply(Offer.make(1, d.target, data), data, authorized=True))
            for data in (b"", self.blob[:-1], self.blob + b'x', b'x' * 4097,
                         self.blob[:6] + b'\0\0' + self.blob[8:]):
                self.assertFalse(d.apply(Offer.make(1, d.target, data), data, authorized=True))
            self.assertFalse(d.apply(replace(self.one, digest=b'x'), self.blob, authorized=True))
            self.assertEqual(d.ledger.attempted, 0)
            self.assertEqual(before, d.nor.data)

    def test_check_in_and_replay(self):
        for d in self.devices:
            self.assertTrue(d.apply(self.one, self.blob, authorized=True))
            self.assertFalse(d.check_in(self.two))
            self.assertTrue(d.check_in(self.one))
            self.assertTrue(d.apply(self.two, self.blob, authorized=True))
            d.timeout()
            self.assertIsNone(d.running)
            self.assertFalse(d.check_in(self.two))
            self.assertEqual(d.ledger.confirmed, self.one)
            for _ in range(5):
                d.boot()
                self.assertFalse(d.apply(self.two, self.blob, authorized=True))
            self.assertFalse(d.apply(self.one, self.blob, online=False, authorized=True))
            self.assertTrue(d.apply(self.one, self.blob, authorized=True))
            d.boot()  # formerly good revision now crashes
            self.assertFalse(d.apply(self.one, self.blob, authorized=True))
            self.assertTrue(d.apply(replace(self.one, revision=3), self.blob, authorized=True))
            d.boot()
            self.assertFalse(d.apply(self.one, self.blob, authorized=True))
            self.assertFalse(d.apply(self.two, self.blob, authorized=True))

    def test_upgrade_reset_and_loss(self):
        for d in self.devices:
            self.assertTrue(d.apply(self.one, self.blob, authorized=True))
            self.assertTrue(d.check_in(self.one))
            d.timeout()
            self.assertIsNone(d.running)
            d.upgrade("v2")
            self.assertFalse(d.enabled)
            d.enabled = True
            self.assertFalse(d.apply(self.one, self.blob, authorized=True))
            new = replace(self.two, target=d.target)
            self.assertTrue(d.apply(new, self.blob, authorized=True))
            d.factory_reset()
            self.assertIsNone(d.running)
            self.assertFalse(d.check_in(new))
            self.assertFalse(d.apply(new, self.blob, authorized=True))

    def test_torn_inactive_slot(self):
        d = self.devices[1]
        self.assertTrue(d.apply(self.one, self.blob, authorized=True))
        self.assertTrue(d.check_in(self.one))
        other = codec.txt2bin(d.schema, ["sys.hostname other"])
        d.nor.data[CACHE + SECTOR:CACHE + 2 * SECTOR] = bytes(SECTOR)
        for rev, cut in enumerate((0, 1, 2048, 4095, 4096, 4097, 4096 + len(other)-1), 2):
            offer = Offer.make(rev, d.target, other)
            d.nor.cut = cut
            with self.assertRaises(PowerLoss):
                d.apply(offer, other, authorized=True)
            d.boot()
            d.nor.cut = None
            self.assertFalse(d.apply(offer, other, authorized=True))
            self.assertTrue(d.apply(self.one, authorized=True))
            self.assertTrue(d.check_in(self.one))
        d.nor.data[CACHE] ^= 1
        self.assertFalse(d.apply(self.one, authorized=True))
        self.assertTrue(d.apply(offer := replace(self.two, revision=20), self.blob, authorized=True))
        self.assertTrue(d.check_in(offer))
        self.assertEqual(d.ledger.slot, CACHE + SECTOR)

    def test_geometry(self):
        chip = Nor(LARGE)
        self.assertEqual(chip.stage(CACHE, bytes(SECTOR)), bytes(SECTOR))
        with self.assertRaises(ValueError):
            chip.stage(CACHE, bytes(SECTOR + 1))
        with self.assertRaises(ValueError):
            chip._write(CACHE, b'\xff')
        with self.assertRaises(ValueError):
            chip._write(0x7f000, b'\x00')
        with self.assertRaises(ValueError):
            Nor(SMALL)._write(CACHE, b'\x00')

    def test_upload_disjoint_from_confirmed_slot(self):
        d = self.devices[1]
        self.assertTrue(d.apply(self.one, self.blob, authorized=True))
        self.assertTrue(d.check_in(self.one))
        for flags in ("-DLAYOUT_COMPACT", ""):
            profile = layout.read(flags)
            start = profile["UPLOAD_START"]
            end = profile["FIRMWARE_UPLOAD_END"]
            if flags:
                end += profile["LDR_LOADER_LEN"]
            # Simulate a full staging overwrite, including compact conversion.
            saved = d.nor.data[start:end]
            d.nor.data[start:end] = bytes(end - start)
            d.boot()
            self.assertTrue(d.apply(self.one, authorized=True))
            self.assertTrue(d.check_in(self.one))
            d.nor.data[start:end] = saved

    def test_real_layout(self):
        c = layout.read("-DLAYOUT_COMPACT")
        s = layout.read("")
        self.assertEqual(c['CONFIG_LEN'], SECTOR)
        self.assertEqual(c['IMAGE_SIZE'], c['LDR_DATA'])
        self.assertEqual(c['LDR_DATA_END'], c['UPLOAD_START'])
        self.assertEqual(c['FIRMWARE_UPLOAD_END'], c['LDR_STAGE'])
        self.assertEqual(c['LDR_STAGE'] + c['LDR_LOADER_LEN'], 0x7e000)
        self.assertEqual(c['CONFIG_START'], SMALL - SECTOR)
        self.assertEqual(s['CONFIG_START'], 0x70000)
        self.assertEqual(s['FIRMWARE_UPLOAD_END'], CACHE)
        self.assertLessEqual(CACHE + 2 * SECTOR, s['LDR_ALIAS_HIGH'] & -SECTOR)
        self.assertLessEqual(LARGE, s['LDR_ALIAS_REACH'])
        self.assertLessEqual(c['MDATA_START'] + c['MDATA_LEN'], CACHE)
        # tools/layout.py omits UPDATE_PROGRESS from its exported names.
        header = (Path(layout.ROOT) / 'layout.h').read_text()
        self.assertRegex(header, r'#define\s+UPDATE_PROGRESS\s+0x7e000UL\b')


if __name__ == "__main__":
    unittest.main()
