#!/usr/bin/env python3
"""Host-only managed configuration lifecycle. No device or network I/O."""
import hashlib
import json
import struct
import sys
from dataclasses import dataclass
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import rtlpg_client as codec

SECTOR = 4096
SMALL, LARGE = 512 * 1024, 2 * 1024 * 1024
CACHE = 0x100000
SLOTS = (CACHE, CACHE + SECTOR)
META = 2 * SECTOR  # offset from each payload to its dedicated metadata sector
HEADER = struct.Struct("<4sQH32s32s")
COMMIT = HEADER.size + 32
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
        if not CACHE <= address < address + len(data) <= min(CACHE + 4 * SECTOR, len(self.data)):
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
        if slot not in SLOTS or len(blob) > SECTOR:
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
    pending: int = 0
    blocked: bool = False  # confirmed revision failed a reactivation


class Switch:
    def __init__(self, size, target, *, durable=False):
        if durable and size != LARGE:
            raise ValueError("durable overlay requires verified 2 MiB geometry")
        self.durable = durable
        self.nor = Nor(size)
        self.target = target
        self.schema = codec.Schema(board=codec.Board(target[1]))
        self.ledger = Ledger()
        self.enabled = False
        self.boot()

    def boot(self):
        self.running = None  # local startup, including binding and credentials
        self.payload = None
        self.trial = None
        self.active = None
        self.health_mark = None
        if not (self.enabled and self.durable and self.target):
            return
        # No controller state is consulted at boot.
        records = [(offer.revision, slot, offer) for slot in SLOTS
                   if (offer := self.read_slot(slot))]
        if not records:
            return
        _, self.active, offer = max(records)
        start = self.active + META + COMMIT + 1
        for pos in range(start, self.active + META + SECTOR):
            mark = self.nor.data[pos]
            if mark == 0xff:
                self.nor._write(pos, b'\xfe')
                self.health_mark = pos
                self.running = offer
                self.payload = bytes(self.nor.data[self.active:self.active + offer.length])
                return
            if mark != 0xfc:
                return  # failed prior offline boot, stay local

    def stable(self):
        """Local startup health after restoring an already confirmed overlay."""
        if self.health_mark is not None:
            self.nor._write(self.health_mark, b'\xfc')
            self.health_mark = None

    def binding(self):
        return hashlib.sha256(json.dumps(self.target, separators=(',', ':')).encode()).digest()

    def read_slot(self, slot):
        data = self.nor.data
        at = slot + META
        header = data[at:at + HEADER.size]
        if (data[at + COMMIT] != 0 or
                hashlib.sha256(header).digest() != data[at + HEADER.size:at + COMMIT]):
            return None
        magic, revision, length, binding, digest = HEADER.unpack(header)
        if magic != b'OVL1' or not revision or binding != self.binding() or length > SECTOR:
            return None
        offer = Offer(revision, self.target, digest, length)
        if self.validate(offer, bytes(data[slot:slot + length])):
            return offer

    def commit(self, slot, offer):
        at = slot + META
        header = HEADER.pack(b'OVL1', offer.revision, offer.length, self.binding(), offer.digest)
        record = header + hashlib.sha256(header).digest()
        self.nor._write(at, record)
        if self.nor.data[at:at + COMMIT] != record:
            raise IOError("metadata verify")
        self.nor._write(at + COMMIT, b'\0')
        if self.read_slot(slot) != offer:
            raise IOError("commit verify")
        self.active = slot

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
        resume = not self.durable and offer == old.confirmed and not old.blocked
        if (self.target is None or not self.enabled or not online or not authorized or self.trial
                or self.health_mark is not None or offer == self.running
                or not 0 < offer.revision < 2**64
                or (offer.revision <= old.attempted and not resume)):
            return False
        if not self.validate(offer, blob):
            return False
        # Persist before releasing the grant. A lost grant costs an attempt.
        self.ledger = Ledger(max(old.attempted, offer.revision), old.confirmed,
                             offer.revision, old.blocked or resume)
        slot = None
        if self.durable:
            slot = SLOTS[1] if self.active == SLOTS[0] else SLOTS[0]
            self.nor._write(slot + META, b'\xff' * SECTOR, erase=True)
            blob = self.nor.stage(slot, blob)
            if not self.validate(offer, blob):
                return False
        self.trial = (offer, slot, self.running, self.payload)
        self.payload = blob
        self.running = offer
        return True

    def check_in(self, offer):
        """Successful post-apply check-in in the current grant session."""
        if not self.trial or self.trial[0] != offer:
            return False
        self.ledger = Ledger(self.ledger.attempted, offer)
        if self.durable:
            self.commit(self.trial[1], offer)
        self.trial = None
        return True

    def timeout(self):
        if self.trial:
            self.running, self.payload = self.trial[2:]
            self.trial = None

    def upgrade(self, build):
        self.enabled = False
        if self.target is not None:
            self.target = (*self.target[:2], build)
        self.boot()

    def release(self):
        # Local ownership invalidation is external to overlay storage.
        self.enabled = False
        self.target = None
        self.boot()

    def factory_reset(self):
        self.release()


if __name__ == "__main__":
    for size, durable in ((SMALL, False), (LARGE, False), (LARGE, True)):
        device = Switch(size, ("epoch1", BOARD, "build1"), durable=durable)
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
            print("offline boot", device.running.revision if device.running else "local")
            device.stable()
