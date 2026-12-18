"""CPU boot and ordinary save on a disposable compact rtlsim flash, UART only."""
import argparse
from pathlib import Path
import re
import secrets
import subprocess
import sys
import tempfile

from apply_fixture import factory_offset
from compile_test import KEEP, SWGT, SCHEMAS, rc

START = 0x7f000
END = START + 4096
ERASED = b"\xff" * 4096
OLD, NEW = "boot-old", "boot-new"
ADDRESS = "192.0.2.2"
FACTORY = ["set mgmt.ip 192.168.10.247", "set mgmt.gateway 192.168.10.1",
           "set mgmt.netmask 255.255.255.0"]


def check(condition, message):
    if not condition:
        raise RuntimeError(message)


def exercise(image, ovs, directory, fixtures=None):
    sys.path.insert(0, str(ovs / "tests"))
    from rtlsim_ctl import Sim

    profiles = {"": "", "-digest-1-strict-rx-l2ram-save": "-l2save",
                "-digest-1-strict-rx-routedram-save": "-rtsave",
                "-digest-1-strict-rx-dualram-save": "-dualsave",
                "-digest-1-strict-rx-managed": "-managed"}
    targets = [(m, suffix) for m in (KEEP, SWGT) for tail, suffix in profiles.items()
               if image.name.endswith(f"-{m}-compact{tail}.bin")]
    app = image.read_bytes()
    check(len(targets) == 1 and image.name.startswith("rtlplayground-v") and
          len(app) == 0x3a000, "expected compact application")
    machine, suffix = targets[0]
    version = image.name[len("rtlplayground-"):].split(f"-{machine}-compact")[0]
    check(version.endswith(suffix), "wrong version suffix")
    factory = rc.txt2bin(SCHEMAS[machine], FACTORY)
    check(app.startswith(factory, factory_offset(image)), "unexpected factory RC1")
    board = ovs / "boards" / (machine.lower() + ".json")
    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    flash = [i for i, name in enumerate(states) if name.startswith("S_FL_")]
    check(len(flash) == 4, "missing flash counters")
    path = directory / "flash"
    blank = app.ljust(2**21 if machine == KEEP else 2**19, b"\xff")
    if fixtures is None:
        check(suffix in ("", "-managed"), "first image must allow local save")
        key = secrets.token_hex(16)
    else:
        writer, key, old, new, torn = fixtures
        check(suffix and writer == machine, "expected same-board SAVE=sim application")

    def start(sector):
        path.write_bytes(blank[:START] + sector + blank[END:])
        return Sim(board=str(board), flash=str(path), args=("--quiet",),
                   map=str(image.parent / "rtlplayground.map"), stderr=subprocess.DEVNULL)

    def startup():
        data = path.read_bytes()
        check(data[:START] == blank[:START] and data[END:] == blank[END:],
              "write outside startup sector")
        return data[START:END]

    def send(line):
        try:
            sim.uart_write(line + "\r")
        except Exception:
            raise RuntimeError("UART write failed") from None

    def cli(line=""):
        if line:
            send(line)
        check(sim.run_until_uart(r"\n\*?> $", max_ms=30000) is not None, "UART timeout")
        sim.run(10)
        reply = sim.uart_text()
        check(not line or "\nok\n" in reply, "CLI failed")
        return reply

    def expect(**fields):
        reply = cli("get " + " ".join(fields))
        for field, value in fields.items():
            check(f"\n{field} {value}\n" in reply, "unexpected " + field)

    def idle():
        if suffix == "-managed":
            check(sim.peek("deploy_job", 1) == bytes(1), "unrequested deployment")
        elif suffix:
            check(sim.peek("sim_job", 1) == b"\0" and sim.peek("sim_result", 2) == bytes(2),
                  "unexpected managed job")
        base = sim.sym("sched_st_runs")[1]
        check(all(sim.peek(f"x:{base + i*2}", 2) == bytes(2) for i in flash),
              "unexpected flash job")

    def boot(sector, fmt, name=None):
        cli()
        idle()
        expect(**{"state.sys.version": version})
        for _ in range(12):
            sim.run(100)
            idle()
        default = "RTLPlayground-" + sim.peek("board_mac", 6)[-3:].hex()
        expect(**{"sys.hostname": name or default, "mgmt.ip": "192.168.10.247"})
        expect(**{"state.controller.status": "connecting" if name else "searching",
                  "state.controller.address": ADDRESS if name else "0.0.0.0"})
        size = sim.sym("cfg_cand")[1] - sim.sym("cfg_run")[1]
        check(size > 0 and size == sim.sym("cfg_roll")[1] - sim.sym("cfg_cand")[1],
              "unexpected config layout")
        running = sim.peek("cfg_run", size)
        check(running == sim.peek("cfg_cand", size) and
              (key.encode() in running) == bool(name), "binding or candidate mismatch")
        length = 8 + int.from_bytes(sector[4:6], "little") if fmt == "ok" else 0
        cfg = cli("get state.cfg")
        for field, value in {"format": fmt, "saved_bytes": length, "pending": 0,
                             "load.skipped": 0, "save": "idle", "apply": "idle",
                             "dirty": "off" if length else "on"}.items():
            check(f"\nstate.cfg.{field} {value}\n" in cfg, "unexpected cfg." + field)
        idle()
        check(startup() == sector, "startup changed during boot")
        return running

    def save():
        cli("save")
        expect(**{"state.cfg.save": "done", "state.cfg.dirty": "off"})
        sector = startup()
        end = 8 + int.from_bytes(sector[4:6], "little")
        check(sector.startswith(b"\0RC1") and end <= len(sector) and
              rc.crc16(sector[8:end]) == int.from_bytes(sector[6:8], "little") and
              sector[end:] == ERASED[end:], "invalid ordinary save")
        return sector

    def damaged_cases(saved):
        yield "erased", ERASED, "blank"
        yield "torn header", saved[:4] + ERASED[4:8] + saved[8:], "bad"
        yield "bad CRC", saved[:6] + bytes([saved[6] ^ 1]) + saved[7:], "bad"

    def hostname_only(previous, current):
        check(previous.count(OLD.encode()) == 1 and
              previous.replace(OLD.encode(), NEW.encode()) == current, "non-hostname change")

    if fixtures is not None:
        # Each start creates a fresh chip. Only the ordinary writer issues save.
        with start(old) as sim:
            previous = boot(old, "ok", OLD)
        with start(new) as sim:
            current = boot(new, "ok", NEW)
            hostname_only(previous, current)
            sim.reset()
            check(boot(new, "ok", NEW) == current, "reset changed settings")
        print(machine, version, "offline cold boots and new reset passed", flush=True)
        defaults = None
        for case, damaged, fmt in (*damaged_cases(new), ("power cut", torn, "blank")):
            with start(damaged) as sim:
                running = boot(damaged, fmt)
                if defaults is None:  # erased startup
                    defaults = running
                check(running == defaults, "factory fallback")
                print(machine, version, case, "cold fallback passed", flush=True)
        return

    with start(ERASED) as sim:
        defaults = boot(ERASED, "blank")
        cli("set controller.address " + ADDRESS)
        cli("set controller.passkey " + key)
        cli("set sys.hostname " + OLD)
        cli("apply")
        old = save()
        sim.reset()
        previous = boot(old, "ok", OLD)
        cli("set sys.hostname " + NEW)
        cli("apply")
        new = save()
        sim.reset()
        current = boot(new, "ok", NEW)
        hostname_only(previous, current)
        print(machine, version, "old and new offline resets passed", flush=True)

    with start(old) as sim:
        boot(old, "ok", OLD)
        cli("set sys.hostname " + NEW)
        cli("apply")
        send("save")
        # om_save_chunk programs the records first, then the eight-byte header.
        hit = sim.run_until("fl_addr", ">", START + 16, width=4, max_ms=5000)
        check(hit is not None and sim.peek("fl_kind", 1) == b"\x02", "missed FL_SAVE")
        sim.powercut()
        torn = startup()
        end = 8 + int.from_bytes(new[4:6], "little")
        check(any(torn == ERASED[:8] + new[8:i] + ERASED[i:] for i in range(16, end))
              and torn[8:] != new[8:], "missing partial records")
        check(boot(torn, "blank") == defaults, "power cut fallback")
        print(machine, "power cut during programming passed", flush=True)

    for case, damaged, fmt in damaged_cases(new):
        with start(damaged) as sim:
            check(boot(damaged, fmt) == defaults, "factory fallback")
            restored = save()
            check(restored == factory.ljust(4096, b"\xff"), "unexpected recovery save")
            sim.reset()
            check(boot(restored, "ok") == defaults, "factory save reboot")
            print(machine, case, "fallback and explicit recovery passed", flush=True)
    return machine, key, old, new, torn


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("writer", type=Path, help="ordinary compact application")
    parser.add_argument("--reader", type=Path, action="append", default=[],
                        help="same-board SAVE=sim application (repeatable)")
    parser.add_argument("--ovs", type=Path, default=Path("/home/mick/src/ovs-rtlpg"))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        fixtures = exercise(args.writer, args.ovs, Path(tmp))
        for reader in args.reader:
            exercise(reader, args.ovs, Path(tmp), fixtures)
