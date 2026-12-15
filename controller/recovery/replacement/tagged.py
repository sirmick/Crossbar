"""M3EJ in-memory experiment. Requires qualified, exclusive, already tagged media."""
from dataclasses import dataclass, replace
from hashlib import sha256
from struct import Struct, unpack_from

from journal import BLANK, HOME, SECTOR, TAG, Journal, Write

PROGRESS = HOME - SECTOR
UPPER = 0x100000
MAX = (1 << 64) - 1
NONE = bytes(16)
EMPTY = bytes(32)
# Format, installation identity, transaction number, state, epoch, revision, ticket hash.
META = Struct(">4s16sQB16sQ32s")
LIMIT = SECTOR - META.size - TAG
OFFER = Struct(">4sBB6s6s16s16s32s32s32sQH32sH")


class Unknown(Exception):
    """Stop all writes and reconcile locally."""


@dataclass(frozen=True)
class Startup:
    merged: bytes
    serial: int
    epoch: bytes = NONE
    revision: int = 0
    ticket_hash: bytes = EMPTY

    def local(self, merged, epoch=None):
        # Explicit edit retains pairing. Release/reset pass NONE.
        return Startup(merged, self.serial + 1, self.epoch if epoch is None else epoch)

    def confirmed(self, merged, ticket):
        # Caller already validated full ticket, current challenge, merge and CONFIRM.
        magic, version, _, _, _, epoch, _, _, _, _, revision, _, _, _ = OFFER.unpack(ticket)
        if (magic != b'RCMT' or version != 1 or epoch == NONE or epoch != self.epoch
                or revision <= self.revision):
            raise ValueError("association")
        return Startup(merged, self.serial + 1, epoch, revision, sha256(ticket).digest())

    def matches(self, authorized):
        """Reconcile against retained authorized tickets for this device and target."""
        if not self.revision:
            return False
        return sum(OFFER.unpack(t)[5] == self.epoch and OFFER.unpack(t)[10] == self.revision
                   and sha256(t).digest() == self.ticket_hash for t in authorized) == 1


class Tagged(Journal):
    def __init__(self, size, address, identity, *, qualified=False):
        if not qualified or address not in (PROGRESS, UPPER):
            raise Unknown("requires independent qualification and exclusive lifecycle")
        if len(identity) != 16 or identity == NONE:
            raise Unknown("installation identity")
        super().__init__(size, address, 1)
        self.identity = identity
        self.limit = LIMIT

    def encode(self, state):
        """Also used for preflight. RC1 CRC and semantic validation assumed upstream."""
        data = state.merged
        if (not 8 <= len(data) <= LIMIT or data[:4] != b'\0RC1'
                or unpack_from('<H', data, 4)[0] != len(data) - 8):
            raise ValueError("merged RC1 framing or capacity")
        if (not 0 < state.serial <= MAX or len(state.epoch) != 16
                or not 0 <= state.revision <= MAX or len(state.ticket_hash) != 32
                or bool(state.revision) != (state.ticket_hash != EMPTY)
                or (state.revision and state.epoch == NONE)):
            raise ValueError("metadata or exhaustion")
        meta = META.pack(b'TAG1', self.identity, state.serial, bool(state.revision),
                         state.epoch, state.revision, state.ticket_hash)
        body = data.ljust(LIMIT, b'\xff') + meta
        return body + sha256(body).digest() + b'\0'

    def decode(self, raw):
        if raw[-1] or sha256(raw[:-TAG]).digest() != raw[-TAG:-1]:
            return None
        _, _, serial, _, epoch, rev, digest = META.unpack_from(raw, LIMIT)
        state = Startup(raw[:8 + unpack_from('<H', raw, 4)[0]], serial, epoch, rev, digest)
        try:
            if self.encode(state) == raw:
                return state
        except ValueError:
            pass
        raise Unknown("foreign or inconsistent tagged record")

    def pending(self, flash):
        raw = flash[self.meta]
        home = self.decode(flash[HOME])
        redo = self.decode(raw)
        if redo is None:
            # Byte-prefix cuts only. A torn retirement with intact marker
            # must be an erased prefix of the verified home copy.
            if home is None or raw[:4] in (b'UPD1', b'CNV1'):
                raise Unknown("no proven startup or conflicting progress")
            if raw != BLANK:
                if raw[-1] == 0:
                    start = SECTOR - len(raw.lstrip(b'\xff'))
                    if raw[start:] != flash[HOME][start:]:
                        raise Unknown("damaged commit")
                elif raw[-1] != 255 or any(x not in (255, y) for x, y in zip(raw, b'\0RC1')):
                    raise Unknown("unexpected scratch")
            return None
        if home and home != redo and redo.serial != home.serial + 1:
            raise Unknown("discontinuous redo")
        return raw

    def read(self, flash):
        if flash[self.meta] != BLANK:
            raise Unknown("recover before use")
        home = self.decode(flash[HOME])
        if home is None:
            raise Unknown("unverified home")
        return home

    def replace(self, flash, state):
        old = self.read(flash)
        if state.serial != old.serial + 1:
            raise ValueError("stale transaction")
        image = self.encode(state)
        yield Write(self.meta, image[:-1])
        if flash[self.meta] != image[:-1] + b'\xff':
            raise IOError("prepare")
        yield Write(self.meta, b'\0', SECTOR - 1)
        if self.pending(flash) != image:
            raise IOError("commit")
        yield from self.recover(flash)
        if self.read(flash) != state:
            raise IOError("selection")


class Queries:
    """One volatile counter per exclusive session. Discard on any uncertainty."""
    def __init__(self):
        self.reservation = None
        self.counter = 0

    def reserve(self, journal, flash, paired_epoch):
        self.reservation = None
        state = journal.read(flash)
        if paired_epoch == NONE or paired_epoch != state.epoch:
            raise Unknown("pairing")
        reserved = replace(state, serial=state.serial + 1)
        yield from journal.replace(flash, reserved)
        self.reservation = reserved
        self.counter = 0

    def query(self, journal, flash):
        if (self.reservation is None or journal.read(flash) != self.reservation
                or self.counter == MAX):
            raise Unknown("reserve before sending")
        self.counter += 1
        return self.reservation.serial.to_bytes(8, 'big') + self.counter.to_bytes(8, 'big')
