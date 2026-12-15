"""Synthetic host wear comparison and nonreuse counterexamples."""
import unittest
from dataclasses import replace
from struct import pack

from journal import BLANK, HOME, SECTOR
from tagged import LIMIT, MAX, NONE, PROGRESS, UPPER, Queries, Startup, Tagged, Unknown
from tail import CAPACITY, LAST_SERIAL, SLOTS, TailJournal, TailQueries, consumed
from test_journal import BOARDS, LARGE, SMALL, codec, finish, initial, records
from test_tagged import DEVICE, EPOCH, ticket


def boot(j, flash, epoch=EPOCH):
    session = TailQueries()
    finish(flash, session.reserve(j, flash, epoch))
    return session.query(j, flash)


def inject(flash, offset, value):
    raw = flash[HOME]
    flash[HOME] = raw[:offset] + bytes([value]) + raw[offset + 1:]


class Reservations(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.j = TailJournal(SMALL, PROGRESS, DEVICE, qualified=True)
        old, merged, _, cls.factory = records(BOARDS[SMALL])
        cls.state = Startup(old, 1, EPOCH).confirmed(merged, ticket(BOARDS[SMALL], 1))

    def fresh(self):
        return initial(self.j, self.j.encode(self.state))

    def test_mark_outcomes(self):
        j = self.j
        flash = self.fresh()
        last = boot(j, flash)
        for value in range(256):
            cut = flash.copy()
            session = TailQueries()
            steps = session.reserve(j, cut, EPOCH)
            write = next(steps)
            self.assertEqual(write.offset, CAPACITY + 1)
            with self.assertRaises(Unknown):
                session.query(j, cut)
            inject(cut, write.offset, value)
            if value:
                with self.assertRaises(Unknown):
                    next(steps)
                with self.assertRaises(Unknown):
                    session.query(j, cut)
            else:
                finish(cut, steps)
                self.assertGreater(session.query(j, cut), last)
            finish(cut, j.recover(cut))
            challenge = boot(j, cut)
            # FF means no change, 00 consumed even if never sent, partial retires page.
            expected = {255: 129, 0: 130}.get(value, 192)
            self.assertEqual(challenge, pack('>QQ', expected, 1))

    def test_rollover_reset_and_edit_cuts(self):
        j = self.j
        flash = self.fresh()
        for _ in range(SLOTS):
            sent = boot(j, flash)
        self.assertEqual(consumed(flash[HOME]), SLOTS)
        for action in ('rollover', 'reset', 'edit'):
            work = flash.copy()
            target = replace(self.state, serial=3)
            if action == 'rollover':
                steps = TailQueries().reserve(j, work, EPOCH)
            else:
                target = (self.state.local(self.factory, NONE) if action == 'reset'
                          else self.state.local(self.state.merged))
                steps = j.replace(work, target)
            expected = self.state
            for step in steps:
                for count in range(len(step.data) + 1):
                    cut = work.copy()
                    step.apply(cut, count)
                    if step.offset == SECTOR - 1 and count:
                        expected = target
                    finish(cut, j.recover(cut))
                    self.assertEqual(j.read(cut), expected)
                    if expected.epoch == NONE:
                        with self.assertRaises(Unknown):
                            boot(j, cut)
                        paired = expected.local(self.state.merged, DEVICE)
                        finish(cut, j.replace(cut, paired))
                        following = boot(j, cut, DEVICE)
                    else:
                        following = boot(j, cut)
                    self.assertGreater(following, sent)
                step.apply(work)

    def test_recut_and_stale_redo(self):
        j = self.j
        flash = self.fresh()
        previous = boot(j, flash)
        flash[PROGRESS] = j.encode(self.state)
        with self.assertRaises(Unknown):
            next(j.recover(flash))
        flash[PROGRESS] = j.encode(replace(self.state, serial=1))
        with self.assertRaises(Unknown):
            next(j.recover(flash))
        flash[PROGRESS] = flash[HOME]
        with self.assertRaises(Unknown):
            next(j.recover(flash))
        flash[PROGRESS] = BLANK
        for step in j.replace(flash, self.state.local(self.state.merged)):
            if step.address == HOME or step.erase:
                cut = flash.copy()
                step.apply(cut, 3950)
                for count in (1, 200, 3980):
                    next(j.recover(cut)).apply(cut, count)
                finish(cut, j.recover(cut))
                self.assertGreater(boot(j, cut), previous)
            step.apply(flash)

    def test_ambiguity_and_loss_counterexamples(self):
        j = self.j
        flash = self.fresh()
        boot(j, flash)
        sent = boot(j, flash)
        hole = flash.copy()
        inject(hole, CAPACITY, 255)
        with self.assertRaises(Unknown):
            boot(j, hole)
        damaged = flash.copy()
        inject(damaged, LIMIT, 0)
        with self.assertRaises(Unknown):
            boot(j, damaged)
        # Negative controls. Stable marks and exclusive lifecycle are indispensable.
        inject(flash, CAPACITY + 1, 255)
        self.assertEqual(boot(j, flash), sent)
        stale = {HOME: BLANK, PROGRESS: j.encode(self.state)}
        finish(stale, j.recover(stale))
        boot(j, stale)
        self.assertEqual(boot(j, stale), sent)

    def test_failed_trial_loop_and_wear(self):
        for size, address in ((SMALL, PROGRESS), (LARGE, PROGRESS), (LARGE, UPPER)):
            for journal, session, expected in ((Tagged, Queries, 1024),
                                                (TailJournal, TailQueries, 15)):
                j = journal(size, address, DEVICE, qualified=True)
                state = Startup(records(BOARDS[size])[0], 1, EPOCH)
                flash = initial(j, j.encode(state))
                erases = {HOME: 0, address: 0}
                marks = 0
                last = bytes(16)
                for i in range(1024):
                    finish(flash, j.recover(flash))
                    run = session()
                    for step in run.reserve(j, flash, EPOCH):
                        erases[step.address] += int(step.erase)
                        marks += int(step.address == HOME and len(step.data) == 1)
                        step.apply(flash)
                    # Failed trials with no startup save. Some boots die before send.
                    for _ in range(i % 3):
                        query = run.query(j, flash)
                        self.assertGreater(query, last)
                        last = query
                self.assertEqual(erases, {HOME: expected, address: expected})
                self.assertEqual(marks, 1024 if journal == TailJournal else 0)

    def test_saves_and_repeated_torn_marks(self):
        j = self.j
        for interval, torn, expected in ((16, False, 8), (1, False, 128),
                                          (0, True, 127)):
            flash = self.fresh()
            erases = {HOME: 0, PROGRESS: 0}
            for i in range(128):
                session = TailQueries()
                for step in session.reserve(j, flash, EPOCH):
                    erases[step.address] += int(step.erase)
                    if torn and step.address == HOME and len(step.data) == 1:
                        inject(flash, step.offset, 0x7f)
                        break  # brownout, no send
                    step.apply(flash)
                if torn:
                    continue
                session.query(j, flash)
                if (i + 1) % interval == 0:
                    state = j.read(flash)
                    for step in j.replace(flash, state.local(state.merged)):
                        erases[step.address] += int(step.erase)
                        step.apply(flash)
                    with self.assertRaises(Unknown):
                        session.query(j, flash)
            self.assertEqual(erases, {HOME: expected, PROGRESS: expected})

    def test_final_page_commands(self):
        # rtl837x_flash.c application path issues commands up to the next
        # four-byte boundary. Count commands including writes of FF.
        j = self.j
        flash = self.fresh()
        commands = {HOME: 0, PROGRESS: 0}

        def apply(steps):
            for step in steps:
                if not step.erase:
                    start = max(SECTOR - 256, step.offset)
                    end = step.offset + len(step.data)
                    if end > start:
                        commands[step.address] += (end + 3) // 4 - start // 4
                step.apply(flash)

        apply(j.replace(flash, self.state.local(self.state.merged)))
        self.assertEqual(commands, {HOME: 64, PROGRESS: 65})
        for _ in range(SLOTS):
            apply(TailQueries().reserve(j, flash, EPOCH))
        self.assertEqual(commands, {HOME: 128, PROGRESS: 65})

    def test_boundaries(self):
        j = self.j
        self.assertEqual((CAPACITY, CAPACITY - 3881), (3914, 33))
        for length in (3881, CAPACITY, CAPACITY + 1):
            payload = b'x' * (length - 8)
            data = b'\0RC1' + pack('<HH', len(payload), codec.crc16(payload)) + payload
            state = Startup(data, 1, EPOCH)
            if length <= CAPACITY:
                self.assertEqual(j.decode(j.encode(state)), state)
            else:
                with self.assertRaises(ValueError):
                    j.encode(state)
        state = replace(self.state, serial=LAST_SERIAL)
        flash = initial(j, j.encode(state))
        for _ in range(SLOTS - 1):
            boot(j, flash)
        session = TailQueries()
        finish(flash, session.reserve(j, flash, EPOCH))
        self.assertEqual(session.query(j, flash), pack('>QQ', MAX, 1))
        session.counter = MAX
        with self.assertRaises(Unknown):
            session.query(j, flash)
        with self.assertRaises(ValueError):
            boot(j, flash)


if __name__ == '__main__':
    unittest.main()
