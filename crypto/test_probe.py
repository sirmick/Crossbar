"""M4 offline probe. Only public test vectors and deterministic fixtures."""
import argparse
import hashlib
import hmac
import os
from pathlib import Path
import random
import re
import subprocess
import tempfile

from cryptography.hazmat.primitives.ciphers.aead import AESGCM, ChaCha20Poly1305

SEAL, OPEN, HMAC, BUSY, DONE, FAIL = range(1, 7)
ROOT = Path(__file__).resolve().parents[1]


class Host:
    def __init__(self, pipe):
        self.pipe = pipe
        self.inputs = {}

    def write(self, name, data):
        self.inputs[name] = data

    def read(self, name, n):
        return self.inputs[name][:n]

    def run(self, op):
        data = bytes([op]) + b"".join(self.inputs[k].ljust(n, b"\0") for k, n in [
            ("len", 2), ("aad_len", 1), ("key", 32), ("nonce", 12),
            ("aad", 64), ("body", 512), ("tag", 32)])
        self.pipe.stdin.write(data)
        self.pipe.stdin.flush()
        reply = self.pipe.stdout.read(545)
        assert len(reply) == 545, "short probe result"
        self.inputs.update(job=reply[:1], body=reply[1:513], tag=reply[513:])


def host(args):
    cc = os.environ.get("HOSTCC", "cc")
    runner = []
    flags = ["-O2"]
    if args.mips:
        tc, = Path(os.environ["STAGING_DIR"]).resolve().glob("toolchain-mips_24kc_*")
        cc = tc / "bin/mips-openwrt-linux-gcc"
        runner = ["qemu-mips", "-L", tc]
        flags = ["-Os"]
    if args.sanitize:
        flags += ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-no-pie"]
    if args.suite == "aes":
        flags.append("-DM4_AES")
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp) / "probe"
        subprocess.run([cc, "-std=c11", "-Wall", "-Wextra", "-Werror", *flags, "-o", out,
                        "crypto/probe.c", "crypto/digest.c", "crypto/probe_test.c"], cwd=ROOT, check=True)
        with subprocess.Popen([*runner, out], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as pipe:
            try:
                test(Host(pipe), args.suite)
            finally:
                pipe.stdin.close()
                assert pipe.wait(timeout=5) == 0


class Firmware:
    def __init__(self, sim, prefix="probe"):
        self.prefix = prefix + "_"
        self.sim = sim
        assert sim.run_until_uart(r"\n> $", max_ms=30000) is not None
        sim.run(20)
        sim.uart_read()

    def write(self, name, data):
        base = self.sim.sym(self.prefix + name)[1]
        for i in range(0, len(data), 128):
            self.sim.poke(f"x:{base+i}", data[i:i+128])

    def read(self, name, n):
        return self.sim.peek(self.prefix + name, n) if n else b""

    def run(self, op):
        self.write("job", bytes([op]))
        # Include initialization. Count only the interval inside the task
        # for active time, excluding waits and unrelated scheduler passes.
        total = 0
        for step in range(1, 1025):
            entry = self.sim.run_until_pc(self.prefix + "step", max_ms=200)
            assert entry is not None, "no crypto slice"
            if step == 1:
                start = entry
            end = self.sim.run_until_pc("sched_m_step_end", max_ms=200)
            assert end is not None, "crypto slice did not return"
            total += end - entry
            if self.read("job", 1)[0] != BUSY:
                return (end - start, total, step)
        raise AssertionError("probe did not finish")

    def report(self):
        self.sim.run(20)
        self.sim.uart_write("get state.sched.task.rxsim.max_us state.sched.overruns state.health.stack_headroom\r")
        assert self.sim.run_until_uart(r"\n> $", max_ms=5000) is not None
        out = self.sim.uart_text()
        for key in ["sched.task.rxsim.max_us", "sched.overruns", "health.stack_headroom"]:
            value = int(re.search(r"^state\." + re.escape(key) + r" (\d+)", out, re.M)[1])
            print(key, value, flush=True)
            if key == "sched.overruns":
                assert value == 0
            if key.endswith("max_us"):
                assert value < 50000


def vectors(suite):
    if suite == "chacha":
        # RFC 8439, section 2.8.2
        yield (bytes(range(128, 160)), bytes.fromhex("070000004041424344454647"),
               bytes.fromhex("50515253c0c1c2c3c4c5c6c7"),
               b"Ladies and Gentlemen of the class of '99: If I could offer you only one tip "
               b"for the future, sunscreen would be it.",
               bytes.fromhex("1ae10b594f09e26a7e902ecbd0600691"))
    else:
        yield (bytes(16), bytes(12), b"", bytes(16),
               bytes.fromhex("ab6e47d42cec13bdf53a67b21257bddf"))


def test(engine, suite):
    sim = isinstance(engine, Firmware)
    ref = ChaCha20Poly1305 if suite == "chacha" else AESGCM
    rng = random.Random(8439)

    def job(op, key, nonce, aad, payload, tag=b""):
        engine.write("key", key.ljust(32, b"\0"))
        engine.write("nonce", nonce)
        engine.write("aad", aad)
        engine.write("aad_len", bytes([len(aad)]))
        engine.write("len", len(payload).to_bytes(2, "little"))
        engine.write("body", payload)
        engine.write("tag", tag.ljust(32, b"\0"))
        elapsed = engine.run(op)
        return (engine.read("job", 1)[0], engine.read("body", len(payload)),
                engine.read("tag", 32 if op == HMAC else 16), elapsed)

    cases = list(vectors(suite))
    edges = [0, 1, 15, 16, 17, 32, 46, 52, 63, 64, 65, 127, 128, 511, 512]
    sizes = edges if sim else [*range(513), *[rng.randrange(513) for _ in range(500)]]
    for i, n in enumerate(sizes):
        alen = [0, 1, 15, 16, 17, 32, 63, 64][i % 8]
        cases.append((rng.randbytes(32 if suite == "chacha" else 16), rng.randbytes(12),
                      rng.randbytes(alen), rng.randbytes(n), None))
    for idx, (key, nonce, aad, msg, kat) in enumerate(cases):
        result = ref(key).encrypt(nonce, msg, aad)
        ct, tag = result[:-16], result[-16:]
        if kat:
            assert tag == kat
        status, data, mac, enc = job(SEAL, key, nonce, aad, msg)
        assert status == DONE and data == ct, ("encrypt", idx, len(msg))
        assert mac == tag, ("tag", idx, len(msg))
        status, data, _, dec = job(OPEN, key, nonce, aad, ct, tag)
        assert status == DONE and data == msg, ("decrypt", idx)
        if sim:
            print("bytes", len(msg), "aad", len(aad), "seal/open (elapsed us, active us, steps)", enc, dec, flush=True)
        for off in (range(16) if idx == 0 else [idx % 16]):
            bad = bytearray(tag)
            bad[off] ^= 1
            status, data, _, _ = job(OPEN, key, nonce, aad, ct, bytes(bad))
            assert status == FAIL and data == ct, ("bad tag", idx, off)
        if idx == 0:
            for badkey, badnonce, badaad, badct in [
                (bytes([key[0] ^ 1]) + key[1:], nonce, aad, ct),
                (key, bytes([nonce[0] ^ 1]) + nonce[1:], aad, ct),
                (key, nonce, aad + b"x", ct),
                (key, nonce, aad, ct[:-1] + bytes([ct[-1] ^ 1]))
            ]:
                status, data, _, _ = job(OPEN, badkey, badnonce, badaad, badct, tag)
                assert status == FAIL and data == badct
    if sim:
        engine.report()
    for n in [8, 0, 55, 56, 64, 512]:
        key, msg = (b"\x0b"*20, b"Hi There") if n == 8 else (rng.randbytes(32), rng.randbytes(n))
        status, data, mac, elapsed = job(HMAC, key, bytes(12), b"", msg)
        assert status == DONE and data == msg and mac == hmac.digest(key, msg, hashlib.sha256)
        if n == 8:  # RFC 4231, case 1
            assert mac.hex() == "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7"
        if sim:
            print("HMAC bytes", n, "(elapsed us, active us, steps)", elapsed, flush=True)
    for size, alen in [(513, 0), (0, 65), (65535, 0)]:
        engine.write("len", size.to_bytes(2, "little"))
        engine.write("aad_len", bytes([alen]))
        engine.run(SEAL)
        assert engine.read("job", 1)[0] == FAIL
    if sim:
        engine.report()
    print("PASS", suite, len(cases), "AEAD cases plus HMAC and rejection checks")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--suite", choices=("chacha", "aes"), required=True)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--sanitize", action="store_true")
    mode.add_argument("--mips", action="store_true")
    mode.add_argument("--image", type=Path)
    parser.add_argument("--board")
    args = parser.parse_args()
    if args.image:
        from rtlsim_ctl import Sim
        assert args.board and args.image.name.endswith("-probe-" + args.suite + ".bin")
        with Sim(str(args.image), board=args.board, args=("--quiet",),
                 map=str(args.image.parent / "rtlplayground.map")) as sim:
            test(Firmware(sim), args.suite)
    else:
        host(args)
