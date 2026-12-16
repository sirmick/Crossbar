"""Synthetic M3EA bridge. No arguments runs host checks without rtlsim."""
import ctypes
import hashlib
from pathlib import Path
import re
import sys

from compile_test import SCHEMAS, rc

HOST = ctypes.CDLL(str(Path(__file__).parent / "build/sim-apply.so"))
TRIAL = "m3ea-trial"


def check(ok, detail):
    if not ok:
        raise RuntimeError(detail)


def publish(machine, image=None):
    # Pin the public config.txt fixture. Never import arbitrary operator settings.
    schema = SCHEMAS[machine]
    lines = ["set mgmt.ip 192.168.10.247", "set mgmt.gateway 192.168.10.1",
             "set mgmt.netmask 255.255.255.0"]
    factory = rc.txt2bin(schema, lines)
    if image:
        # DEFAULT_CONFIG_START in layout.h for compact applications.
        check(image.read_bytes()[0x39000:0x39000 + len(factory)] == factory,
              "unexpected factory RC1")
    data = rc.txt2bin(schema, lines + ["set sys.hostname " + TRIAL])
    skipped = []
    check(rc.bin2txt(schema, data, skipped=skipped) ==
          ["sys.hostname " + TRIAL] + rc.bin2txt(schema, factory) and not skipped,
          "only a hostname change is supported")
    digest = ctypes.create_string_buffer(32)
    check(HOST.publish_fixture(bytes(data), len(data), digest), "publication")
    check(digest.raw == hashlib.sha256(data).digest(), "digest")
    return data, b"\x01" + len(data).to_bytes(2, "little") + digest.raw


def host_checks():
    for machine in SCHEMAS:
        publish(machine)
        attempt = HOST.start_trial()
        check(attempt and not HOST.start_trial(), "dispatch")
        check(not HOST.response(attempt + 1, 0, 100), "wrong attempt")
        check(not HOST.response(attempt, 1, 200), "wrong path")
        check(HOST.response(attempt, 0, 300), "matching response")
        check(HOST.confirmed(attempt, 400), "RAM result")
        publish(machine)
        check(HOST.expired(HOST.start_trial(), 60000), "timeout")
        publish(machine)
        check(HOST.interrupted(HOST.start_trial()), "reboot")
        print(machine, "host checks passed")


def exercise(image, board):
    from rtlsim_ctl import Sim

    machine = board.stem.upper()
    check(machine in SCHEMAS and image.name.startswith("rtlplayground-v")
          and image.name.endswith(f"-{machine}-compact-digest-1-strict-rx-sim.bin"),
          "expected matching RX=sim compact application image")
    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    flash = [i for i, name in enumerate(states) if name.startswith("S_FL_")]
    check(flash, "missing flash counters")

    def prompt():
        check(sim.run_until_uart(r"\n> $", max_ms=30000) is not None, "UART timeout")
        sim.run(10)
        return sim.uart_text()

    def hostname():
        sim.uart_write("get sys.hostname\r")
        reply = prompt()
        names = re.findall(r"^sys\.hostname ([^\r\n]+)", reply, re.M)
        check(len(names) == 1 and "\nok\n" in reply, repr(reply))
        return names[0]

    def no_flash():
        base = sim.sym("sched_st_runs")[1]
        check(all(sim.peek(f"x:{base + 2*i}", 2) == bytes(2) for i in flash),
              "unexpected flash job")

    def job():
        return sim.peek("sim_job", 1)[0]

    def idle():
        prompt()
        sim.run(1100)
        name = hostname()
        check(job() == 0 and name != TRIAL, ("unexpected dispatch", job(), name))
        no_flash()
        return name

    def elapsed():
        return (sim.time()[1] - start) // 1000

    for case in ("reboot", "confirm", "timeout", "wrong-id", "wrong-path", "at-deadline"):
        data, offer = publish(machine, image)
        with Sim(str(image), board=str(board), args=("--quiet",),
                 map=str(image.parent / "rtlplayground.map")) as sim:
            original = idle()
            attempt = HOST.start_trial()
            check(attempt, "operator dispatch denied")
            start = sim.time()[1]
            sim.poke("sim_payload", data)
            sim.poke("sim_offer", offer)
            sim.poke("sim_job", b"\x06")
            sim.run_until("sim_job", ">", 6, width=1, max_ms=15000)
            check(job() == 7, ("trial failed", job()))
            applied = elapsed()
            # OM is busy. Read the live name written by om_sys.c's apply handler.
            check(sim.peek("hostname", 24).split(b"\0", 1)[0] == TRIAL.encode()
                  and job() == 7, "missing trial hostname")
            no_flash()

            if case == "reboot":
                interrupted_at = elapsed()
                sim.reset()
                check(HOST.interrupted(attempt), "attempt resumed")
                check(idle() == original, "reboot changed hostname")
                check(not HOST.response(attempt, 0, interrupted_at + sim.time()[1] // 1000), "stale response")
                print(machine, case, original, flush=True)
                continue

            if case != "timeout":
                accepted = HOST.response(attempt + (case == "wrong-id"),
                                         case == "wrong-path", elapsed())
                check(accepted == (case in ("confirm", "at-deadline")), ("response", case))
                if case == "at-deadline":
                    # Delay confirmation delivery until the firmware's first expired tick.
                    deadline = int.from_bytes(sim.peek("om_deadline", 2), "little")
                    hit = sim.run_until("ticks", "==", deadline, width=2, max_ms=62000)
                    check(hit is not None and job() == 7 and
                          int.from_bytes(sim.peek("ticks", 2), "little") == deadline,
                          "missed firmware deadline")
                if accepted:
                    sim.poke("sim_job", b"\x08")

            sim.run_until("sim_job", ">", 8, width=1, max_ms=65000)
            end = elapsed()
            terminal = job()
            merged = int.from_bytes(sim.peek("sim_result", 2), "little")
            if case == "confirm":
                check(terminal == 9 and merged == len(data), ("confirmation", terminal, merged))
                check(HOST.confirmed(attempt, end), "RAM result rejected")
                sim.run(61000)  # Check RAM beyond the original rollback deadline.
            else:
                check(terminal == 10 and 59000 <= end - applied <= 62000,
                      ("rollback", terminal, end - applied))
                if case == "at-deadline":
                    check(HOST.uncertain(attempt, end), "sent confirmation remains uncertain")
                else:
                    check(HOST.expired(attempt, end), "expected controller expiry")
                sim.run(1100)
            final = hostname()
            no_flash()
            check(job() == terminal, "terminal state changed")
            check(final == (TRIAL if case == "confirm" else original), (case, final))
            print(machine, case, final, "job", terminal, "result", merged,
                  "trial ms", end - applied, flush=True)


if __name__ == "__main__":
    if len(sys.argv) == 1:
        host_checks()
    else:
        exercise(*map(Path, sys.argv[1:]))
