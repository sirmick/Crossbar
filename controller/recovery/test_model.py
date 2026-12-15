import unittest
from dataclasses import replace
from pathlib import Path

from model import BOARD, CACHE, COMMIT, META, LARGE, SECTOR, SMALL, Nor, Offer, PowerLoss, Switch, codec
import layout


class Recovery(unittest.TestCase):
    def setUp(self):
        self.devices = [Switch(size, ("epoch", BOARD, "v1")) for size in (SMALL, LARGE)]
        for d in self.devices:
            d.enabled = True
            # Distinctive opaque pattern over every existing low flash region.
            d.nor.data[:CACHE] = b'\x55' * min(CACHE, len(d.nor.data))
        self.persistent = Switch(LARGE, self.devices[0].target, durable=True)
        self.persistent.enabled = True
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
            self.assertEqual(d.running, self.one)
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
            self.assertEqual(d.running, self.one)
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

    def test_volatile_cold_boot_and_first_trial_timeout(self):
        for d in self.devices:
            before = bytes(d.nor.data)
            self.assertTrue(d.apply(self.one, self.blob, authorized=True))
            d.timeout()
            self.assertIsNone(d.running)
            self.assertTrue(d.apply(self.two, self.blob, authorized=True))
            self.assertTrue(d.check_in(self.two))
            d.timeout()
            self.assertEqual(d.running, self.two)
            d.boot()
            self.assertIsNone(d.running)
            self.assertFalse(d.apply(self.two, self.blob, online=False, authorized=True))
            self.assertEqual(before, d.nor.data)

    def confirmed(self):
        d = self.persistent
        self.assertTrue(d.apply(self.one, self.blob, authorized=True))
        self.assertTrue(d.check_in(self.one))
        return d

    def test_retained_payload(self):
        for d in self.devices + [self.persistent]:
            self.assertTrue(d.apply(self.one, self.blob, authorized=True))
            self.assertTrue(d.check_in(self.one))
            other = codec.txt2bin(d.schema, ["sys.hostname trial"])
            candidate = Offer.make(2, d.target, other)
            self.assertTrue(d.apply(candidate, other, authorized=True))
            self.assertEqual(d.payload, other)
            d.timeout()
            d.timeout()
            self.assertEqual(d.payload, self.blob)
            self.assertEqual(d.running, self.one)
            self.assertFalse(d.check_in(candidate))

    def test_offline_boot_and_health(self):
        d = self.confirmed()
        d.boot()
        self.assertEqual(d.running, self.one)
        d.stable()
        self.assertFalse(d.apply(self.two, self.blob, online=False, authorized=True))
        self.assertEqual(d.ledger.attempted, 1)
        self.assertTrue(d.apply(self.two, self.blob, authorized=True))
        d.timeout()
        self.assertEqual(d.running, self.one)
        d.boot()
        self.assertEqual(d.running, self.one)
        d.boot()  # cut before local health milestone
        self.assertIsNone(d.running)
        d.boot()
        self.assertIsNone(d.running)
        self.assertFalse(d.apply(self.one, self.blob, authorized=True))
        self.assertEqual(d.nor.data[:CACHE], b'\xff' * CACHE)

    def test_durable_binding_and_revocation(self):
        d = self.confirmed()
        for index in range(3):
            target = list(self.one.target)
            target[index] += "x"
            d.target = tuple(target)
            d.boot()
            self.assertIsNone(d.running)
        d.target = self.one.target
        d.upgrade("v2")
        d.enabled = True
        d.boot()
        self.assertIsNone(d.running)
        for revoke in (d.release, d.factory_reset):
            d.target = self.one.target
            d.enabled = True
            d.boot()
            self.assertEqual(d.running, self.one)
            d.stable()
            revoke()
            d.boot()
            self.assertIsNone(d.running)
            self.assertFalse(d.enabled)
            self.assertIsNone(d.target)

    def test_upgrade_after_revocation(self):
        for size, durable in ((SMALL, False), (LARGE, False), (LARGE, True)):
            for revoke in (Switch.release, Switch.factory_reset):
                with self.subTest(size=size, durable=durable, revoke=revoke.__name__):
                    d = Switch(size, self.one.target, durable=durable)
                    d.enabled = True
                    self.assertTrue(d.apply(self.one, self.blob, authorized=True))
                    self.assertTrue(d.check_in(self.one))
                    revoke(d)
                    before = bytes(d.nor.data)
                    d.upgrade("v3")
                    self.assertFalse(d.enabled)
                    self.assertIsNone(d.target)
                    self.assertIsNone(d.running)
                    self.assertFalse(d.apply(self.one, self.blob, authorized=True))
                    self.assertEqual(d.nor.data, before)

    def test_commit_boundary_and_corruption(self):
        d = self.confirmed()
        for rev, cut in enumerate((0, 1, COMMIT - 1, COMMIT), 2):
            candidate = replace(self.two, revision=rev)
            self.assertTrue(d.apply(candidate, self.blob, authorized=True))
            d.nor.cut = cut
            with self.assertRaises(PowerLoss):
                d.check_in(candidate)
            d.nor.cut = None
            d.boot()
            self.assertEqual(d.running, self.one)
            d.stable()
        latest = replace(self.two, revision=10)
        self.assertTrue(d.apply(latest, self.blob, authorized=True))
        d.nor.cut = COMMIT + 1
        self.assertTrue(d.check_in(latest))
        d.nor.cut = None
        d.boot()
        self.assertEqual(d.running, latest)
        d.stable()
        for offset in (0, META + 4, META + COMMIT):
            d.nor.data[CACHE + SECTOR + offset] ^= 1
            d.boot()
            self.assertEqual(d.running, self.one)
            d.stable()
            d.nor.data[CACHE + SECTOR + offset] ^= 1
        d.nor.data[CACHE] ^= 1
        d.nor.data[CACHE + SECTOR] ^= 1
        d.boot()
        self.assertIsNone(d.running)

    def test_torn_inactive_slot(self):
        d = self.confirmed()
        other = codec.txt2bin(d.schema, ["sys.hostname other"])
        d.nor.data[CACHE + SECTOR:CACHE + 2 * SECTOR] = bytes(SECTOR)
        for rev, cut in enumerate((0, 1, 2048, 4095, 4096, 4097, 8192, 8193, 8192 + len(other)-1), 2):
            offer = Offer.make(rev, d.target, other)
            d.nor.cut = cut
            with self.assertRaises(PowerLoss):
                d.apply(offer, other, authorized=True)
            d.nor.cut = None
            d.boot()
            self.assertEqual(d.running, self.one)
            d.stable()
            self.assertFalse(d.apply(offer, other, authorized=True))
        d.nor.data[CACHE] ^= 1
        d.boot()
        self.assertIsNone(d.running)
        self.assertTrue(d.apply(offer := replace(self.two, revision=20), self.blob, authorized=True))
        self.assertTrue(d.check_in(offer))
        self.assertEqual(d.active, CACHE)  # no valid slot remained after corruption

    def test_geometry(self):
        with self.assertRaises(ValueError):
            Switch(SMALL, self.one.target, durable=True)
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
        d = self.confirmed()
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
            self.assertEqual(d.running, self.one)
            d.stable()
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
        self.assertLessEqual(CACHE + 4 * SECTOR, s['LDR_ALIAS_HIGH'] & -SECTOR)
        self.assertLessEqual(LARGE, s['LDR_ALIAS_REACH'])
        self.assertLessEqual(c['MDATA_START'] + c['MDATA_LEN'], CACHE)
        # tools/layout.py omits UPDATE_PROGRESS from its exported names.
        header = (Path(layout.ROOT) / 'layout.h').read_text()
        self.assertRegex(header, r'#define\s+UPDATE_PROGRESS\s+0x7e000UL\b')


if __name__ == "__main__":
    unittest.main()
