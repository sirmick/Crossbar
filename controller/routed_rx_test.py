"""M3EN. Run one compact application in a fresh unshare --net namespace."""
import argparse
import fcntl
import os
from pathlib import Path
import re
import secrets
import select
import socket
import struct
import subprocess
import sys
import tempfile
import time

from routed_test import GW, HERE, PORT, SERVER, check, daemon, ip, network, provision

TFTP = 1069
PHY = 4  # Copper port present on both compact boards.
NAME = "m3en-probe"
BOARDS = ("KEEPLINK_KP_9000_9XHPML_V1_2", "SWGT024_V2_0_UNMANAGED")


def fixture(d, mac, machine, image, size):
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
    lines = factory + ["set sys.hostname " + NAME]
    if size > 512:
        # Each full VLAN adds 29 bytes. Shorten the last name by 14 bytes
        # for two complete DATA blocks and an empty terminal block.
        for vlan in range(2, 36):
            name = "x" if vlan == 35 and size == 1024 else "x" * 15
            lines.extend(f"set vlan.{vlan}.{value}"
                         for value in ("members all", "tagged all", "name " + name))
    data = compile_config(lines)
    check(len(data) == size, "unexpected fixture length")
    return data


def udp(frame):
    # Untagged IPv4, no options. Exclude Ethernet padding on short blocks.
    if len(frame) < 42 or frame[12:15] != b"\x08\x00\x45" or frame[23] != 17:
        return None, None, b""
    src, dst, length = struct.unpack_from("!HHH", frame, 34)
    return src, dst, frame[42:34 + length]


class Transfer:
    """Require alternating exact DATA and ACK datagrams on the same ports."""

    def __init__(self, expected, drop):
        self.expected = expected
        self.drop = drop
        self.client_port = None
        self.ports = None
        self.block = 1
        self.pending = False
        self.deadline = None
        self.acks = []

    def data(self, src, dst, payload):
        check(dst == self.client_port, "DATA did not return to RRQ port")
        if self.ports is None:
            self.ports = src, dst
        offset = (self.block - 1) * 512
        check(not self.pending and self.ports == (src, dst) and offset <= len(self.expected)
              and payload == struct.pack("!HH", 3, self.block) + self.expected[offset:offset+512],
              "wrong DATA sequence, ports or bytes")
        self.pending = True
        self.deadline = None

    def forward_ack(self, src, dst, payload):
        check(self.pending and self.ports == (dst, src)
              and payload == struct.pack("!HH", 4, self.block), "unexpected ACK")
        self.pending = False
        self.acks.append(self.block)
        if self.drop == self.block:
            self.drop = None
            # rtlpgd retries after one host second. Freeze rtlsim until
            # that DATA arrives so its own timer cannot prompt the retry.
            self.deadline = time.monotonic() + 3
            return False
        self.block += 1
        return True

    def complete(self):
        check(not self.pending and self.drop is None and self.block == len(self.expected)//512 + 2,
              "missing DATA or ACK")


def exercise(sim, tap, d, enter, machine, image):
    # Control mode excludes --nic. Relay one physical port to the TAP and
    # retain only counters. The static registration contains the passkey.
    sim.link(PHY, True)
    sim.nic_capture()
    queries = reads = 0
    transfer = None
    endpoints = socket.inet_aton("192.168.10.247") + socket.inet_aton(SERVER)
    original = None
    disconnected = False

    def pump(ms):
        nonlocal queries, reads
        sim.run(ms)
        if original is not None:
            check(sim.peek("hostname", 24).split(b"\0", 1)[0] == original.encode(),
                  "live hostname changed")
        for _, port, frame in sim.nic_read():
            if port != PHY:
                continue
            src, dst, payload = udp(frame)
            if dst == PORT and payload[6:12] == b"RTLC\x01\x06":
                queries += 1
            if disconnected and dst == PORT:
                continue
            if dst == TFTP and payload == b"\0\1config.bin\0octet\0":
                check(transfer and transfer.client_port is None and src and
                      frame[26:34] == endpoints, "unexpected RRQ or endpoints")
                transfer.client_port = src
                reads += 1
            if transfer and payload.startswith(b"\0\4"):
                check(frame[26:34] == endpoints, "wrong ACK endpoints")
                if not transfer.forward_ack(src, dst, payload):
                    continue
            os.write(tap, frame)
        while True:
            timeout = 0
            if transfer and transfer.deadline is not None:
                timeout = transfer.deadline - time.monotonic()
                check(timeout > 0, "daemon retransmission timeout")
            if not select.select([tap], [], [], timeout)[0]:
                check(not timeout, "no repeated DATA after dropped ACK")
                break
            frame = os.read(tap, 65536)
            src, dst, payload = udp(frame)
            if transfer and payload.startswith(b"\0\3"):
                check(job() == 2, "DATA outside busy state")
                check(frame[26:34] == endpoints[4:] + endpoints[:4], "wrong DATA endpoints")
                transfer.data(src, dst, payload)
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
    expected = fixture(d, mac, machine, image, 52)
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
              "merged bytes", merged, "queries/RRQ", queries, reads,
              "ACK blocks", transfer.acks if transfer else [], flush=True)
        return merged

    def receive(data, heartbeat, drop=None):
        nonlocal transfer
        transfer = Transfer(data, drop)
        before = queries, reads
        merged = request(4)
        check((queries, reads) == (before[0] + 1, before[1] + 1), "expected one query and RRQ")
        transfer.complete()
        # Local static controller record: 4-byte instance, two field
        # headers, IPv4 address and 32-byte passkey. Other fields elide.
        check(merged == len(data) + 44 and merged <= 4096 and
              sim.peek("om_input", len(data)) == data,
              "wrong public bytes or missing local binding")
        unchanged()
        counts = queries, reads
        online(heartbeat)
        check(counts == (queries, reads), "unrequested retry")
        transfer = None

    publish(build, 1)
    with daemon(d, enter, mac=mac, tftp=TFTP):
        cli("set controller.address " + SERVER)
        cli("set controller.passkey " + key)
        cli("apply")
        online(1)
        online(2)
        unchanged()
        check(job() == queries == reads == 0, "unrequested receipt")
        receive(expected, 3)
        counts = queries, reads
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
        for revision, size in ((4, 1038), (5, 1024)):
            data = fixture(d, mac, machine, image, size)
            publish(build, revision)
            receive(data, revision + 2, drop=3 if size == 1024 else None)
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
    simulate(image, machine, args.ovs, exercise)


def simulate(image, machine, ovs, run, *, startup=None):
    os.umask(0o077)
    with network() as enter, tempfile.TemporaryDirectory() as tmp:
        sys.path.insert(0, str(ovs / "tests"))
        from rtlsim_ctl import Sim
        board = ovs / "boards" / (machine.lower() + ".json")
        with open("/dev/net/tun", "r+b", buffering=0) as tap:
            # Linux TUNSETIFF, IFF_TAP | IFF_NO_PI. Closing tap removes it.
            fcntl.ioctl(tap, 0x400454ca, struct.pack("16sH", b"tap0", 0x1002))
            ip("link", "set", "tap0", "address", "02:00:00:00:00:25", "up")
            ip("addr", "add", GW + "/24", "dev", "tap0")
            flash = None
            if startup is not None:
                check(0 < len(startup) <= 4096, "startup sector size")
                flash = str(Path(tmp) / "flash")
                chip = bytearray(image.read_bytes().ljust(2**21 if machine == BOARDS[0] else 2**19, b"\xff"))
                chip[0x7f000:0x80000] = startup.ljust(4096, b"\xff")
                Path(flash).write_bytes(chip)
            with Sim(None if flash else str(image), flash=flash, board=str(board),
                     map=str(image.parent / "rtlplayground.map"),
                     args=("--quiet",), stderr=subprocess.DEVNULL) as sim:
                run(sim, tap.fileno(), Path(tmp), enter, machine, image)
    print("PASS", machine)


if __name__ == "__main__":
    main()
