"""M3EN. Run one compact application in a fresh unshare --net namespace."""
import argparse
import fcntl
import os
from pathlib import Path
import re
import secrets
import select
import struct
import subprocess
import sys
import tempfile

from routed_test import GW, HERE, PORT, SERVER, check, daemon, ip, network, provision

TFTP = 1069
PHY = 4  # Copper port present on both compact boards.
NAME = "m3en-probe"
BOARDS = ("KEEPLINK_KP_9000_9XHPML_V1_2", "SWGT024_V2_0_UNMANAGED")


def fixture(d, mac, machine, image):
    device = d / "registry" / mac.hex()
    source = device / "config.om"
    factory = ["set mgmt.ip 192.168.10.247", "set mgmt.gateway 192.168.10.1",
               "set mgmt.netmask 255.255.255.0"]

    def compile_config(lines):
        source.write_text("\n".join(lines) + "\n")
        subprocess.run([HERE / "build/rtlpg-compile", machine, source, d / "reference"],
                       check=True, timeout=5)
        return (d / "reference").read_bytes()

    baseline = compile_config(factory)
    check(image.read_bytes()[0x39000:0x39000 + len(baseline)] == baseline,
          "unexpected compact factory configuration")
    return compile_config(factory + ["set sys.hostname " + NAME])


def exercise(sim, tap, d, enter, machine, image):
    # Control mode excludes --nic. Relay one physical port to the TAP and
    # retain only counters. The static registration contains the passkey.
    sim.link(PHY, True)
    sim.nic_capture()
    queries = reads = acks = 0
    original = None
    disconnected = False

    def pump(ms):
        nonlocal queries, reads, acks
        sim.run(ms)
        if original is not None:
            check(sim.peek("hostname", 24).split(b"\0", 1)[0] == original.encode(),
                  "live hostname changed")
        for _, port, frame in sim.nic_read():
            if port != PHY:
                continue
            if frame[12:15] == b"\x08\x00\x45" and frame[23] == 17:
                dst = int.from_bytes(frame[36:38], "big")
                payload = frame[42:]
                if dst == PORT and payload[6:12] == b"RTLC\x01\x06":
                    queries += 1
                if disconnected and dst == PORT:
                    continue
                if dst == TFTP and payload.startswith(b"\0\1config.bin\0octet\0"):
                    reads += 1
                if dst != PORT and payload.startswith(b"\0\4\0\1"):
                    acks += 1
            os.write(tap, frame)
        while select.select([tap], [], [], 0)[0]:
            frame = os.read(tap, 65536)
            if frame[12:14] in (b"\x08\x00", b"\x08\x06"):
                check(sim.nic_inject(PHY, frame), "TAP frame dropped")

    def cli(line=""):
        if line:
            try:
                sim.uart_write(line + "\r")
            except Exception:
                raise RuntimeError("UART write failed") from None
        check(sim.run_until_uart(r"\n\*?> $", max_ms=30000) is not None, "CLI timeout")
        pump(10)
        reply = sim.uart_text()
        check(not line or "\nok\n" in reply, "CLI command failed")
        return reply

    def field(key):
        match = re.search(r"^" + re.escape(key) + r" (\S+)", cli("get " + key), re.M)
        check(match, "missing " + key)
        return match[1]

    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    flash = [i for i, name in enumerate(states) if name.startswith("S_FL_")]
    check(flash, "missing flash counters")

    def job():
        return sim.peek("sim_job", 1)[0]

    def unchanged():
        check(field("sys.hostname") == original, "hostname changed")
        base = sim.sym("sched_st_runs")[1]
        check(all(sim.peek(f"x:{base + 2*i}", 2) == bytes(2) for i in flash),
              "unexpected flash job")

    def online(minimum):
        for _ in range(400):
            pump(100)
            if status.exists() and f"checkins={minimum}\n" in status.read_text():
                pump(150)
                check(field("state.controller.status") == "online" and
                      int(field("state.controller.acks")) >= minimum, "missing firmware ACK")
                return
        raise AssertionError("missing daemon check-in")

    cli()
    mac = sim.peek("board_mac", 6)
    original = field("sys.hostname")
    build = field("state.sys.version")
    check(original != NAME and job() == 0, "unexpected boot state")
    key = secrets.token_hex(16)
    provision(d, key.encode(), mac)
    expected = fixture(d, mac, machine, image)
    status = d / "run" / mac.hex()

    def publish(version, revision):
        subprocess.run([HERE / "build/rtlpg-publish", d / "registry", mac.hex(":"),
                        machine, version, str(revision)], check=True, timeout=5)

    def request(result):
        start = sim.time()[1]
        sim.poke("sim_job", b"\x01")
        busy = False
        while sim.time()[1] - start < 30000000:
            pump(20)
            current = job()
            busy |= current == 2
            if current in (4, 5):
                break
        check(busy and current == result, f"expected job {result}, got {current}")
        merged = int.from_bytes(sim.peek("sim_result", 2), "little")
        print(machine, "job", current, "elapsed us", sim.time()[1] - start,
              "merged bytes", merged, "queries/RRQ/ACK", queries, reads, acks, flush=True)
        return merged

    publish(build, 1)
    with daemon(d, enter, mac=mac, tftp=TFTP):
        cli("set controller.address " + SERVER)
        cli("set controller.passkey " + key)
        cli("apply")
        online(1)
        online(2)
        unchanged()
        check(job() == queries == reads == 0, "unrequested receipt")
        merged = request(4)
        check(queries and reads and acks, "missing query or TFTP exchange")
        check(len(expected) < merged <= 4096 and sim.peek("om_input", len(expected)) == expected,
              "wrong public bytes or missing local binding")
        unchanged()
        counts = queries, reads
        online(3)
        check(counts == (queries, reads), "unrequested retry")
        publish("wrong-build", 2)
        check(request(5) == 0 and queries > counts[0] and reads == counts[1],
              "unexpected wrong-build outcome")
        unchanged()
        counts = queries, reads
        online(4)
        check(counts == (queries, reads), "retry after failure")
        unchanged()
        publish(build, 3)
        disconnected = True
        for _ in range(160):
            pump(500)
        check(field("state.controller.status") == "offline", "expected heartbeat expiry")
        disconnected = False
        online(5)
        for _ in range(30):
            pump(100)
        check(counts == (queries, reads), "unrequested receipt on reconnect")
        unchanged()
        print("stack left B", field("state.health.stack_headroom"),
              "pass max us", field("state.sched.pass_max_us"),
              "ctrl max us", field("state.sched.task.ctrl.max_us"))
        check(field("state.health.hw_timeouts") == "0", "hardware timeout")
        check(sim.peek("sched_overruns", 2) == bytes(2), "scheduler overrun")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--ovs", type=Path, default=Path("/home/mick/src/ovs-rtlpg"))
    args = parser.parse_args()
    image = args.image
    machine = next((m for m in BOARDS if image.name.endswith(
        f"-{m}-compact-digest-1-strict-rx-routed.bin")), None)
    check(machine and image.name.startswith("rtlplayground-v"), "expected RX=routed application")
    os.umask(0o077)
    with network() as enter, tempfile.TemporaryDirectory() as tmp:
        sys.path.insert(0, str(args.ovs / "tests"))
        from rtlsim_ctl import Sim
        board = args.ovs / "boards" / (machine.lower() + ".json")
        with open("/dev/net/tun", "r+b", buffering=0) as tap:
            # Linux TUNSETIFF, IFF_TAP | IFF_NO_PI. Closing tap removes it.
            fcntl.ioctl(tap, 0x400454ca, struct.pack("16sH", b"tap0", 0x1002))
            ip("link", "set", "tap0", "address", "02:00:00:00:00:25", "up")
            ip("addr", "add", GW + "/24", "dev", "tap0")
            with Sim(str(image), board=str(board), map=str(image.parent / "rtlplayground.map"),
                     args=("--quiet",), stderr=subprocess.DEVNULL) as sim:
                exercise(sim, tap.fileno(), Path(tmp), enter, machine, image)
    print("PASS", machine)


if __name__ == "__main__":
    main()
