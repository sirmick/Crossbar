"""Host-only synthetic admission and reboot tests for both compact profiles."""
import unittest
from functools import lru_cache
from unittest.mock import patch
from dataclasses import replace
from hashlib import sha256

from admission import decode, Evidence, LIMIT, Refused, classify, recover, save
from test_journal import BOARDS, SMALL, BLANK, HOME, SECTOR, codec, finish, initial, records


def packed(data):
    body = data.ljust(LIMIT, b'\xff')
    return body + sha256(body).digest() + b'\0'


class Admission(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.cases = []
        for size, board in BOARDS.items():
            small = size == SMALL
            proof = Evidence(size, 0x7e000 if small else 0x100000, SECTOR, HOME,
                             compact=True, geometry_verified=True, install_verified=True,
                             compatible_rescue=True, exclusive=True, idle=True,
                             media_reliable=True, conversion_complete=small,
                             reservation_audited=not small, lifecycle="trusted")
            schema = codec.Schema(board=codec.Board(board))
            cls.cases.append((schema, proof, proof.qualify(board), records(board)))

    def refused(self, flash, steps):
        snapshot = flash.copy()
        with self.assertRaises(Refused):
            next(steps)  # even an unapplied first write is a failure
        self.assertTrue(snapshot == flash)

    def test_admission(self):
        for schema, proof, journal, (old, new, _, _) in self.cases:
            clean = initial(journal, old)
            pending = {HOME: BLANK, proof.scratch: packed(new)}
            for key, value in vars(proof).items():
                if value is False:
                    continue
                bad = replace(proof, **{key: False if value is True else None})
                self.refused(pending, recover(schema, bad, pending))
                for op in ("local", "managed"):
                    self.refused(clean, save(schema, bad, clean, op, new,
                                             authorized=True, confirmed=True))
            for bad in (replace(proof, size=1 << 20), replace(proof, scratch=HOME),
                        replace(proof, scratch=0x7a000), replace(proof, erase_size=8192)):
                self.refused(pending, recover(schema, bad, pending))
            first = replace(proof, lifecycle="first")
            self.assertEqual(classify(schema, first, clean)[0], "clean")
            self.assertFalse(list(recover(schema, first, clean)))
            self.assertFalse(list(recover(schema, proof, clean)))
            self.refused(clean, save(schema, first, clean, "local", new, authorized=True))
            for raw in (BLANK[:-2] + b'X\xff', packed(new),
                        packed(new)[:-1] + b'\xff', BLANK[:-1] + b'\0'):
                flash = {HOME: clean[HOME], proof.scratch: raw}
                self.refused(flash, recover(schema, first, flash))
                self.assertIn(classify(schema, proof, flash)[0], ("discard", "retire", "replay"))

    def test_indistinguishable_reset(self):
        for schema, proof, journal, (_, new, _, factory) in self.cases:
            # Same bytes after a authorized enrollment over defaults or a legacy
            # reset over stale redo. Only the former permits trusting history.
            flash = initial(journal, factory)
            flash[proof.scratch] = packed(new)
            unknown = replace(proof, lifecycle="unknown")
            self.refused(flash, recover(schema, unknown, flash))
            self.assertTrue(classify(schema, proof, flash) == ("replay", initial(journal, new)[HOME]))

    def test_conflicts(self):
        for schema, proof, journal, (old, new, _, _) in self.cases:
            flash = initial(journal, old)
            markers = [m.ljust(SECTOR, b'\xff') for m in (b'UPD1', b'CNV1', b'\xffNV1', b'garbage')]
            for raw in (*markers,
                        packed(b'bad'), packed(new)[:-2] + b'\x01\x01',
                        packed(new)[:LIMIT] + bytes(33), BLANK[:-1]):
                flash[proof.scratch] = raw
                self.refused(flash, recover(schema, proof, flash))
                self.refused(flash, save(schema, proof, flash, "managed", new,
                                         authorized=True, confirmed=True))
            for home in (BLANK, old, b'\0' * SECTOR, old.ljust(SECTOR, b'\x01')):
                flash = {HOME: home, proof.scratch: BLANK}
                self.refused(flash, recover(schema, proof, flash))
            flash = {HOME: BLANK, proof.scratch: packed(new)[:-1] + b'\xff'}
            self.refused(flash, recover(schema, proof, flash))

    def test_impossible_preparations(self):
        for schema, proof, journal, (old, new, _, _) in self.cases:
            flash = initial(journal, old)
            bad_crc = new[:6] + bytes([new[6] ^ 1]) + new[7:]
            # Repeating a valid record stream has valid CRC but is noncanonical.
            records = new[codec.HDR:] * 2
            duplicate = (codec.MAGIC + len(records).to_bytes(2, "little")
                         + codec.crc16(records).to_bytes(2, "little") + records)
            digest = packed(new)[LIMIT]
            for data in (bytes.fromhex("ff 52 ff ff 58"),
                         bytes.fromhex("00 52 43 31 ff ff 58 58"),
                         bytes.fromhex("ff ff 43 ff 01"),
                         bytes.fromhex("00 52 43 31 d8 0f"),
                         bytes.fromhex("ff ff ff ff ff 10"),
                         bytes.fromhex("00 52 43 31 01 00"),
                         new + b'X', BLANK[:5] + new[5:6] + BLANK[:300] + b'X',
                         bad_crc, BLANK[:4] + bad_crc[4:], duplicate,
                         BLANK[:2] + packed(new)[2:LIMIT] + bytes([digest ^ 0x80, 0])):
                flash[proof.scratch] = data.ljust(SECTOR, b'\xff')
                self.refused(flash, recover(schema, proof, flash))

    def test_preparation_boundaries(self):
        for schema, proof, journal, (old, new, _, _) in self.cases:
            flash = initial(journal, old)
            data = packed(new)
            for end in (*range(1, len(new) + 1), LIMIT, LIMIT + 1, SECTOR - 1):
                for start in range(min(end, codec.HDR + 1)):
                    raw = BLANK[:start] + data[start:end] + BLANK[end:]
                    flash[proof.scratch] = raw
                    action, startup = classify(schema, proof, flash)
                    self.assertEqual(action, "clean" if raw == BLANK else "discard")
                    self.assertTrue(startup == flash[HOME])

    def test_ownership_and_serialization(self):
        for schema, proof, journal, (old, new, released, factory) in self.cases:
            flash = initial(journal, new)
            for op, data in (("release", factory), ("reset", released), ("other", new),
                             ("managed", released), ("local", factory),
                             ("managed", new + b'\xff'), ("local", bytes(LIMIT + 1))):
                self.refused(flash, save(schema, proof, flash, op, data,
                                         authorized=True, confirmed=True))
            for path in ("web.password ", "controller.address ", "controller.passkey ",
                         "controller.peer "):
                changed = codec.txt2bin(schema, [line for line in codec.bin2txt(schema, new)
                                                if not line.startswith(path)])
                self.refused(flash, save(schema, proof, flash, "managed", changed,
                                         authorized=True, confirmed=True))
            self.refused(flash, save(schema, proof, flash, "managed", old, authorized=True))
            self.refused(flash, save(schema, proof, flash, "local", old))
            flash[proof.scratch] = packed(old)
            self.refused(flash, save(schema, proof, flash, "reset", factory, authorized=True))
            for data in (released, factory):
                flash = initial(journal, data)
                self.refused(flash, save(schema, proof, flash, "managed", data,
                                         authorized=True, confirmed=True))

    def test_every_first_cut(self):
        # Only cache pure codec work on repeated, byte-identical inputs.
        # Admission, selection, replay and erase still run on every cut.
        with patch("admission.decode", lru_cache(maxsize=128)(decode)):
            for schema, proof, journal, (old, new, released, factory) in self.cases:
                for op, before, after in (("local", old, new), ("managed", old, new),
                                          ("release", new, released), ("reset", new, factory)):
                    flash = initial(journal, before)
                    prior = flash.copy()
                    successor = initial(journal, after)
                    committed = False
                    for step in save(schema, proof, flash, op, after, authorized=True, confirmed=True):
                        marker = step.address == proof.scratch and step.offset == SECTOR - 1
                        for n in range(len(step.data) + 1):
                            cut = flash.copy()
                            step.apply(cut, n)
                            expected = successor if committed or (marker and n) else prior
                            where = (schema.board.name, op, step.address, step.offset, n)
                            self.assertTrue(classify(schema, proof, cut)[1] == expected[HOME], where)
                            finish(cut, recover(schema, proof, cut))
                            self.assertTrue(cut == expected, where)
                        committed |= marker
                        step.apply(flash)
                    self.assertTrue(committed and flash == successor)

    def test_cut_and_recut(self):
        for schema, proof, journal, (old, new, released, factory) in self.cases:
            self.assertEqual(journal.limit, 4063)
            for op, before, after in (("local", old, new), ("managed", old, new),
                                      ("release", new, released), ("reset", new, factory)):
                flash = initial(journal, before)
                expected = flash.copy()
                for step in save(schema, proof, flash, op, after, authorized=True, confirmed=True):
                    n = len(step.data)
                    for count in sorted({0, 1, n // 2, n - 1, n, min(n, 4075)}):
                        cut = flash.copy()
                        step.apply(cut, count)
                        if step.offset == SECTOR - 1 and count:
                            expected = initial(journal, after)
                        self.assertTrue(classify(schema, proof, cut)[1] == expected[HOME])
                        for retry in recover(schema, proof, cut):
                            for prefix in ((1, 6, 4075) if retry.erase else (8,)):
                                again = cut.copy()
                                retry.apply(again, prefix)
                                finish(again, recover(schema, proof, again))
                                self.assertTrue(again == expected)
                            retry.apply(cut)
                        self.assertTrue(cut == expected)
                    step.apply(flash)
                self.assertTrue(flash == initial(journal, after))

    def test_failed_verification(self):
        for schema, proof, journal, (old, new, _, _) in self.cases:
            for skip in range(6):
                flash = initial(journal, old)
                with self.assertRaises(IOError):
                    steps = save(schema, proof, flash, "managed", new,
                                 authorized=True, confirmed=True)
                    for i, step in enumerate(steps):
                        if i != skip:
                            step.apply(flash)
                uncertain = replace(proof, media_reliable=False)
                self.refused(flash, recover(schema, uncertain, flash))
                # Re-establish stable media and exclusive history independently.
                finish(flash, recover(schema, proof, flash))
                self.assertTrue(flash == initial(journal, old if skip < 3 else new))


if __name__ == "__main__":
    unittest.main()
