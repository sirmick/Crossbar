"""Run the DIGEST=sim mailbox with the rtlsim control client on PYTHONPATH."""
import hashlib
from pathlib import Path
import sys

from rtlsim_ctl import Sim


def exercise(image, board):
    with Sim(str(image), board=board, args=("--quiet",), map=str(image.parent / "rtlplayground.map")) as sim:
        prompt = r"\n> $"
        if sim.run_until_uart(prompt, max_ms=30000) is None:
            raise RuntimeError(repr(sim.uart_text()[-150:]))
        sim.run(10)
        sim.uart_read()
        data = bytes(range(256)) * 16
        _, base, _ = sim.sym("digest_input")
        for offset in range(0, len(data), 128):
            sim.poke(f"x:{base + offset}", data[offset:offset+128])
        for size in (0, 55, 56, 64, 4096, 4097):
            sim.poke("digest_size", size.to_bytes(2, "little"))
            sim.poke("digest_job", b"\x01")
            start = sim.run_until("digest_job", "!=", 1, width=1, max_ms=2000)
            finish = sim.run_until("digest_job", ">", 2, width=1, max_ms=30000)
            if start is None or finish is None:
                raise RuntimeError(f"timeout at {size}")
            status = sim.peek("digest_job", 1)[0]
            if size > 4096:
                if status != 4:
                    raise RuntimeError("oversize accepted")
            elif status != 3 or sim.peek("digest_output", 32) != hashlib.sha256(data[:size]).digest():
                raise RuntimeError(f"wrong result at {size}")
            print(size, "bytes OK,", finish - start, "us elapsed")
        sim.run(10)
        for command in ("get state.sched.task.ctrl", "get state.health"):
            sim.uart_read()
            sim.uart_write(command + "\r")
            if sim.run_until_uart(prompt, max_ms=2000) is None:
                raise RuntimeError(command)
            print(sim.uart_text())


if __name__ == "__main__":
    exercise(Path(sys.argv[1]), sys.argv[2])
