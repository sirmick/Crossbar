"""Bounded records with independent HKDF and AEAD references. No network."""
import argparse
import os
from pathlib import Path
import random
import subprocess
import tempfile

from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

from test_probe import Firmware, ROOT

START, SEAL, OPEN, DONE, FAIL = 1, 2, 3, 5, 6
ROOT_KEY = bytes(range(16))
MAC = bytes.fromhex("020000000001")
CAPACITY = 536


def reference(salt, direction, seq, payload, path=1, mac=MAC, key=ROOT_KEY):
    info = b"RTLPG-M4-CC" + mac + bytes([path, direction])
    traffic = HKDF(algorithm=SHA256(), length=32, salt=salt, info=info).derive(key)
    header = b"R\x04" + len(payload).to_bytes(2, "big") + seq.to_bytes(4, "big")
    return header + ChaCha20Poly1305(traffic).encrypt(seq.to_bytes(12, "big"), payload, header)


class Host:
    def __init__(self, pipe):
        self.pipe, self.buf = pipe, {}

    def write(self, name, data):
        self.buf[name] = data

    def read(self, name, n):
        return self.buf[name][:n]

    def run(self, op):
        inputs = ("role", "root", "salt", "context") if op == START else ()
        self.pipe.stdin.write(bytes([op]) + b"".join(self.buf[n] for n in (*inputs, "len", "frame")))
        self.pipe.stdin.flush()
        out = self.pipe.stdout.read(CAPACITY + 3)
        assert len(out) == CAPACITY + 3
        self.buf.update(job=out[:1], len=out[1:3], frame=out[3:])


def exercise(engine, role, path, salt, stale=None):
    sim = isinstance(engine, Firmware)

    def run(op, data=b"", *, valid=False, length=None):
        size = len(data) if length is None else length
        if op == SEAL:
            data = bytes(8) + data
        original = data.ljust(CAPACITY, b"\xa5")
        assert len(original) == CAPACITY
        engine.write("len", size.to_bytes(2, "little"))
        engine.write("frame", original)
        timing = engine.run(op)
        status = engine.read("job", 1)[0]
        assert status == (DONE if valid else FAIL), (op, size, status, valid)
        output_size = int.from_bytes(engine.read("len", 2), "little")
        frame = engine.read("frame", CAPACITY)
        if not valid:
            assert frame == original and size == output_size
        elif sim and (op == START or size in (52, 512, 536)):
            print(op, size, "(elapsed us, active us, steps)", timing, flush=True)
        return frame[8:8+output_size] if op == OPEN else frame[:output_size]

    def start(who, route, valid):
        for k, v in dict(role=bytes([who]), root=ROOT_KEY, salt=salt,
                         context=MAC + bytes([route])).items():
            engine.write(k, v)
        run(START, valid=valid)

    run(SEAL, b"unbound")
    run(OPEN, bytes(24))
    start(2, path, False)
    start(role, 0, False)
    start(role, path, True)
    if stale is not None:
        run(OPEN, stale)
    start(role, path, False)  # repeat setup cannot reset counters
    run(SEAL, length=513)
    run(OPEN, length=537)
    run(OPEN, length=65535)
    msg = b"public fixture"
    other = role ^ 1
    incoming = reference(salt, other, 1, msg, path)
    outgoing = run(SEAL, msg, valid=True)
    assert outgoing == reference(salt, role, 1, msg, path)
    run(OPEN, outgoing)  # reflection
    for frame in [reference(salt, other, 1, msg, 3-path),
                  reference(salt, other, 1, msg, path, mac=MAC[:-1] + b"\x02"),
                  reference(salt, other, 1, msg, path, key=bytes(16)),
                  incoming[:-1], incoming + b"\0", incoming[:7]]:
        run(OPEN, frame)
    for off in range(len(incoming)):
        bad = bytearray(incoming)
        bad[off] ^= 128
        run(OPEN, bytes(bad))
    # Neither a large altered counter nor a bad tag advances the window.
    assert run(OPEN, incoming, valid=True) == msg
    run(OPEN, incoming)
    start(role, path, False)
    run(OPEN, incoming)
    rng = random.Random(42)
    sizes = [0, 1, 16, 52, 512] if sim else list(range(513))
    for seq, n in enumerate(sizes, 2):
        payload = rng.randbytes(n)
        frame = run(SEAL, payload, valid=True)
        assert frame == reference(salt, role, seq, payload, path)
        inbox = reference(salt, other, seq + 1, payload, path)
        assert run(OPEN, inbox, valid=True) == payload
        run(OPEN, inbox)
    run(OPEN, reference(salt, other, 2, msg, path))  # delayed across a gap
    high = reference(salt, other, 0xffffffff, msg, path)
    assert run(OPEN, high, valid=True) == msg
    run(OPEN, high)
    run(OPEN, reference(salt, other, 0, msg, path))
    if sim:
        # The final sequence can be used once, never wrapped to zero.
        engine.write("tx", bytes.fromhex("fffffffe"))
        assert run(SEAL, msg, valid=True) == reference(salt, role, 0xffffffff, msg, path)
        run(SEAL, msg)
        run(SEAL, msg)
        engine.report()
    print("PASS record", role, path, len(sizes), "sizes plus replay and malformed records", flush=True)
    return high


def main(args):
    # A simulated reboot discards keys and counters. Provision fresh
    # synthetic contributions for each KDF and check the old record fails.
    if args.image:
        from rtlsim_ctl import Sim
        assert args.board and args.image.name.endswith("-probe-record.bin")
        with Sim(str(args.image), board=args.board, args=("--quiet",),
                 map=str(args.image.parent / "rtlplayground.map")) as sim:
            stale = exercise(Firmware(sim, "record"), 0, 1, bytes(range(32)))
            sim.reset()
            exercise(Firmware(sim, "record"), 0, 1, bytes(range(32, 64)), stale)
            sim.reset()
            exercise(Firmware(sim, "record"), 0, 2, bytes(range(64, 96)))
        return
    cc, runner, flags = os.environ.get("HOSTCC", "cc"), [], ["-O2"]
    if args.mips:
        tc, = Path(os.environ["STAGING_DIR"]).resolve().glob("toolchain-mips_24kc_*")
        cc, runner, flags = tc / "bin/mips-openwrt-linux-gcc", ["qemu-mips", "-L", tc], ["-Os"]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-no-pie"]
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "record"
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", "-DM4_RECORD", *flags, "-o", out,
                        "crypto/record.c", "crypto/record_test.c", "crypto/probe.c", "crypto/digest.c"],
                       cwd=ROOT, check=True)
        for role in (0, 1):
            for path in (1, 2):
                with subprocess.Popen([*runner, out], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as pipe:
                    try:
                        exercise(Host(pipe), role, path, bytes(range(32)))
                    finally:
                        pipe.stdin.close()
                        assert pipe.wait(timeout=5) == 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--sanitize", action="store_true")
    mode.add_argument("--mips", action="store_true")
    mode.add_argument("--image", type=Path)
    parser.add_argument("--board")
    main(parser.parse_args())
