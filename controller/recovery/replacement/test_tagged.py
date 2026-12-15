"""Synthetic compact profiles. No real I/O beyond the existing fixture tools."""
import unittest
from dataclasses import replace
from hashlib import sha256
from struct import pack

from journal import BLANK, HOME, SECTOR
from tagged import LIMIT, MAX, NONE, OFFER, PROGRESS, UPPER, Queries, Startup, Tagged, Unknown
from test_journal import BOARDS, LARGE, SMALL, codec, finish, initial, records

DEVICE = b'd' * 16
EPOCH = b'e' * 16
PROFILES = ((SMALL, PROGRESS), (LARGE, PROGRESS), (LARGE, UPPER))


def ticket(board, revision, generation=2, epoch=EPOCH):
    return OFFER.pack(b'RCMT', 1, 1, b'switch', b'peer01', epoch, pack('>QQ', generation, 1),
                      board.encode(), b'build', b'p' * 32, revision, 42,
                      sha256(b'public fixture').digest(), 0)


def model(size=SMALL, address=PROGRESS):
    return Tagged(size, address, DEVICE, qualified=True)


class Cuts(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.fixtures = {size: records(board) for size, board in BOARDS.items()}

    def cuts(self, j, before, after, reserve=False):
        flash = initial(j, j.encode(before))
        session = Queries()
        steps = session.reserve(j, flash, EPOCH) if reserve else j.replace(flash, after)
        expected = flash[HOME]
        target = j.encode(after)
        for write in steps:
            if reserve:
                with self.assertRaises(Unknown):
                    session.query(j, flash)
            for count in range(len(write.data) + 1):
                cut = flash.copy()
                write.apply(cut, count)
                if write.offset == SECTOR - 1 and count:
                    expected = target
                self.assertTrue(j.startup(cut) == expected)
                finish(cut, j.recover(cut))
                self.assertTrue(cut == initial(j, expected))
            write.apply(flash)
        self.assertTrue(flash == initial(j, target))
        if reserve:
            self.assertEqual(session.query(j, flash), pack('>QQ', after.serial, 1))

    def test_lifecycle(self):
        for size, address in PROFILES:
            j = model(size, address)
            board = BOARDS[size]
            old, merged, released, factory = self.fixtures[size]
            unpaired = Startup(released, 1)
            paired = unpaired.local(old, EPOCH)
            reserved = replace(paired, serial=3)
            first = reserved.confirmed(merged, ticket(board, 1, 3))
            second_boot = replace(first, serial=5)
            second = second_boot.confirmed(merged, ticket(board, 2, 5))
            edit = second.local(merged)
            self.assertEqual(edit, Startup(merged, 7, EPOCH))
            self.cuts(j, unpaired, paired)
            self.cuts(j, paired, reserved, reserve=True)
            self.cuts(j, reserved, first)
            self.cuts(j, first, second_boot, reserve=True)
            self.cuts(j, second_boot, second)
            self.cuts(j, second, edit)
            for data in (released, factory):
                retired = second.local(data, NONE)
                self.assertEqual(retired, Startup(data, 7))
                self.cuts(j, second, retired)

    def test_status_after_lost_result(self):
        self.assertEqual(OFFER.size, 190)
        board = BOARDS[SMALL]
        old, merged, _, _ = self.fixtures[SMALL]
        authorized = ticket(board, 7)
        state = Startup(old, 2, EPOCH).confirmed(merged, authorized)
        j = model()
        boot = j.read(initial(j, j.encode(state)))
        newer = ticket(board, 8)
        self.assertTrue(boot.matches([authorized, newer]))
        for history in ([], [authorized, authorized], [newer], [ticket(board, 7, 3)],
                        [ticket(BOARDS[LARGE], 7)], [ticket(board, 7, epoch=DEVICE)]):
            self.assertFalse(boot.matches(history))
        self.assertFalse(boot.local(merged).matches([authorized]))
        with self.assertRaises(ValueError):
            boot.confirmed(merged, ticket(board, 8, epoch=DEVICE))

    def test_failed_trials_and_wear(self):
        for size, address in PROFILES:
            j = model(size, address)
            state = Startup(self.fixtures[size][0], 1, EPOCH)
            flash = initial(j, j.encode(state))
            erases = {HOME: 0, address: 0}
            seen = set()
            for boot in range(12):
                finish(flash, j.recover(flash))
                session = Queries()
                with self.assertRaises(Unknown):
                    session.query(j, flash)
                if boot < 2:  # offline
                    continue
                for step in session.reserve(j, flash, EPOCH):
                    erases[step.address] += int(step.erase)
                    step.apply(flash)
                # Immediate cut after first QUERY or multiple failed trials, no save.
                for _ in range(1 if boot % 2 else 3):
                    challenge = session.query(j, flash)
                    self.assertNotIn(challenge, seen)
                    seen.add(challenge)
            self.assertEqual(len(seen), 20)
            self.assertEqual(erases, {HOME: 10, address: 10})
            self.assertEqual(j.read(flash), replace(state, serial=11))
            session.counter = MAX
            with self.assertRaises(Unknown):
                session.query(j, flash)
            # Keep the live session usable until startup changes. Exhaustion
            # must not mask a missing stale-reservation check.
            session.counter = 0
            session.query(j, flash)
            self.assertEqual(session.counter, 1)
            finish(flash, j.replace(flash, j.read(flash).local(state.merged, NONE)))
            with self.assertRaises(Unknown):
                session.query(j, flash)
            for epoch in (NONE, EPOCH):
                with self.assertRaises(Unknown):
                    next(session.reserve(j, flash, epoch))
            exhausted = initial(j, j.encode(replace(state, serial=MAX)))
            with self.assertRaises(ValueError):
                next(session.reserve(j, exhausted, EPOCH))

    def test_cut_reserving_after_failed_trial(self):
        j = model()
        old = Startup(self.fixtures[SMALL][0], 1, EPOCH)
        flash = initial(j, j.encode(old))
        first = Queries()
        finish(flash, first.reserve(j, flash, EPOCH))
        sent = first.query(j, flash)
        # Lose all volatile state without a managed save. Interrupt the next boot.
        for step in Queries().reserve(j, flash, EPOCH):
            for count in (0, len(step.data) // 2, len(step.data)):
                cut = flash.copy()
                step.apply(cut, count)
                finish(cut, j.recover(cut))
                reboot = Queries()
                with self.assertRaises(Unknown):
                    next(reboot.reserve(j, cut, DEVICE))  # pairing disagrees
                finish(cut, reboot.reserve(j, cut, EPOCH))
                self.assertGreater(reboot.query(j, cut), sent)
            step.apply(flash)

    def test_capacity(self):
        self.assertEqual(LIMIT, 3978)
        for size, address in PROFILES:
            j = model(size, address)
            for length in (3851, LIMIT, LIMIT + 1, SECTOR):
                # CRC-valid opaque payload, no claim about schema validity.
                payload = b'x' * (length - 8)
                data = b'\0RC1' + pack('<HH', len(payload), codec.crc16(payload)) + payload
                state = Startup(data, 1, EPOCH)
                if length <= LIMIT:
                    self.assertEqual(j.decode(j.encode(state)), state)
                else:
                    with self.assertRaises(ValueError):
                        j.encode(state)

    def test_quarantine(self):
        j = model()
        state = Startup(self.fixtures[SMALL][0], 4, EPOCH)
        image = j.encode(state)
        foreign = Tagged(SMALL, PROGRESS, EPOCH, qualified=True).encode(state)
        for home, redo in ((BLANK, BLANK), (foreign, BLANK), (BLANK, foreign),
                           (image, foreign), (image, j.encode(replace(state, serial=3))),
                           (image, b'UPD1' + BLANK[4:]), (image, b'CNV1' + BLANK[4:]),
                           (image, image[:25] + b'?' + image[26:]),
                           (image[:12] + BLANK[12:], BLANK)):
            with self.assertRaises(Unknown):
                next(j.recover({HOME: home, PROGRESS: redo}))
        with self.assertRaises(Unknown):
            Tagged(SMALL, PROGRESS, DEVICE)
        with self.assertRaises(ValueError):
            model(SMALL, UPPER)

    def test_recut_and_failed_verification(self):
        j = model()
        old = Startup(self.fixtures[SMALL][0], 1, EPOCH)
        for fail in range(5):
            flash = initial(j, j.encode(old))
            session = Queries()
            with self.assertRaises(IOError):
                for i, step in enumerate(session.reserve(j, flash, EPOCH)):
                    if i != fail:
                        step.apply(flash)
            with self.assertRaises(Unknown):
                session.query(j, flash)
            finish(flash, j.recover(flash))
            self.assertEqual(j.read(flash).serial, 1 if fail < 2 else 2)
        for phase in range(5):
            flash = initial(j, j.encode(old))
            for i, step in enumerate(Queries().reserve(j, flash, EPOCH)):
                if i == phase:
                    step.apply(flash, len(step.data) // 2)
                    break
                step.apply(flash)
            with self.assertRaises(Unknown):
                next(j.replace(flash, old.local(old.merged, NONE)))
            for count in (2, 44, 4020):
                retry = next(j.recover(flash), None)
                if retry:
                    retry.apply(flash, count)
            finish(flash, j.recover(flash))
            selected = j.read(flash)
            self.assertEqual(selected.serial, 1 if phase < 2 else 2)
            finish(flash, j.replace(flash, selected.local(self.fixtures[SMALL][3], NONE)))
            self.assertEqual(j.read(flash).epoch, NONE)


if __name__ == '__main__':
    unittest.main()
