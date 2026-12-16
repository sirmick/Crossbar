"""Isolated controller protocol tests. See routed-tests.md for invocation."""
import argparse
from contextlib import contextmanager, nullcontext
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

HERE = Path(__file__).resolve().parent
MAC = bytes.fromhex("00e04c900912")
CTRL_MAC = bytes.fromhex("020000000025")
GW, CLIENT = "192.168.10.1", "192.168.10.247"
SERVER, OTHER = "192.0.2.2", "192.0.2.3"
PORT, SPORT = 49268, 49269
WIRE = struct.Struct("!6s4sBBH32s6s")
ZERO = bytes(6)
DISCOVER, OFFER, REGISTER, HEARTBEAT, ACK = range(1, 6)


def check(condition, why):
    if not condition:
        raise AssertionError(why)


def packet(kind, seq, key=bytes(32), peer=ZERO):
    return WIRE.pack(MAC, b"RTLC", 1, kind, seq, key, peer)


def ip(*args):
    subprocess.run(["ip", *args], check=True)


@contextmanager
def process(args, **kwargs):
    p = subprocess.Popen(args, **kwargs)
    try:
        yield p
    finally:
        p.terminate()
        try:
            p.wait(3)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()


@contextmanager
def network():
    check([n for _, n in socket.if_nameindex()] == ["lo"] and
          not os.path.samefile("/proc/self/ns/net", "/proc/1/ns/net"),
          "run inside a fresh unshare --net namespace")
    ip("link", "set", "lo", "up")
    # Keep an unnamed namespace alive without mounting anything under /run/netns.
    with process(["unshare", "-n", "sh", "-c", "echo ready; exec sleep infinity"],
                 stdout=subprocess.PIPE) as child:
        check(child.stdout.readline() == b"ready\n", "namespace setup")
        pid = str(child.pid)
        enter = ["nsenter", "-n", "-t", pid, "-F"]
        ip("link", "add", "uplink", "type", "veth", "peer", "name", "ctrl0", "netns", pid)
        ip("addr", "add", "192.0.2.1/24", "dev", "uplink")
        ip("link", "set", "uplink", "address", MAC.hex(":"), "up")
        for command in (f"link set ctrl0 address {CTRL_MAC.hex(':')} up",
                        f"addr add {SERVER}/24 dev ctrl0",
                        f"addr add {OTHER}/24 dev ctrl0", "route add default via 192.0.2.1"):
            subprocess.run([*enter, "ip", *command.split()], check=True)
        Path("/proc/sys/net/ipv4/ip_forward").write_text("1\n")
        yield enter


@contextmanager
def daemon(d, enter, ethernet=False, *, mac=MAC, tftp=None):
    args = [HERE / "build/rtlpgd", "tap0" if ethernet else "ctrl0",
            mac.hex(":"), d / "registry", d / "run"]
    if not ethernet:
        args.append(SERVER)
        if tftp is not None:
            args.append(str(tftp))
    with process([*enter, *args], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL) as p:
        check(select.select([p.stdout], [], [], 5)[0] and
              p.stdout.readline().startswith(b"listening"), "daemon startup")
        yield
        check(p.poll() is None, "daemon exited")


def udp(address, port):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind((address, port))
    return s


def provision(d, key, mac=MAC):
    path = d / "registry" / mac.hex() / "passkey"
    path.parent.mkdir(parents=True)
    path.write_bytes(key)
    path.with_name("mode").write_bytes(b"static")


def test_daemon(d, enter):
    with udp("192.0.2.1", SPORT) as client, udp("192.0.2.1", 0) as wrong:
        client.settimeout(2)

        # rtlpgd limits successful replies per transport per monotonic second.
        # Wait before negative probes too, or a valid reply could be suppressed.
        next_probe = 0.0

        def pace():
            time.sleep(max(0, next_probe - time.monotonic()))

        def ignore(label, data, source=client, dest=SERVER):
            pace()
            source.sendto(data, (dest, PORT))
            check(not select.select([client, wrong], [], [], .25)[0], f"{label}: unexpected UDP reply")

        def exchange(data):
            nonlocal next_probe
            pace()
            client.sendto(data, (SERVER, PORT))
            reply, addr = client.recvfrom(65535)
            next_probe = time.monotonic() + 1.05
            check(addr == (SERVER, PORT), "reply endpoint")
            return reply

        req = packet(DISCOVER, 0x1234)
        with daemon(d, enter):
            ignore("wrong client port", req, wrong)
            ignore("wrong listener address", req, dest=OTHER)
            for label, bad in (
                ("truncated", req[:-1]), ("oversized", req+b"x"),
                ("wrong MAC", b"X"+req[1:]), ("bad magic", req[:6]+b"X"+req[7:]),
                ("wrong version", req[:10]+b"\x02"+req[11:]),
                ("client OFFER", packet(OFFER, 1)), ("client ACK", packet(ACK, 1)),
                ("DISCOVER with key", packet(DISCOVER, 1, b"a"*32)),
                ("DISCOVER with ID", packet(DISCOVER, 1, peer=MAC)),
                ("unprovisioned REGISTER", packet(REGISTER, 1)),
            ):
                ignore(label, bad)
            offer = exchange(req)
            *_, key, peer = WIRE.unpack(offer)
            check(re.fullmatch(b"[0-9a-f]{32}", key) and peer[0] & 3 == 2 and
                  offer == packet(OFFER, 0x1234, key, peer), "invalid offer")
            check(exchange(req) == offer, "duplicate discovery rotated offer")
        with daemon(d, enter):
            check(exchange(req) == offer, "pending offer changed across restart")
            ignore("pending zero ID", packet(REGISTER, 2, key))
            ignore("pending HEARTBEAT", packet(HEARTBEAT, 2, key, peer))
            ignore("pending wrong ID", packet(REGISTER, 2, key, MAC))
            ignore("pending missing key", packet(REGISTER, 2, bytes(32), peer))
            for kind in (REGISTER, REGISTER, HEARTBEAT):
                check(exchange(packet(kind, 0x4321, key, peer)) ==
                      packet(ACK, 0x4321, peer=peer), "invalid ACK")
            ignore("owned DISCOVER", req)
        path = d / "registry" / MAC.hex() / "passkey"
        check(path.read_bytes() == key and not path.stat().st_mode & 0o077, "stored key")
        with daemon(d, enter):
            for kind in (REGISTER, HEARTBEAT):
                ignore(f"discovered zero ID kind {kind}", packet(kind, 10, key))
                ignore(f"discovered wrong ID kind {kind}", packet(kind, 10, key, MAC))
                check(exchange(packet(kind, 11, key, peer)) == packet(ACK, 11, peer=peer),
                      "lost discovered ID after restart")

        static = d / "static"
        provision(static, key)
        for base in (20, 30):
            with daemon(static, enter):
                for seq, kind in enumerate((REGISTER, HEARTBEAT), base):
                    ignore(f"static nonzero ID kind {kind}", packet(kind, seq, key, MAC))
                    check(exchange(packet(kind, seq, key)) == packet(ACK, seq), "static ACK")

        # Even the correct credential cannot move a UDP enrollment to Ethernet.
        with daemon(d, enter), socket.socket(socket.AF_PACKET, socket.SOCK_RAW,
                                            socket.htons(0x88b5)) as link:
            link.bind(("uplink", 0))
            for kind in (REGISTER, HEARTBEAT):
                pace()
                link.send(CTRL_MAC + MAC + b"\x88\xb5" + packet(kind, 40, key)[6:])
                check(not select.select([link], [], [], .25)[0], "UDP enrollment accepted on L2")
            check(exchange(packet(REGISTER, 41, key, peer)) == packet(ACK, 41, peer=peer),
                  "UDP pin lost after L2 probe")

        with daemon(static, enter):
            controller = (static / "registry" / "controller-id").read_bytes()
            for kind in (REGISTER, HEARTBEAT):
                ignore(f"static learned ID kind {kind}", packet(kind, 50, key, controller))
            check(exchange(packet(REGISTER, 51, key)) == packet(ACK, 51), "static ID changed")


@contextmanager
def boot(d, args, index):
    os.environ["RTLSIM_OVS"] = str(args.ovs)
    sys.path.insert(0, str(args.tests / "lib"))
    from console import Console, PROMPT

    flash = d / "flash"
    if not index:
        data = bytearray(args.image.read_bytes().ljust(0x200000, b"\xff"))
        data[0x1fc000:0x1fc006] = MAC
        flash.write_bytes(data)
    sock = d / f"nic{index}"
    c = Console(args.ovs / "build/rtlsim", args.image,
                ["--flash", flash, "--board", args.ovs / "boards/keeplink_kp_9000_9xhpml_v1_2.json",
                 "--nic", sock, "--nic-port", "1"])

    def cmd(line):
        # Never include console bytes or command arguments in diagnostics.
        for b in (line + "\r").encode():
            c.p.stdin.write(bytes([b]))
            c.p.stdin.flush()
            time.sleep(.006)
        check(c.expect(PROMPT, 10), "CLI timeout")
        reply, c.log = c.log, b""
        if not line.startswith("get "):
            check(b"ok\n" in reply, "CLI failed " + " ".join(line.split()[:2]))
        return reply

    try:
        with process([sys.executable, "-B", args.tests / "net/tapbridge.py", sock, "tap0"]):
            check(c.expect(PROMPT, 45), "boot timeout")
            c.log = b""
            yield cmd
    finally:
        c.close()


def state(cmd, expected):
    for _ in range(20):
        if b"status " + expected.encode() + b"\n" in cmd("get state.controller"):
            return
        time.sleep(.5)
    raise AssertionError("expected " + expected)


def integrated(d, enter, args):
    ethernet = args.case == "m1"
    key = secrets.token_hex(16).encode()
    if not ethernet:
        provision(d, key)
    for index in range(2):
        with daemon(d, [] if ethernet else enter, ethernet), boot(d, args, index) as cmd:
            if not index:
                if ethernet:
                    state(cmd, "pending")
                    cmd("do controller.accept")
                else:
                    cmd("set controller.address " + SERVER)
                    cmd("set controller.passkey " + key.decode())
                cmd("apply")
                cmd("save")
            state(cmd, "online")
            cfg = cmd("get controller")
            key = (d / "registry" / MAC.hex() / "passkey").read_bytes()
            check(b"passkey *" in cfg and key not in cfg, "passkey masking")
            check("state=online" in (d / "run" / MAC.hex()).read_text(), "daemon offline")


@contextmanager
def acquisition_monitor():
    # Observe ingress before Linux can drop packets from an unroutable source.
    # Start before boot so the first DISCOVER cannot race the console prompt.
    with socket.socket(socket.AF_PACKET, socket.SOCK_DGRAM, socket.htons(0x0800)) as tap:
        tap.bind(("tap0", 0))
        yield tap


def acquisition_packet(tap, phase, timeout, *, quiet=False):
    deadline = time.monotonic() + timeout
    while select.select([tap], [], [], max(0, deadline - time.monotonic()))[0]:
        ip_data, link = tap.recvfrom(65535)
        if link[4] != MAC or len(ip_data) < 28 or ip_data[9] != socket.IPPROTO_UDP:
            continue
        offset = (ip_data[0] & 15) * 4
        check(20 <= offset <= len(ip_data) - 8, f"{phase}: invalid IPv4 header")
        src, dst, size = struct.unpack_from("!HHH", ip_data, offset)
        address = socket.inet_ntoa(ip_data[12:16])
        check(src != SPORT, f"{phase}: controller traffic before lease from {address}")
        if dst != 67:
            continue
        check((address, src) == ("0.0.0.0", 68),
              f"{phase}: expected 0.0.0.0:68, got {address}:{src}")
        check(not quiet, f"{phase}: unexpected DHCP retransmission")
        check(248 <= size <= len(ip_data) - offset, f"{phase}: invalid UDP length")
        return ip_data[offset+8:offset+size]
    check(quiet, f"{phase}: no DHCP packet within {timeout}s")


def lease(sock, tap, address, port, index):
    hint = (b"\x00\x09\x01x\x01\x04" + socket.inet_aton(address) +
            b"\x02\x02" + struct.pack("!H", port) + b"\x03\x01\x01\xff")
    gw = socket.inet_aton(GW)
    for kind, name in ((1, "DISCOVER"), (3, "REQUEST")):
        phase = f"boot {index+1} DHCP {name}"
        observed = acquisition_packet(tap, phase, 90)
        sock.settimeout(3)
        try:
            data, source = sock.recvfrom(65535)
        except TimeoutError:
            raise AssertionError(f"{phase}: TAP saw packet but no UDP delivery within 3s") from None
        check(source == ("0.0.0.0", 68), f"{phase}: UDP source {source[0]}:{source[1]}")
        check(data == observed, f"{phase}: TAP and UDP payloads differ")
        print(f"{phase} delivered", flush=True)
        check(data[28:34] == MAC and data[236:240] == b"\x63\x82\x53\x63",
              f"{phase}: bad client header")
        options = {}
        i = 240
        while i < len(data) and data[i] != 255:
            tag = data[i]
            i += 1
            if tag:
                check(i < len(data), f"{phase}: missing option length")
                size = data[i]
                check(i + 1 + size <= len(data), f"{phase}: truncated option")
                options[tag] = data[i+1:i+1+size]
                i += size + 1
        check(options.get(53) == bytes([kind]), f"{phase}: wrong DHCP message type")
        check(options.get(60) == b"RTLPlayground" and 43 in options.get(55, b""),
              f"{phase}: missing vendor class or option 43 request")
        if index and kind == 1:
            # Span the initial registration timer, below DHCP's 30s retry.
            acquisition_packet(tap, "boot 2 delayed OFFER", 6, quiet=True)
        reply = bytearray(data[:240])
        reply[0] = 2
        reply[16:20] = socket.inet_aton(CLIENT)
        reply += (bytes([53, 1, 2 if kind == 1 else 5, 54, 4]) + gw +
                  b"\x01\x04\xff\xff\xff\x00\x03\x04" + gw +
                  b"\x33\x04\x00\x00\x0e\x10" + bytes([43, len(hint)]) + hint + b"\xff")
        sock.sendto(reply.ljust(300, b"\0"), ("255.255.255.255", 68))


def test_peer(d, args):
    static = args.case == "static-peer"
    # The independent peer lives off the switch subnet, on the gateway's loopback.
    host, alt, port = "198.51.100.2", "198.51.100.3", 49321
    for addr in (host, alt):
        ip("addr", "add", addr + "/32", "dev", "lo")
    key = secrets.token_hex(16).encode()
    peer = ZERO if static else bytes.fromhex("02aabbccddee")
    target = (CLIENT, SPORT)
    with udp("", 67) as dhcp, udp(host, port) as server, udp(alt, port) as redirect, \
            udp(host, PORT) as wrong_port:
        dhcp.setsockopt(socket.SOL_SOCKET, socket.SO_BINDTODEVICE, b"tap0\0")
        dhcp.setsockopt(socket.SOL_SOCKET, socket.SO_BROADCAST, 1)

        def receive(kind, *, allow_offline=False, probe=None):
            name = {DISCOVER: "DISCOVER", REGISTER: "REGISTER", HEARTBEAT: "HEARTBEAT"}[kind]
            phase = f"boot {index+1} controller {name}"
            if probe:
                phase += f" after ACK with {probe}"
            ready = select.select([server, redirect, wrong_port], [], [], 90)[0]
            check(ready, f"{phase}: no packet within 90s including ARP resolution")
            check(redirect not in ready, f"{phase}: sent to alternate address")
            check(wrong_port not in ready, f"{phase}: sent to default port")
            raw, source = server.recvfrom(65535)
            check(len(raw) == WIRE.size, f"{phase}: invalid length {len(raw)}")
            kind_seen, seq = WIRE.unpack(raw)[3:5]
            if allow_offline and kind_seen == REGISTER:
                kind = REGISTER
            expected = packet(kind, seq) if kind == DISCOVER else packet(kind, seq, key, peer)
            check(source == target, f"{phase}: unexpected source {source[0]}:{source[1]}")
            check(raw == expected, f"{phase}: invalid payload or unexpected kind {kind_seen}")
            return (kind, seq) if allow_offline else seq

        for index in range(2):
            monitor = nullcontext() if static else acquisition_monitor()
            with monitor as tap, boot(d, args, index) as cmd:
                if static:
                    if not index:
                        cmd("set controller.address " + host)
                        cmd("set controller.port " + str(port))
                        cmd("set controller.passkey " + key.decode())
                        cmd("apply")
                        cmd("save")
                else:
                    if not index:
                        cmd("set mgmt.mode dhcp")
                        cmd("apply")
                    lease(dhcp, tap, alt if index else host, port, index)
                    tap.close()
                    deadline = time.monotonic() + 30
                    while b"leasing" not in cmd("get state.mgmt.dhcp.state"):
                        check(time.monotonic() < deadline, f"boot {index+1}: DHCP ACK not applied")
                        time.sleep(.5)
                    if not index:
                        seq = receive(DISCOVER)
                        offer = packet(OFFER, seq, key, peer)
                        wrong_port.sendto(offer, target)
                        redirect.sendto(offer, target)
                        for bad in (offer[:-1], offer+b"x", packet(OFFER, seq ^ 1, key, peer),
                                    packet(OFFER, seq, b"G"*32, peer), packet(OFFER, seq, key)):
                            server.sendto(bad, target)
                        state(cmd, "searching")
                        server.sendto(offer, target)
                        state(cmd, "pending")
                        server.sendto(packet(OFFER, seq, b"f"*32, MAC), target)
                        cmd("do controller.accept")
                        cmd("apply")
                        cmd("save")
                seq = receive(REGISTER)
                if not index:
                    # Give each forged reply a fresh outstanding registration.
                    # A retry to the original endpoint proves the ACK was ignored.
                    bad_replies = (
                        ("wrong IP", redirect, lambda n: packet(ACK, n, peer=peer)),
                        ("wrong port", wrong_port, lambda n: packet(ACK, n, peer=peer)),
                        ("nonzero ID" if static else "zero ID", server,
                         lambda n: packet(ACK, n, peer=MAC if static else ZERO)),
                        ("wrong sequence", server, lambda n: packet(ACK, n ^ 1, peer=peer)),
                        ("nonzero key", server, lambda n: packet(ACK, n, key, peer)),
                        ("wrong MAC", server, lambda n: b"X" + packet(ACK, n, peer=peer)[1:]),
                    )
                    if not static:
                        bad_replies += (("wrong ID", server, lambda n: packet(ACK, n, peer=MAC)),)
                    for probe, source, make_reply in bad_replies:
                        source.sendto(make_reply(seq), target)
                        retry = receive(REGISTER, probe=probe)
                        check(retry != seq, f"retry reused sequence after ACK with {probe}")
                        seq = retry
                    state(cmd, "connecting")
                server.sendto(packet(ACK, seq, peer=peer), target)
                state(cmd, "online")
                if index:
                    heartbeat = receive(HEARTBEAT)
                    if static:
                        server.sendto(packet(ACK, heartbeat), target)
                        continue
                    # Withhold all replies through the liveness timeout.
                    for _ in range(20):
                        kind, seq = receive(HEARTBEAT, allow_offline=True)
                        if kind == REGISTER:
                            break
                    check(kind == REGISTER, "no re-registration after heartbeat loss")
                    state(cmd, "offline")
                    server.sendto(packet(ACK, seq, peer=peer), target)
                    state(cmd, "online")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("case", choices=["daemon", "m1", "static", "static-peer", "dhcp"])
    parser.add_argument("image", nargs="?", type=Path)
    parser.add_argument("--ovs", type=Path, default=Path("/home/mick/src/ovs-rtlpg"))
    parser.add_argument("--tests", type=Path, default=Path("/home/mick/src/rtlpg-tests"))
    args = parser.parse_args()
    if args.case != "daemon" and not args.image:
        parser.error("compact boot image required")
    os.umask(0o077)
    with network() as enter, tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        if args.case == "daemon":
            test_daemon(d, enter)
        else:
            ip("tuntap", "add", "dev", "tap0", "mode", "tap")
            ip("link", "set", "tap0", "address", "02:00:00:00:00:25", "up")
            ip("addr", "add", GW + "/24", "dev", "tap0")
            if args.case in ("dhcp", "static-peer"):
                test_peer(d, args)
            else:
                integrated(d, enter, args)
    print("PASS", args.case)


if __name__ == "__main__":
    main()
