#!/usr/bin/env python3
"""M3EP event traces. No sockets, clocks, RC1 parser or physical storage."""
import hashlib
import unittest
from typing import NamedTuple


class Ticket(NamedTuple):
    epoch: int
    path: str
    session: int
    revision: int
    digest: bytes


class Machine:
    """One switch and controller. Session numbers stand for unique challenges."""

    def __init__(self, path="udp"):
        self.path = path
        self.epoch = 1
        self.session = self.now = self.deadline = 0
        self.high = self.startup = self.running = self.observed = 0
        self.image = b"x" * 1024
        self.published = 1
        self.eligible = self.ledger_ok = True
        self.live = self.ticket = self.saved = None
        self.phase = "idle"
        self.applies = self.writes = 0
        self.decisions = {}  # Durable by ticket, independent of live authority.

    def arm(self):
        if self.phase != "idle" or not self.eligible or not self.ledger_ok:
            return False
        if not max(self.high, self.startup) < self.published < 2**64:
            return False
        if not 8 < len(self.image) <= 4096:
            return False
        self.session += 1
        self.ticket = self.live = Ticket(self.epoch, self.path, self.session,
                                         self.published, hashlib.sha256(self.image).digest())
        self.data = b""
        self.phase = "fetch"
        self.fetch_end = self.deadline = self.now + 15
        self.live_end = self.now + 50
        self.last_block = -1
        self.tries = 0
        return True

    def current(self, t):
        live = self.live
        if live is None:
            return False
        # Assess the live binding independently of the incoming ticket.
        if (not self.eligible or not self.ledger_ok or live.epoch != self.epoch
                or live.path != self.path or live.revision != self.published
                or self.now >= self.live_end):
            self.live = None
            return False
        return t == live

    def get(self, t, block):
        if not self.current(t) or self.now >= self.fetch_end or self.tries >= 5:
            return None
        if (block < 0 or block not in (self.last_block, self.last_block + 1)
                or block * 512 >= len(self.image)):
            return None
        self.last_block = block
        self.tries += 1
        return t, block, self.image[block * 512:(block + 1) * 512]

    def receive(self, t, block, payload):
        offset = len(self.data)
        if (self.phase != "fetch" or self.ticket != t or offset != block * 512
                or not self.tries or len(payload) != min(512, len(self.image) - offset)):
            return
        self.data += payload
        self.tries = 0
        if len(self.data) == len(self.image):
            if len(self.data) > 4096 or hashlib.sha256(self.data).digest() != t.digest:
                self.abort()
                return
            # Assume target, strict decode, protected merge and OM preflight pass.
            self.phase = "ready"
            self.deadline = self.now + 5

    def stage(self):
        if not self.arm():
            raise RuntimeError("ineligible offer")
        while self.phase == "fetch":
            self.receive(*self.get(self.ticket, len(self.data) // 512))
        return self.ticket

    def request(self, t, kind, via):
        """Return a reply to deliver, lose or delay. Controller decisions persist."""
        if not self.current(t) or via != t.path:
            return None
        if kind == "ready":
            if t.revision > self.high:
                self.high = t.revision
                self.decisions[t] = "granted"
            if self.decisions.get(t) == "granted":
                return "grant", t, via
        if kind == "applied" and self.decisions.get(t) in ("granted", "authorized"):
            self.decisions[t] = "authorized"
            return "confirm", t, via

    def reply(self, kind, t, via):
        if t != self.ticket or via != self.path or self.now >= self.deadline:
            return
        if kind == "grant" and self.phase == "ready":
            self.applies += 1
            self.running = t.revision
            self.phase = "trial"
            self.deadline = self.now + 30
        elif kind == "confirm" and self.phase == "trial":
            self.phase = "saving"
            self.writes += 1

    def trial(self):
        t = self.stage()
        self.reply(*self.request(t, "ready", self.path))
        return t

    def abort(self, undo=True):
        if undo:
            self.running = self.startup
        self.phase = "idle" if undo else "fault"
        self.live = self.ticket = None

    def tick(self, seconds, undo=True):
        self.now += seconds
        if self.phase in ("fetch", "ready", "trial") and self.now >= self.deadline:
            self.abort(undo)

    def persist(self, committed, verified, undo=True):
        """Committed is ground truth. Verified means selection is known."""
        if self.phase != "saving":
            raise RuntimeError("no authorization")
        if committed:
            self.saved = self.ticket
            self.startup = self.running
        if not verified:
            self.abort(undo=False)  # Unknown selection. Do not attempt undo.
        elif not committed:
            self.abort(undo)
        else:
            self.live = self.ticket = None
            self.phase = "idle"

    def boot(self):
        self.abort()
        self.eligible = False

    def verified_result(self, t):
        """Readback evidence establishes history only, even on a late RESULT."""
        if (self.eligible and self.ledger_ok and t is not None
                and t.epoch == self.epoch and t.path == self.path
                and self.decisions.get(t) in ("authorized", "verified")):
            self.decisions[t] = "verified"
            return True
        return False

    def reconcile(self):
        # Only fresh STATUS updates the last observed startup revision.
        if self.eligible and self.ledger_ok and self.phase == "idle":
            self.observed = 0
            if (self.saved and self.startup == self.saved.revision
                    and self.verified_result(self.saved)):
                self.observed = self.startup


class Traces(unittest.TestCase):
    def test_last_block_loss_duplicate_and_bounds(self):
        for size in (513, 1024, 4096):
            m = Machine("l2")
            m.image = b"x" * size
            self.assertTrue(m.arm())
            t = m.ticket
            self.assertIsNone(m.get(t, 1))
            first = m.get(t, 0)
            m.receive(*first)
            m.receive(*first)
            self.assertEqual(len(m.data), 512)
            while m.phase == "fetch":
                n = len(m.data) // 512
                m.get(t, n)  # response lost
                m.receive(*m.get(t, n))
            self.assertEqual((m.data, m.high, m.running), (m.image, 0, 0))

    def test_exhaustion_and_corruption_before_grant(self):
        m = Machine("l2")
        m.arm()
        for _ in range(5):
            self.assertIsNotNone(m.get(m.ticket, 0))
        self.assertIsNone(m.get(m.ticket, 0))
        m.tick(15)
        self.assertTrue(m.arm())
        m.receive(*m.get(m.ticket, 0))
        t, n, _ = m.get(m.ticket, 1)
        m.receive(t, n, b"!" * 512)
        self.assertEqual((m.phase, m.high), ("idle", 0))

    def test_lost_grant_restart_and_high_water(self):
        m = Machine()
        t = m.stage()
        delayed = m.request(t, "ready", "udp")
        m.live = None  # daemon restart
        self.assertIsNone(m.request(t, "ready", "udp"))
        m.tick(5)
        self.assertFalse(m.arm())
        m.published = 2
        m.stage()
        m.reply(*delayed)
        self.assertEqual((m.applies, m.high), (0, 1))

    def test_retries_do_not_repeat_apply_or_save(self):
        for path in ("udp", "l2"):
            m = Machine(path)
            t = m.stage()
            for request in ("ready", "applied"):
                lost = m.request(t, request, path)
                retry = m.request(t, request, path)
                self.assertEqual(lost, retry)
                m.reply(*retry)
                m.reply(*lost)
            m.persist(True, True)  # result lost
            self.assertEqual((m.applies, m.writes, m.observed), (1, 1, 0))
            m.boot()
            self.assertEqual(m.running, 1)
            self.assertFalse(m.arm())
            m.eligible = True
            m.reconcile()
            self.assertEqual(m.observed, 1)
            m.published = 2
            m.trial()
            m.tick(30)
            self.assertEqual((m.running, m.high), (1, 2))
            m.published = 1
            self.assertFalse(m.arm())

    def test_l2_cannot_confirm_broken_route(self):
        m = Machine()
        t = m.trial()
        self.assertIsNone(m.request(t, "applied", "l2"))
        m.reply("confirm", t, "l2")
        m.tick(30)
        self.assertEqual((m.running, m.writes), (0, 0))
        self.assertFalse(m.arm())

    def test_lost_confirm_or_reboot_before_save(self):
        for reboot in (False, True):
            m = Machine()
            t = m.trial()
            delayed = m.request(t, "applied", "udp")
            if reboot:
                m.boot()
            else:
                m.tick(30)
            m.reply(*delayed)
            m.eligible = True
            m.reconcile()
            self.assertEqual((m.running, m.high, m.observed, m.writes), (0, 1, 0, 0))
            self.assertFalse(m.arm())

    def test_ambiguous_write_both_boot_outcomes(self):
        for committed in (False, True):
            m = Machine()
            t = m.trial()
            m.reply(*m.request(t, "applied", "udp"))
            m.persist(committed, False)
            m.reconcile()
            self.assertEqual((m.observed, m.phase), (0, "fault"))
            m.boot()
            m.eligible = True
            m.reconcile()
            self.assertEqual((m.running, m.observed), (int(committed), int(committed)))
            self.assertFalse(m.arm())

    def test_reenroll_invalidates_in_flight_confirm(self):
        m = Machine()
        t = m.trial()
        old = m.request(t, "applied", "udp")
        m.abort()
        m.epoch += 1
        m.published += 1
        m.trial()
        m.reply(*old)
        self.assertIsNone(m.request(t, "applied", "udp"))
        self.assertEqual((m.phase, m.writes), ("trial", 0))

    def test_replacement_revocation_and_failed_undo(self):
        m = Machine()
        t = m.stage()
        m.published += 1
        self.assertIsNone(m.request(t, "ready", "udp"))
        m.tick(5)
        t = m.trial()
        m.eligible = False
        self.assertIsNone(m.request(t, "applied", "udp"))
        m.tick(30, undo=False)
        m.eligible = True
        self.assertEqual(m.phase, "fault")
        self.assertFalse(m.arm())

    def test_in_flight_grant_can_outlive_controller(self):
        m = Machine()
        t = m.stage()
        delayed = m.request(t, "ready", "udp")
        m.live = None
        m.reply(*delayed)
        self.assertEqual(m.running, 1)
        self.assertIsNone(m.request(t, "applied", "udp"))
        m.tick(30)
        self.assertEqual((m.running, m.high), (0, 1))

    def test_revision_alone_cannot_reconcile(self):
        m = Machine()
        t = m.trial()
        m.reply(*m.request(t, "applied", "udp"))
        m.persist(True, True)
        m.saved = t._replace(digest=b"?" * 32)
        m.reconcile()
        self.assertEqual(m.observed, 0)

    def test_transfer_closes_during_trial(self):
        m = Machine("l2")
        t = m.trial()
        m.tick(15)
        self.assertIsNone(m.get(t, 1))
        m.reply(*m.request(t, "applied", "l2"))
        self.assertEqual(m.phase, "saving")

    def test_restored_eligibility_cannot_revive_grant(self):
        m = Machine()
        t = m.trial()
        m.eligible = False
        self.assertIsNone(m.request(t, "applied", "udp"))
        m.eligible = True
        self.assertIsNone(m.request(t, "applied", "udp"))
        self.assertIsNone(m.request(t, "ready", "udp"))
        m.tick(30)
        self.assertEqual((m.running, m.high, m.writes), (0, 1, 0))

    def test_revocation_cannot_recall_sent_confirm(self):
        m = Machine()
        t = m.trial()
        delayed = m.request(t, "applied", "udp")
        m.eligible = False
        self.assertIsNone(m.request(t, "applied", "udp"))
        m.eligible = True
        self.assertIsNone(m.request(t, "applied", "udp"))
        m.reply(*delayed)
        self.assertEqual((m.phase, m.writes), ("saving", 1))

    def test_lost_result_survives_newer_timeout(self):
        m = Machine()
        old = m.trial()
        m.reply(*m.request(old, "applied", "udp"))
        m.persist(True, True)
        m.published = 2
        newer = m.trial()
        m.tick(30)
        m.reconcile()
        self.assertEqual((m.observed, m.high), (1, 2))
        self.assertEqual(m.decisions, {old: "verified", newer: "granted"})
        self.assertFalse(m.verified_result(newer))

    def test_late_result_only_updates_history(self):
        m = Machine()
        old = m.trial()
        m.reply(*m.request(old, "applied", "udp"))
        m.persist(True, True)
        m.published = 2
        newer = m.trial()
        m.reply(*m.request(newer, "applied", "udp"))
        m.persist(True, True)
        m.reconcile()
        self.assertFalse(m.verified_result(old._replace(session=99)))
        self.assertTrue(m.verified_result(old))
        self.assertTrue(m.verified_result(old))
        self.assertEqual(m.decisions, {old: "verified", newer: "verified"})
        self.assertEqual((m.observed, m.high), (2, 2))

    def test_definite_precommit_failure_restores_old(self):
        m = Machine()
        old = m.trial()
        m.reply(*m.request(old, "applied", "udp"))
        m.persist(True, True)
        m.published = 2
        t = m.trial()
        m.reply(*m.request(t, "applied", "udp"))
        m.persist(False, True)
        self.assertEqual((m.phase, m.running, m.startup, m.saved), ("idle", 1, 1, old))
        self.assertEqual(m.high, 2)
        self.assertFalse(m.arm())

    def test_definite_precommit_failure_undo_fault(self):
        m = Machine()
        t = m.trial()
        m.reply(*m.request(t, "applied", "udp"))
        m.persist(False, True, undo=False)
        self.assertEqual((m.phase, m.running, m.startup), ("fault", 1, 0))
        m.published = 2
        self.assertFalse(m.arm())

    def test_missing_ledger_and_revision_overflow(self):
        m = Machine()
        m.ledger_ok = False
        self.assertFalse(m.arm())
        m.ledger_ok = True
        m.published = 2**64
        self.assertFalse(m.arm())


if __name__ == "__main__":
    unittest.main(verbosity=2)
