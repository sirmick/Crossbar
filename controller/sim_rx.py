"""One fresh serial-only rtlsim boot per dense synthetic receiver job."""
import hashlib
from pathlib import Path
import re
import sys

from rtlsim_ctl import Sim
from compile_test import SCHEMAS, declarations, rc


def dense(schema):
    lines = list(declarations(schema, False))
    for vlan in range(2, 65):
        lines.extend(f"set vlan.{vlan}.{field}"
                     for field in ("members all", "tagged all", "name " + "x"*15))
    return rc.txt2bin(schema, lines)


def exercise(image, board, mode, idle_us=None):
    payload = dense(SCHEMAS[board.stem.upper()])
    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    print(board.stem, ("idle", "Ethernet", "TFTP")[mode], len(payload), "bytes")
    with Sim(str(image), board=str(board), args=("--quiet",),
             map=str(image.parent / "rtlplayground.map")) as sim:
        def number(name, width=2):
            return int.from_bytes(sim.peek(name, width), "little")

        def counter(name, state):
            base = sim.sym(name)[1]
            return number(f"x:{base + 2 * states.index(state)}")

        def runs(state):
            return counter("sched_st_runs", state)

        def peak(state):
            # Same fixed-point fine timer conversion as sched_health.c.
            return counter("sched_st_max", state) * 25166 >> 12

        def wait(name, op, value):
            t = sim.run_until(name, op, value, width=1, max_ms=30000)
            if t is None:
                raise RuntimeError((name, number("sim_job", 1), number("sim_result")))
            return t

        def prompt():
            if sim.run_until_uart(r"\n> $", max_ms=30000) is None:
                raise RuntimeError(repr(sim.uart_text()[-150:]))
            sim.run(10)
            print(sim.uart_text()[-200:])
            sim.uart_read()

        def stats():
            if any(runs(s) for s in states if s.startswith("S_FL_")):
                raise RuntimeError("unexpected flash job")
            for key in ("health", "sched.task.ctrl", "sched.task.rxsim",
                        "sched.pass_max_us", "sched.overruns", "sched.load"):
                sim.uart_write(f"get state.{key}\r")
                prompt()

        prompt()
        stats()
        base = sim.sym("sim_payload")[1]
        for offset in range(0, len(payload), 128):
            sim.poke(f"x:{base + offset}", payload[offset:offset+128])
        sim.poke("sim_offer", bytes([mode]) + len(payload).to_bytes(2, "little")
                 + hashlib.sha256(payload).digest())
        before = runs("S_CTRL_TICK")
        start = sim.time()[1]
        if idle_us is not None:
            sim.run(idle_us / 1000)
            print("idle ctrl", runs("S_CTRL_TICK") - before)
            print("longest step", max((peak(s), s) for s in states))
            sim.run(10)
            stats()
            return
        sim.poke("sim_job", b"\x01")
        accepted = wait("sim_job", "==", 2)
        steps = runs("S_RXSIM_TICK")
        received = wait("sim_job", "==", 3)
        strict = wait("om_phase", "!=", 0)
        print("peak before first OM step completed", peak("S_RXSIM_TICK"))
        finish = wait("sim_job", ">", 3)
        ticks = runs("S_CTRL_TICK") - before
        merged = number("sim_result")
        print("us arm/receipt/hash-to-OM/strict/total", accepted-start, received-accepted,
              strict-received, finish-strict, finish-start, "merged", merged,
              "steps", runs("S_RXSIM_TICK") - steps + 1, "ctrl", ticks)
        print("longest step", max((peak(s), s) for s in states))
        if (number("sim_job", 1) != 4 or not len(payload) <= merged <= 4096
                or ticks < (finish - start) // 1010000):
            raise RuntimeError("validation or controller progress failed")
        sim.run(10)
        stats()
        if finish - start >= 15000000 or number("sched_overruns"):
            raise RuntimeError("timing gate failed")
        return finish - start


if __name__ == "__main__":
    image, board = map(Path, sys.argv[1:])
    if not image.name.startswith("rtlplayground-v") or not image.name.endswith("-rx-sim.bin"):
        raise ValueError("use the RX=sim application image without a loader")
    elapsed = exercise(image, board, 1)
    exercise(image, board, 2)
    exercise(image, board, 0, idle_us=elapsed)
