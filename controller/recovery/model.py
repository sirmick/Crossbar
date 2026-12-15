#!/usr/bin/env python3
"""Host-only managed configuration lifecycle. No device or network I/O."""
import hashlib
import sys
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import rtlpg_client as codec

SECTOR = 4096
SMALL, LARGE = 512 * 1024, 2 * 1024 * 1024
CACHE = 0x100000
BOARD = "KEEPLINK_KP_9000_9XHPML_V1_2"


class PowerLoss(Exception):
    pass


class Nor:
    def __init__(self, size):
        if size not in (SMALL, LARGE):
            raise ValueError("unsupported geometry")
        self.data = bytearray(b'\xff' * size)
        self.cut = None  # interrupt after this many changed or visited bytes

    def _write(self, address, data, erase=False):
        if not CACHE <= address < address + len(data) <= min(CACHE + 2 * SECTOR, len(self.data)):
            raise ValueError("outside dedicated cache")
        for i, byte in enumerate(data, address):
            if self.cut == 0:
                raise PowerLoss
            if not erase and self.data[i] & byte != byte:
                raise ValueError("NOR requires erase")
            self.data[i] = byte
            if self.cut is not None:
                self.cut -= 1

    def stage(self, slot, blob):
        if len(self.data) == SMALL:
            return blob
        if slot not in (CACHE, CACHE + SECTOR) or len(blob) > SECTOR:
            raise ValueError("oversize")
        self._write(slot, b'\xff' * SECTOR, erase=True)
        self._write(slot, blob)
        return bytes(self.data[slot:slot + len(blob)])


@dataclass(frozen=True)
class Offer:
    revision: int
    target: tuple  # enrollment epoch, board, schema/build identity
    digest: bytes
    length: int

    @classmethod
    def make(cls, revision, target, blob):
        return cls(revision, target, hashlib.sha256(blob).digest(), len(blob))


@dataclass(frozen=True)
class Ledger:
    """One atomic durable controller snapshot per enrollment."""
    attempted: int = 0
    confirmed: Offer = None
    slot: int = None
    pending: int = 0
    blocked: bool = False  # confirmed revision failed a reactivation


class Switch:
    def __init__(self, size, target):
        self.nor = Nor(size)
        self.target = target
        self.schema = codec.Schema(board=codec.Board(target[1]))
        self.ledger = Ledger()
        self.enabled = False
        self.boot()

    def boot(self):
        self.running = None  # local startup, including binding and credentials
        self.trial = None

    def validate(self, offer, blob):
        if (offer.target != self.target or not isinstance(blob, bytes)
                or not codec.HDR < len(blob) <= SECTOR
                or Offer.make(offer.revision, self.target, blob) != offer):
            return False
        # Require a canonical round trip with secrets omitted. Even explicit
        # default-valued protected records cannot survive re-encoding.
        try:
            skipped = []
            lines = codec.bin2txt(self.schema, blob, secrets=False, skipped=skipped)
            return (not skipped and not any(line.startswith("controller.") for line in lines)
                    and codec.txt2bin(self.schema, lines) == blob)
        except (ValueError, IndexError, KeyError, codec.Bad):
            return False

    def apply(self, offer, blob=None, *, online=True, authorized=False):
        """authorized abstracts a fresh, session-bound grant for this offer."""
        old = self.ledger
        resume = offer == old.confirmed and not old.blocked
        if (self.target is None or not self.enabled or not online or not authorized or self.trial
                or not 0 < offer.revision < 2**64
                or (offer.revision <= old.attempted and not resume)):
            return False
        slot = old.slot
        if resume and slot is not None:
            blob = bytes(self.nor.data[slot:slot + offer.length])
        if not self.validate(offer, blob):
            return False
        # Persist before releasing the grant. A lost grant costs an attempt.
        self.ledger = Ledger(max(old.attempted, offer.revision), old.confirmed,
                             old.slot, offer.revision, old.blocked or resume)
        if not resume:
            slot = None if len(self.nor.data) == SMALL else (
                CACHE + SECTOR if old.slot == CACHE else CACHE)
            blob = self.nor.stage(slot, blob)
            if not self.validate(offer, blob):
                return False
        self.trial = (offer, slot)
        self.running = offer
        return True

    def check_in(self, offer):
        """Successful post-apply check-in in the current grant session."""
        if not self.trial or self.trial[0] != offer:
            return False
        self.ledger = Ledger(self.ledger.attempted, offer, self.trial[1])
        self.trial = None
        return True

    def timeout(self):
        self.boot()  # deadline expired, including loss after confirmation

    def upgrade(self, build):
        self.boot()
        self.target = (*self.target[:2], build)
        self.enabled = False

    def factory_reset(self):
        # Model the local reset's ownership effect only. No local sector I/O.
        self.boot()
        self.enabled = False
        self.target = None


if __name__ == "__main__":
    for size in (SMALL, LARGE):
        device = Switch(size, ("epoch1", BOARD, "build1"))
        device.enabled = True
        data = codec.txt2bin(device.schema, ["sys.hostname lab"])
        for rev in (1, 2, 2):
            candidate = Offer.make(rev, device.target, data)
            accepted = device.apply(candidate, data, authorized=True)
            if rev == 1:
                device.check_in(candidate)
            print(size // 1024, "KiB revision", rev, "accepted", accepted,
                  "confirmed", device.ledger.confirmed.revision)
            device.boot()
