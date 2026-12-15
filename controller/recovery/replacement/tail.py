"""Host-only append experiment over the tagged model's synthetic sectors."""
from dataclasses import replace
from hashlib import sha256
from struct import pack, unpack_from

from journal import BLANK, HOME, TAG, Write
from tagged import LIMIT, MAX, META, NONE, Startup, Tagged, Unknown

SLOTS = 64
CAPACITY = LIMIT - SLOTS
LAST_SERIAL = MAX >> 6


def marks(raw):
    return raw[CAPACITY:LIMIT]


def consumed(raw):
    """Consecutive zeros, optionally one torn mark, then all FF."""
    tail = marks(raw)
    suffix = tail.lstrip(b'\0')
    if suffix[1:].strip(b'\xff'):
        raise Unknown("hole or multiple ambiguous marks")
    if suffix and suffix[0] != 255:
        return SLOTS  # abandon the entire page before another send
    return SLOTS - len(suffix)


class TailJournal(Tagged):
    def __init__(self, *args, **kwargs):
        super().__init__(*args, **kwargs)
        self.limit = CAPACITY

    def encode(self, state):
        if len(state.merged) > CAPACITY or state.serial > LAST_SERIAL:
            raise ValueError("tail capacity or serial exhaustion")
        # Reuse TAG1 framing checks. The new discriminator prevents interpreting
        # old padding as marks. Skip the mutable region in the private digest.
        base = super().encode(state)
        body = base[:LIMIT] + b'TAL1' + base[LIMIT + 4:-TAG]
        digest = sha256(body[:CAPACITY] + body[LIMIT:]).digest()
        return body + digest + b'\0'

    def decode(self, raw):
        if raw[-1] or sha256(raw[:CAPACITY] + raw[LIMIT:-TAG]).digest() != raw[-TAG:-1]:
            return None
        _, _, serial, _, epoch, revision, digest = META.unpack_from(raw, LIMIT)
        length = 8 + unpack_from('<H', raw, 4)[0]
        state = Startup(raw[:length], serial, epoch, revision, digest)
        try:
            if self.encode(state) == raw[:CAPACITY] + BLANK[:SLOTS] + raw[LIMIT:]:
                return state
        except ValueError:
            pass
        raise Unknown("incompatible immutable record")

    def pending(self, flash):
        redo = super().pending(flash)
        if redo is not None:
            if marks(redo) != BLANK[:SLOTS]:
                raise Unknown("redo must have unused marks")
            # Replaying a same-serial blank tail over used home loses freshness.
            if self.decode(flash[HOME]) == self.decode(redo) and flash[HOME] != redo:
                raise Unknown("stale redo would rewind reservations")
        return redo


class TailQueries:
    """One exclusive volatile session, invalidated by the next reservation or save."""
    def __init__(self):
        self.expected = None
        self.counter = 0

    def reserve(self, journal, flash, paired_epoch):
        self.expected = None
        state = journal.read(flash)
        if paired_epoch == NONE or paired_epoch != state.epoch:
            raise Unknown("pairing")
        slot = consumed(flash[HOME])
        if slot == SLOTS:
            state = replace(state, serial=state.serial + 1)
            yield from journal.replace(flash, state)
            slot = 0
        before = flash[HOME]
        offset = CAPACITY + slot
        yield Write(HOME, b'\0', offset)
        after = before[:offset] + b'\0' + before[offset + 1:]
        if journal.read(flash) != state or flash[HOME] != after:
            raise Unknown("reservation readback")
        self.generation = (state.serial << 6) | slot
        self.counter = 0
        self.expected = after

    def query(self, journal, flash):
        if (self.expected is None or flash[journal.meta] != BLANK
                or flash[HOME] != self.expected or self.counter == MAX):
            raise Unknown("no current reservation")
        self.counter += 1
        return pack('>QQ', self.generation, self.counter)
