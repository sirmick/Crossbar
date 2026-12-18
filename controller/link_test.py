"""M4 link acceptance in a fresh network namespace with a synthetic peer."""
import argparse
import hashlib
import os
from pathlib import Path
import secrets
import select
import socket
import struct
import subprocess
from contextlib import ExitStack, contextmanager
from functools import partial

from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.hashes import SHA256
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

from apply_fixture import check_fields
from save_boot_test import FACTORY, SCHEMAS, rc
from l2_rx_test import fixture, TYPE
from routed_rx_test import BOARDS, NAME, PHY, simulate, udp
from routed_test import CLIENT, CTRL_MAC, HERE, PORT, SERVER, SPORT, check


def peer_command(mode):
    if mode == "mips":
        tc, = Path(os.environ["STAGING_DIR"]).glob("toolchain-mips_24kc_*")
        return ["qemu-mips", "-L", tc, HERE / "build/link-peer-mips"]
    return [HERE / "build" / ("link-peer-san" if mode == "sanitize" else "link-peer")]


def endpoint(enter):
    # Create a socket on the far side of the namespace router. Leave only
    # that descriptor there. All TAP operations use the original namespace.
    pid = enter[enter.index("-t") + 1]
    with open("/proc/self/ns/net", "rb") as home, open(f"/proc/{pid}/ns/net", "rb") as peer:
        os.setns(peer.fileno())
        try:
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind((SERVER, PORT))
            sock.setblocking(False)
            return sock
        finally:
            os.setns(home.fileno())


@contextmanager
def controller(command, peer, clock):
    # One process per enrollment session. Synthetic inputs stay off argv.
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
        proc.stdin.write(peer.mac + bytes([peer.path]) + peer.key + peer.target + peer.revision +
                         struct.pack("!H", len(peer.data)) + peer.data)

        def request(packet):
            proc.stdin.write(struct.pack("!QH", clock(), len(packet)) + packet)
            proc.stdin.flush()
            if not packet:
                return
            header = proc.stdout.read(2)
            check(len(header) == 2, "peer exited")
            n, = struct.unpack("!H", header)
            check(n <= 536, "oversized reply")
            data = proc.stdout.read(n)
            check(len(data) == n, "short reply")
            return data

        peer.request = request
        try:
            yield
        finally:
            proc.stdin.close()
            check(proc.wait(timeout=5) == 0, "C peer failed")


class Peer:
    def __init__(self, mac, key, path, machine, build, data, case):
        self.mac, self.key, self.path = mac, key, path
        self.target = struct.pack("!32s32s", machine.encode(), build.encode())
        self.data, self.case = data, case
        self.rx = self.tx = self.blocks = self.queries = self.applied = self.pings = 0
        self.revision = (42).to_bytes(8, "big")
        self.armed = False

    def derive(self, salt, direction):
        info = b"RTLPG-M4-CC" + self.mac + bytes([self.path, direction])
        return ChaCha20Poly1305(HKDF(algorithm=SHA256(), length=32, salt=salt, info=info).derive(self.key))

    def seal(self, data):
        self.tx += 1
        header = b"R\x04" + struct.pack("!HI", len(data), self.tx)
        return header + self.outgoing.encrypt(self.tx.to_bytes(12, "big"), data, header)

    def exchange(self, packet):
        check(self.key not in packet and self.key.hex().encode() not in packet, "key on wire")
        if packet[:4] == b"RTM4":
            check(len(packet) == 46 and packet[5:11] == self.mac, "announcement format")
            if packet[4] == 0:
                check(packet[11:] == bytes(35), "nonpublic discovery")
                return
            check(packet[4] == 1 and packet[27:] == bytes(19) and not self.rx, "unexpected hello")
            check(packet[11:27] != bytes(16), "empty contribution")
            if self.case == "confirm":
                # Ignore one entire hello window. Retries reuse the public
                # contribution, a new session must advance the generator.
                if not hasattr(self, "first_hello"):
                    self.first_hello = packet
                if packet == self.first_hello:
                    return
            reply = self.request(packet)
            server = reply[27:43]
            check(len(server) == 16 and any(server), "missing controller contribution")
            salt = packet[11:27] + server
            self.incoming = self.derive(salt, 0)
            self.outgoing = self.derive(salt, 1)
            check(reply == b"RTM4\x02" + packet[5:27] + server + bytes(3), "hello mismatch")
            check(self.request(packet) == reply, "hello retry changed salt")
            return reply
        check(packet[:2] == b"R\x04" and len(packet) >= 46, "unexpected plaintext")
        length, seq = struct.unpack("!HI", packet[2:8])
        check(seq == self.rx + 1 and length == len(packet)-24, "record ordering")
        body = self.incoming.decrypt(seq.to_bytes(12, "big"), packet[8:], packet[:8])
        self.rx = seq
        kind, index = body[:2]
        check(body[2:6] == bytes(4) and body[14:22] == bytes(8), "request padding")
        answer = bytearray(22)
        answer[0] = kind | 128
        answer[2:6] = packet[4:8]
        if kind == 1:
            check(body == b"\x01"+bytes(21), "invalid ping")
            self.pings += 1
        elif kind == 2:
            check(self.armed and not self.queries and body[22:] == self.target, "unrequested query")
            self.queries += 1
            answer[6:14] = self.revision
            answer[14:16] = len(self.data).to_bytes(2, "big")
            answer.extend(hashlib.sha256(self.data).digest())
        elif kind == 3:
            check(self.queries and index == self.blocks and body[6:14] == self.revision,
                  "unexpected block")
            answer[1] = index
            answer[6:14] = self.revision
            answer.extend(self.data[480*index:480*(index+1)])
            self.blocks += 1
        else:
            check(kind == 4 and not self.applied and self.blocks == (len(self.data)+479)//480 and
                  index == self.blocks and body[6:14] == self.revision, "premature applied")
            self.applied += 1
            answer[1] = index
            answer[6:14] = self.revision
        out = self.request(packet)
        check(out == self.seal(bytes(answer)), "C reply differs from independent reference")
        check(not self.request(packet), "duplicate request acknowledged")
        if kind == 4 and self.case in ("lost", "interrupt"):
            return
        if kind == 1:
            self.pong = out
        if kind == 4 and self.case == "corrupt":
            out = out[:-1] + bytes([out[-1] ^ 1])
        return out


def exercise(sim, tap, d, enter, machine, image, *, path, case, command):
    def job():
        return sim.peek("deploy_job", 1)[0]

    def cli(command=None):
        if command:
            sim.uart_write(command + "\r")
        check(sim.run_until_uart(r"\n\*?> $", max_ms=30000) is not None, "UART timeout")
        sim.run(10)
        out = sim.uart_text()
        check(not command or "\nok\n" in out, "CLI command failed")
        return out

    def field(name):
        line = cli("get " + name)
        for row in line.splitlines():
            if row.startswith(name + " "):
                return row[len(name)+1:]
        raise AssertionError("missing field " + name)

    def power_on():
        sim.link(PHY, True)
        sim.nic_capture()
        cli()

    power_on()
    mac = sim.peek("board_mac", 6)
    build = field("state.sys.version")
    key = secrets.token_bytes(16)
    data = fixture(HERE / "build", d, machine, image, None, dense=True)
    peer = Peer(mac, key, path, machine, build, data, case)
    original = field("sys.hostname")
    if case == "confirm":
        check(field("state.cfg.load.skipped") == "0" and field("controller.passkey") == "*" and
              field("state.controller.status") == "searching", "legacy startup")
        sim.run(5000)
        for _, port, frame in sim.nic_read():
            if port == PHY and frame[12:14] == TYPE:
                check(frame[14:19] == b"RTM4\x00", "legacy protocol active")
        cli("do controller.release")
        cli("apply")
    cli("set controller." + ("address " + SERVER if path == 2 else "peer " + CTRL_MAC.hex(":")))
    cli("set controller.switch_key " + key.hex())
    cli("apply")
    cli("save")
    check("controller." not in cli("get -s") and field("controller.switch_key") == "*", "key export")
    sim.reset()
    power_on()
    check(field("state.cfg.load.skipped") == "0" and field("state.cfg.dirty") == "off", "startup")
    size = sim.sym("cfg_cand")[1] - sim.sym("cfg_run")[1]

    def copies():
        return tuple(sim.peek(name, size) for name in ("cfg_run", "cfg_cand"))

    baseline = copies()
    check(key.hex().encode() in baseline[0] and baseline[0] == baseline[1], "enrollment")
    with endpoint(enter) as sock, ExitStack() as sessions:
        def connect(peer):
            sessions.enter_context(controller(command, peer, lambda: sim.time()[1] // 1000))

        connect(peer)
        def pump(ms=20):
            sim.run(ms)
            for _, port, frame in sim.nic_read():
                if port != PHY:
                    continue
                if frame[12:14] == TYPE:
                    check(path == 1 and frame[:12] == CTRL_MAC + mac, "wrong L2 endpoint")
                    answer = peer.exchange(frame[14:])
                    if answer:
                        check(sim.nic_inject(PHY, mac + CTRL_MAC + TYPE + answer), "L2 delivery")
                elif frame[12:14] in (b"\x08\x00", b"\x08\x06") and path == 2:
                    src, dst, payload = udp(frame)
                    if src:
                        check((src, dst) == (SPORT, PORT), "unexpected UDP flow")
                    os.write(tap, frame)
            while select.select([sock], [], [], 0)[0]:
                msg, source = sock.recvfrom(2048)
                check(path == 2 and source == (CLIENT, SPORT), "wrong IP endpoint")
                answer = peer.exchange(msg)
                if answer:
                    sock.sendto(answer, source)
            while path == 2 and select.select([tap], [], [], 0)[0]:
                frame = os.read(tap, 65536)
                if frame[12:14] in (b"\x08\x00", b"\x08\x06"):
                    check(sim.nic_inject(PHY, frame), "TAP delivery")

        for _ in range(300):
            pump(50)
            if peer.pings:
                break
        for _ in range(20):
            pump()
        check(peer.pings == 1 and field("state.controller.status") == "online",
              f"encrypted liveness hello={hasattr(peer, 'incoming')} pings={peer.pings} rx={peer.rx}")
        check(not peer.queries and job() == 0, "automatic dispatch")
        peer.request(b"")  # local operator approval on the private pipe
        peer.armed = True
        sim.uart_write("deploy\r")
        check(sim.run_until_uart(r"\n\[applying\] > $", max_ms=1000) is not None, "dispatch")
        sim.uart_read()
        start = sim.time()[1]
        while sim.time()[1] - start < 15_100_000 and job() != 7:
            pump()
            check(job() in (6, 2, 7), f"deployment refused {job()} after {sim.time()[1]-start} us, queries={peer.queries} blocks={peer.blocks} rx={peer.rx}")
        check(job() == 7 and copies() == (sim.peek("om_stage", size),)*2, "no trial")
        trial = sim.time()[1]
        expected = copies()
        while sim.time()[1] - trial < 63_000_000 and job() == 7:
            pump(100 if peer.applied else 20)
            if case == "interrupt" and peer.applied:
                check(job() == 7 and copies() == expected, "trial ended before interruption")
                sim.reset()
                power_on()
                check(copies() == baseline and job() == 0 and
                      field("state.cfg.load.skipped") == "0" and field("sys.hostname") == original,
                      "startup after interrupted trial")
                print(machine, path, case, "offline startup restored")
                return
        ok = case == "confirm"
        check(peer.applied == 1 and job() == (12 if ok else 10), f"wrong result {job()}")
        check(copies() == (expected if ok else baseline), "settled copies")
        check(field("state.cfg.save") == ("done" if ok else "idle"), "unexpected write")
        check(field("sys.hostname") == (NAME if ok else original), "settled hostname")
        if ok:
            check_fields(field, True)
        print(machine, path, case, "trial us", trial-start, "job", job(),
              "peak us", field("state.sched.pass_max_us"), "stack", field("state.health.stack_headroom"))
        check(field("state.sched.overruns") == "0" and field("state.health.hw_timeouts") == "0",
              "scheduler or hardware failure")
        sim.reset()
        power_on()
        check(copies() == (expected if ok else baseline) and job() == 0, "offline boot")
        if ok:
            # The request counter starts at one again. A previous session's
            # valid first response must still fail after the restart.
            stale = peer.pong
            peer = Peer(mac, key, path, machine, build, data, "replay")
            connect(peer)
            exchange = peer.exchange

            def replay(packet):
                answer = exchange(packet)
                return stale if peer.pings else answer

            peer.exchange = replay
            for _ in range(90):
                pump(100)
            check(peer.pings == 1 and field("state.controller.acks") == "0" and
                  field("state.controller.status") != "online", "stale session accepted")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("transport", choices=("l2", "udp"))
    parser.add_argument("case", choices=("confirm", "lost", "corrupt", "interrupt"))
    parser.add_argument("--ovs", type=Path, default=Path("../ovs-rtlpg").resolve())
    parser.add_argument("--peer", choices=("native", "sanitize", "mips"), default="native")
    args = parser.parse_args()
    command = peer_command(args.peer)
    machine, = [m for m in BOARDS if m in args.image.name]
    check(args.image.name.startswith("sim-only-") and args.image.name.endswith("-probe-link.bin"),
          "expected link probe image")
    path = 1 if args.transport == "l2" else 2
    startup = None
    if args.case == "confirm":
        endpoint_line = "address " + SERVER if path == 2 else "peer " + CTRL_MAC.hex(":")
        startup = rc.txt2bin(SCHEMAS[machine], FACTORY + [
            "set controller." + endpoint_line, "set controller.passkey " + secrets.token_hex(16)])
    simulate(args.image, machine, args.ovs, partial(exercise, path=path, case=args.case, command=command), startup=startup)
