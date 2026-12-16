"""Conditional admission for the in-memory packed Journal. No device I/O."""
import sys
from dataclasses import dataclass
from hashlib import sha256
from pathlib import Path

from journal import BLANK, HOME, SECTOR, TAG, Journal

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
import rtlpg_client as codec

SMALL = "SWGT024_V2_0_UNMANAGED"
LARGE = "KEEPLINK_KP_9000_9XHPML_V1_2"
PROFILES = {SMALL: (512 << 10, 0x7e000), LARGE: (2 << 20, 0x100000)}
LIMIT = SECTOR - TAG


class Refused(ValueError):
    """Preserve both sectors for local inspection."""


@dataclass(frozen=True)
class Evidence:
    size: int
    scratch: int
    erase_size: int
    home: int
    compact: bool = False
    geometry_verified: bool = False
    install_verified: bool = False
    compatible_rescue: bool = False
    exclusive: bool = False
    idle: bool = False
    media_reliable: bool = False
    conversion_complete: bool = False
    reservation_audited: bool = False
    lifecycle: str = "unknown"

    def qualify(self, board):
        if (board not in PROFILES or PROFILES[board] != (self.size, self.scratch)
                or self.home != HOME or self.erase_size != SECTOR):
            raise Refused("geometry")
        specific = self.conversion_complete if board == SMALL else self.reservation_audited
        if not all(flag is True for flag in (
                self.compact, self.geometry_verified, self.install_verified,
                self.compatible_rescue, self.exclusive, self.idle, self.media_reliable,
                specific)) or self.lifecycle not in ("first", "trusted"):
            raise Refused("missing proof")
        return Journal(self.size, self.scratch, 1)


def decode(schema, data, padded=False):
    """Check length, CRC, skips, canonical records and erased padding."""
    try:
        skipped = []
        lines = codec.bin2txt(schema, data, skipped=skipped)
        encoded = codec.txt2bin(schema, lines)
    except (codec.Bad, IndexError, ValueError, OverflowError):
        raise Refused("invalid RC1") from None
    if skipped or data != (encoded.ljust(SECTOR, b'\xff') if padded else encoded):
        raise Refused("noncanonical RC1")
    return lines


def preparation(raw):
    # Only byte-prefix cuts. Before the digest even the RC1 may be incomplete.
    body, digest = raw[:LIMIT], raw[LIMIT:-1]
    # A recut during discard may erase any prefix of an incomplete prepare.
    erased = SECTOR - len(raw.lstrip(b'\xff'))
    if erased:
        return codec.MAGIC[erased:].startswith(raw[erased:4].rstrip(b'\xff'))
    if digest == BLANK[:32]:
        prefix = body.rstrip(b'\xff')[:4]
        return codec.MAGIC.startswith(prefix)
    n = len(digest.rstrip(b'\xff'))
    return body.startswith(codec.MAGIC) and sha256(body).digest().startswith(digest[:n])


def classify(schema, proof, flash):
    """Return recovery action and authoritative padded startup, or refuse."""
    journal = proof.qualify(schema.board.name)
    home, raw = flash.get(HOME), flash.get(proof.scratch)
    if any(type(s) is not bytes or len(s) != SECTOR for s in (home, raw)):
        raise Refused("short or missing read")
    if raw[:4] in (b'UPD1', b'CNV1'):
        raise Refused("legacy progress")
    if raw == BLANK:
        decode(schema, home, padded=True)
        return "clean", home
    if proof.lifecycle != "trusted":
        raise Refused("nonblank first use")
    pending = journal.pending(flash)
    if pending is not None:
        decode(schema, pending, padded=True)
        return ("retire" if pending == home else "replay"), pending

    decode(schema, home, padded=True)
    if raw[-1] == 255 and preparation(raw):
        if raw[0] == 0 and raw[LIMIT:-1] != BLANK[:32]:
            decode(schema, raw[:LIMIT] + BLANK[:TAG], padded=True)
        return "discard", home
    # Interrupted retirement must match a prefix erase of the verified home copy.
    body = home[:LIMIT]
    intact = body + sha256(body).digest() + b'\0'
    start = SECTOR - len(raw.lstrip(b'\xff'))
    if home[LIMIT:] == BLANK[:TAG] and start and raw[start:] == intact[start:]:
        return "retire", home
    raise Refused("unexplained residue")


def recover(schema, proof, flash):
    action, _ = classify(schema, proof, flash)
    if action != "clean":
        yield from proof.qualify(schema.board.name).recover(flash)


def save(schema, proof, flash, operation, merged, *, authorized=False, confirmed=False):
    action, home = classify(schema, proof, flash)
    if action != "clean" or proof.lifecycle != "trusted" or authorized is not True:
        raise Refused("require clean, enrolled journal and explicit operation")
    if not isinstance(merged, bytes) or not 0 < len(merged) <= LIMIT:
        raise Refused("merged size")
    before = decode(schema, home, padded=True)
    after = decode(schema, merged)
    owner = [line for line in before if line.startswith("controller.")]
    if operation == "managed":
        if confirmed is not True or not all(any(line.startswith(key) for line in owner)
                                            for key in ("controller.peer ", "controller.passkey ")):
            raise Refused("require confirmed bound trial")
    if operation in ("local", "managed"):
        def protected(lines):
            return [line for line in lines if line.startswith(("web.password ", "controller."))]
        if protected(before) != protected(after):
            raise Refused("protected fields")
    elif operation == "release":
        if not owner or after != [line for line in before if line not in owner]:
            raise Refused("release must only remove ownership")
    elif operation != "reset" or after:
        raise Refused("require explicit reset to synthetic defaults")
    yield from proof.qualify(schema.board.name).replace(flash, merged)
