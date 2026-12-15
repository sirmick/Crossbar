"""Host-only redo journal experiment. Addresses index synthetic NOR sectors."""
from dataclasses import dataclass
from hashlib import sha256

SECTOR = 4096
BLANK = b'\xff' * SECTOR
HOME = 0x7f000
TAG = 33  # SHA-256 and a separately programmed commit byte


@dataclass(frozen=True)
class Write:
    address: int
    data: bytes
    offset: int = 0
    erase: bool = False

    def apply(self, flash, count=None):
        old = flash[self.address]
        end = self.offset + len(self.data)
        if not 0 <= self.offset < end <= SECTOR:
            raise ValueError("sector bounds")
        if self.erase:
            if self.data != BLANK:
                raise ValueError("sector erase only")
        elif old[self.offset:end] != BLANK[:len(self.data)]:
            raise ValueError("program requires blank bytes")
        chunk = self.data[:count]
        flash[self.address] = old[:self.offset] + chunk + old[self.offset + len(chunk):]


class Journal:
    """Caller must qualify and reserve space and serialize all writers."""

    def __init__(self, size, start, sectors):
        if (size not in (512 << 10, 2 << 20) or sectors not in (1, 2)
                or start % SECTOR or start < 0 or start + sectors * SECTOR > size
                or start <= HOME < start + sectors * SECTOR):
            raise ValueError("geometry")
        self.payload = start
        self.meta = start + (sectors - 1) * SECTOR
        self.limit = SECTOR - TAG if sectors == 1 else SECTOR

    def pending(self, flash):
        meta = flash[self.meta]
        if meta[-1] != 0:
            return None
        data = flash[self.payload][:self.limit]
        if sha256(data).digest() != meta[-TAG:-1]:
            return None
        return data.ljust(SECTOR, b'\xff')

    def startup(self, flash):
        # Precedes every consumer of startup, including boot-time reset.
        return self.pending(flash) or flash[HOME]

    @staticmethod
    def clear(flash, address):
        if flash[address] != BLANK:
            yield Write(address, BLANK, erase=True)
            if flash[address] != BLANK:
                raise IOError("erase failed")

    def recover(self, flash):
        data = self.pending(flash)
        if data is not None and flash[HOME] != data:
            yield from self.clear(flash, HOME)
            yield Write(HOME, data)
            if flash[HOME] != data:
                raise IOError("startup verify failed")
        # Retire commit before touching a separate payload.
        yield from self.clear(flash, self.meta)
        if self.meta != self.payload:
            yield from self.clear(flash, self.payload)

    def replace(self, flash, merged):
        """Only called with a validated, authorized final startup image."""
        if not 0 < len(merged) <= self.limit:
            raise ValueError("merged size")
        if flash[self.meta] != BLANK or flash[self.payload] != BLANK:
            raise ValueError("recover before accepting another transaction")
        data = merged.ljust(self.limit, b'\xff')
        digest = sha256(data).digest()
        yield Write(self.payload, data)
        yield Write(self.meta, digest, SECTOR - TAG)
        if flash[self.payload][:self.limit] != data or flash[self.meta][-TAG:-1] != digest:
            raise IOError("journal verify failed")
        yield Write(self.meta, b'\0', SECTOR - 1)
        if self.pending(flash) != data.ljust(SECTOR, b'\xff'):
            raise IOError("commit verify failed")
        yield from self.recover(flash)
