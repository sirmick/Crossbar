"""M3EL/M3EX/M3EUL. Run one compact Ethernet simulation under sudo -n unshare --net."""
import argparse
from contextlib import ExitStack
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import select
import socket
import struct
import subprocess
import sys
import tempfile
import time

from apply_fixture import DECLARATIONS, DENSE, check_fields, factory_offset
from routed_test import ACK, CTRL_MAC, HEARTBEAT, HERE, REGISTER, WIRE, check, ip, process
from routed_rx_test import BOARDS, NAME, PHY

TYPE = b"\x88\xb5"
QUERY, REVISION, GET, DATA = range(6, 10)
FORWARD = Path("/proc/sys/net/ipv4/ip_forward")
IPV6 = Path("/proc/sys/net/ipv6/conf")


def isolated():
    links = json.loads(subprocess.check_output(["ip", "-j", "addr"]))
    check({link["ifname"] for link in links} == {"lo", "tap0", "br0", "uplink", "ctrl0"}
          and not any(link["addr_info"] for link in links), "unexpected interface or IP")
    check(FORWARD.read_text().strip() == "0" and
          (not IPV6.exists() or (IPV6 / "all/forwarding").read_text().strip() == "0"),
          "forwarding enabled")


def bridge(tap):
    FORWARD.write_text("0\n")
    if IPV6.exists():
        (IPV6 / "all/forwarding").write_text("0\n")
        (IPV6 / "default/disable_ipv6").write_text("1\n")
    fcntl.ioctl(tap, 0x400454ca, struct.pack("16sH", b"tap0", 0x1002))
    ip("link", "add", "br0", "type", "bridge")
    ip("link", "add", "uplink", "type", "veth", "peer", "name", "ctrl0")
    for name in ("tap0", "uplink"):
        ip("link", "set", name, "master", "br0", "up")
    ip("link", "set", "br0", "up")
    ip("link", "set", "ctrl0", "address", CTRL_MAC.hex(":"), "up")
    isolated()


def fixture(bins, device, machine, image, size, *, dense=False):
    source = device / "config.om"
    lines = ["set mgmt.ip 192.168.10.247", "set mgmt.gateway 192.168.10.1",
             "set mgmt.netmask 255.255.255.0"]

    def compile_config():
        source.write_text("\n".join(lines) + "\n")
        ref = device / "reference"
        subprocess.run([bins / "rtlpg-compile", machine, source, ref], check=True, timeout=5)
        return ref.read_bytes()

    base = compile_config()
    check(image.read_bytes().startswith(base, factory_offset(image)), "unexpected factory RC1")
    lines.append("set sys.hostname " + NAME)
    if size is None:
        lines.extend(DECLARATIONS)
        if dense:
            lines.extend(f"set {path} {value}" for path, value in DENSE.items())
        size = 2048 if dense else 99
    elif size > 512:
        for vlan in range(2, 36):
            name = "x" if vlan == 35 and size == 1024 else "x" * 15
            lines.extend(f"set vlan.{vlan}.{value}"
                         for value in ("members all", "tagged all", "name " + name))
    data = compile_config()
    check(len(data) == size, "unexpected fixture length")
    return data


class Transfer:
    """Check both directions against the publication, including every reserved byte."""

    def __init__(self, device, mac, machine, build, revision, data, case):
        self.key = (device / "passkey").read_bytes()
        self.mac = mac
        self.target = struct.pack("!32s32s", machine.encode(), build.encode())
        self.query = 12 if build.endswith("-managed") else QUERY
        self.revision = revision
        self.data = data
        self.case = case
        self.seq = None
        self.offered = False
        self.pending = False
        self.block = 0
        self.gets = []

    def relay(self, frame, outbound):
        dst, src = (CTRL_MAC, self.mac) if outbound else (self.mac, CTRL_MAC)
        check(frame[:12] == dst + src and len(frame) >= 66, "bad Ethernet endpoints or size")
        payload = frame[14:]
        _, _, _, kind, seq, _, _ = WIRE.unpack_from(payload)
        if self.seq is None:
            check(kind == self.query, "expected initial query")
            self.seq = seq
        key = self.key if kind == self.query else bytes(32)
        header = WIRE.pack(self.mac, b"RTLC", 1, kind, self.seq, key, bytes(6))
        check(payload.startswith(header) and outbound == (kind in (self.query, GET)),
              "bad control header or direction")
        tail = payload[WIRE.size:]
        if kind == self.query:
            check(not self.pending and tail == self.target + bytes(8), "unexpected query")
            self.pending = True
        elif kind == REVISION:
            check(self.case != "wrong-build" and self.pending and not self.offered and
                  tail == self.target + struct.pack("!QHH", self.revision, len(self.data), 0)
                  + hashlib.sha256(self.data).digest(), "unexpected revision")
            self.offered = True
            self.pending = False
        else:
            offset = 512 * self.block
            block = struct.pack("!QB", self.revision, self.block)
            check(self.offered and offset < len(self.data), "extra or premature block")
            if kind == GET:
                check(not self.pending and tail == block, "unexpected GET")
                self.gets.append(self.block)
                self.pending = True
            else:
                chunk = self.data[offset:offset + 512]
                check(kind == DATA and self.pending and
                      tail == block + struct.pack("!H", len(chunk)) + chunk, "unexpected DATA")
                self.pending = False
                if self.case == "drop" and len(self.gets) == 1:
                    return None
                if self.case == "wrong-peer":
                    return frame[:6] + bytes.fromhex("020000000099") + frame[12:]
                self.block += 1
        return frame


class Trial(Transfer):
    """One M3EX attempt. Only the return CONFIRM may be lost or altered."""

    def __init__(self, device, mac, machine, build, data, case):
        super().__init__(device, mac, machine, build, 42 if build.endswith("-managed") else 1, data, case)
        self.applied = False
        self.confirm = False
        self.held = None
        self.dropped = 0

    def response(self, frame, outbound):
        blocks = (len(self.data) + 511) // 512
        check(self.seq and self.gets == list(range(blocks)) and self.block == blocks,
              "missing complete transfer")
        check(outbound != self.applied and not self.confirm, "unexpected trial response")
        endpoints = CTRL_MAC + self.mac if outbound else self.mac + CTRL_MAC

        def message(seq):
            kind = 10 if outbound else 11
            header = WIRE.pack(self.mac, b"RTLC", 1, kind, seq, bytes(32), bytes(6))
            return endpoints + TYPE + header + struct.pack("!QB", self.revision, 0)

        check(frame == message(self.seq), "bad APPLIED or CONFIRM")
        if outbound:
            self.applied = True
        else:
            self.confirm = True
            if self.case == "reconnect":
                self.held = frame
                return None
            if self.case == "lost":
                return None
            if self.case == "wrong-seq":
                return message(self.seq + 1)
        return frame


RESTART_CASES = ("restart-before", "restart-after", "restart-lost")


def start_daemon(children, args, *, interactive=True, previous=None):
    if previous is not None:
        previous.kill()
        previous.wait(timeout=5)
    child = children.enter_context(process(args, stdin=subprocess.PIPE if interactive else None,
                                           bufsize=0, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL))
    check(select.select([child.stdout], [], [], 5)[0] and
          child.stdout.readline().startswith(b"listening"), "daemon startup")
    return child


def operator(daemon, command, expected):
    daemon.stdin.write(command + b"\n")
    end = time.monotonic() + 5
    while select.select([daemon.stdout], [], [], max(0, end - time.monotonic()))[0]:
        line = daemon.stdout.readline()
        if line.startswith((b"armed ", b"refused")):
            check(line == expected + b"\n", "unexpected operator response")
            return
        if not line or time.monotonic() >= end:
            break
    raise RuntimeError("missing daemon operator response")


def arm(daemon, revision=1):
    if revision != 1:
        for command in (b"apply 1", b"apply 0", b"apply 042", b"apply 42 extra",
                        b"apply 18446744073709551616", b"apply " + b"9" * 64):
            operator(daemon, command, b"refused")
    operator(daemon, f"apply {revision}".encode(), f"armed {revision}".encode())
    if revision != 1:
        operator(daemon, f"apply {revision}".encode(), b"refused")


def refused(sim):
    sim.uart_write("deploy\r")
    check(sim.run_until_uart(r"\n\*?> $", max_ms=1000) is not None and
          "\nerr deploy:" in sim.uart_text(), "deployment should be refused")


def save_and_reset(sim, cli, field):
    """Use only normal serial commands to persist enrollment before the trial."""
    refused(sim)  # Applied but not yet saved.
    cli("save")
    check(field("state.cfg.save") == "done" and field("state.cfg.dirty") == "off",
          "local enrollment save failed")
    cli("set sys.hostname pending")
    refused(sim)
    check("sys.hostname pending" in cli("get -c sys.hostname"), "pending edit lost")
    cli("discard")
    check("deploy idle" in cli("deploy status"), "refusal started a trial")
    sim.reset()
    sim.link(PHY, True)
    sim.nic_capture()
    cli()
    check(field("state.cfg.format") == "ok" and field("state.cfg.load.skipped") == "0"
          and field("state.cfg.dirty") == "off", "saved enrollment not restored")


def dispatch(sim, managed):
    if not managed:
        sim.poke("sim_job", b"\x06")
        return
    sim.uart_write("deploy\r")
    check(sim.run_until_uart(r"\n\[applying\] > $", max_ms=1000) is not None and
          "\nok\n" in sim.uart_text(), "serial deployment refused")


def exercise(sim, tap, d, bins, machine, image, ram_case, save=False, dense=False):
    managed = image.name.endswith("-rx-managed.bin")
    job_symbol = "deploy_job" if managed else "sim_job"
    sim.link(PHY, True)
    sim.nic_capture()
    transfer = None
    original = None
    checkin = None
    acknowledged = None
    last_ack = None

    def job():
        return sim.peek(job_symbol, 1)[0]

    def live_name():
        return sim.peek("hostname", 24).split(b"\0", 1)[0]

    restarted = False

    def relay(frame, outbound):
        nonlocal checkin, acknowledged, last_ack, restarted, daemon
        if frame[12:14] != TYPE:
            # Linux may emit IGMP when bringing up the bridge. Relay only RC_TYPE.
            check(not outbound or frame[12:14] != b"\x08\x00", "unexpected switch IPv4")
            return None
        if len(frame) != 60:
            if ram_case and transfer and job() == 7:
                check(live_name() == NAME.encode(), "response before hostname apply")
                if save and not outbound:
                    no_flash()
                packet = transfer.response(frame, outbound)
                # Freeze the virtual switch at the wire boundary. Before CONFIRM,
                # the replacement sees APPLIED without a pending operator action.
                # After CONFIRM, delivery or loss must both be possible.
                if ram_case in RESTART_CASES and outbound == (ram_case == "restart-before"):
                    check(not restarted, "duplicate restart")
                    daemon = start_daemon(children, args, previous=daemon)
                    restarted = True
                    if ram_case == "restart-lost":
                        return None
                return packet
            check(transfer and job() == 2, "configuration outside requested job")
            return transfer.relay(frame, outbound)
        # Keep only the M1 kind and sequence. Never retain the credential.
        magic, version, kind, seq = struct.unpack_from("!4sBBH", frame, 14)
        check(magic == b"RTLC" and version == 1, "bad M1 header")
        if outbound and kind in (REGISTER, HEARTBEAT):
            if ram_case == "reconnect" and transfer and kind == REGISTER:
                time.sleep(1.05)  # Clear the daemon ACK throttle without advancing rtlsim.
            checkin = kind, seq
        elif not outbound and kind == ACK:
            check(checkin and checkin[1] == seq, "unmatched M1 ACK")
            request, checkin = checkin[0], None
            if ram_case == "reconnect" and transfer and request == HEARTBEAT:
                transfer.dropped += 1
                return None
            acknowledged = request
            last_ack = sim.time()[1]
        return frame

    def inject(packet):
        try:
            taken = sim.nic_inject(PHY, packet)
        except Exception:
            raise RuntimeError("simulator injection failed") from None
        check(taken, "TAP frame dropped")

    def pump(ms):
        sim.run(ms)
        if original is not None and not (ram_case and transfer):
            check(live_name() == original, "live hostname changed")
        for _, port, frame in sim.nic_read():
            if port == PHY:
                packet = relay(frame, True)
                if packet:
                    os.write(tap, packet)
        while select.select([tap], [], [], 0)[0]:
            packet = relay(os.read(tap, 65536), False)
            if packet:
                inject(packet)

    def cli(line=""):
        if line:
            sim.uart_write(line + "\r")
        check(sim.run_until_uart(r"\n\*?> $", max_ms=30000) is not None, "CLI timeout")
        pump(10)
        reply = sim.uart_text()
        check(not line or "\nok\n" in reply, "CLI command failed")
        return reply

    def field(key):
        match = re.search(r"^" + re.escape(key) + r" (\S+)", cli("get " + key), re.M)
        check(match, "missing " + key)
        return match[1]

    cli()
    mac = sim.peek("board_mac", 6)
    original = field("sys.hostname").encode()
    build = field("state.sys.version")
    suffix = "-l2save" if save else "-l2ram" if ram_case else "-l2"
    if managed:
        suffix = "-managed"
    if ram_case and "-rx-dualram" in image.name:
        suffix = "-dualsave" if save else "-dualram"
    check(build.endswith(suffix) and original != NAME.encode() and job() == 0,
          "unexpected boot state")
    device = d / "registry" / mac.hex()
    status = d / "run" / mac.hex()
    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    flash = {name: i for i, name in enumerate(states) if name.startswith("S_FL_")}
    check(flash, "missing flash counters")
    base = sim.sym("sched_st_runs")[1]
    size = sim.sym("cfg_cand")[1] - sim.sym("cfg_run")[1]
    check(size > 0 and size == sim.sym("cfg_roll")[1] - sim.sym("cfg_cand")[1],
          "unexpected OM layout")

    def settings():
        return sim.peek("cfg_run", size), sim.peek("cfg_cand", size)

    def flash_runs():
        return {name: int.from_bytes(sim.peek(f"x:{base + 2*i}", 2), "little")
                for name, i in flash.items()}

    def no_flash():
        check(sim.peek("fl_kind", 1) == bytes(1) and not any(flash_runs().values()),
              "unexpected flash job")

    def saved_once():
        # Check completion before advancing the simulator for UART readback.
        runs = flash_runs()
        check(runs["S_FL_ERASE"] == runs["S_FL_DONE"] == 1 and
              runs["S_FL_PROG"] and runs["S_FL_VERIFY"] and
              sim.peek("fl_req", 1) == b"\x02" and  # FL_SAVE
              sim.peek("fl_kind", 1) == b"\x00" and sim.peek("fl_finished", 1) == b"\x01",
              "expected one completed FL_SAVE")
        check(field("state.cfg.save") == "done" and field("state.cfg.dirty") == "off" and
              int(field("state.cfg.saved_bytes")) == len(data) + 46, "save readback failed")

    def reboot_offline(expected):
        nonlocal original, transfer, checkin
        original = NAME.encode()
        transfer = checkin = None
        sim.reset()
        sim.link(PHY, True)
        sim.nic_capture()
        cli()
        for _ in range(610):
            pump(100)
            check(job() == 0, "automatic trial after reboot")
        check(checkin and checkin[0] == REGISTER, "missing M1 registration after reboot")
        # Before the first ACK of this boot, the enrolled agent reports connecting.
        check(field("state.controller.status") == "connecting" and
              field("state.controller.acks") == "0", "unexpected controller contact")
        check(field("state.cfg.format") == "ok" and field("state.cfg.load.skipped") == "0"
              and int(field("state.cfg.saved_bytes")) == len(data) + 46 and field("state.cfg.dirty") == "off"
              and field("state.cfg.apply") == "idle" and field("state.cfg.confirm_s") == "0"
              and field("state.cfg.pending") == "0" and field("state.cfg.save") == "idle"
              and "\nstate.cfg.boot_defaults \n" in cli("get state.cfg.boot_defaults"),
              "unclean startup")
        check(field("sys.hostname") == NAME and settings() == expected and job() == 0,
              "offline settings or binding changed")
        health()
        no_flash()
        check_fields(field, dense)
        print(f"offline reboot, {len(data) + 46} bytes, OM unchanged, no retry", flush=True)

    def unchanged():
        check(settings() == baseline, "running or candidate changed")
        no_flash()

    def heartbeat(expected=HEARTBEAT):
        nonlocal acknowledged
        acknowledged = None
        before = int(field("state.controller.acks"))
        for _ in range(450):
            pump(100)
            if status.exists() and f"checkins={before + 1}\n" in status.read_text():
                pump(150)
                check(acknowledged == expected, "wrong M1 check-in kind")
                check(field("state.controller.status") == "online" and
                      int(field("state.controller.acks")) == before + 1, "missing ACK")
                return
        raise AssertionError("missing daemon check-in")

    def reconnect(previous, applied, before):
        released = False
        rollback = None
        while sim.time()[1] - applied < 61_000_000:
            pump(100)
            now = sim.time()[1]
            current = job()
            check(current != 9, "held CONFIRM accepted after reconnect")
            check(current in (7, 10), "unexpected outcome during ACK loss")
            check(rollback is None or current == 10, "trial restarted after rollback")
            if current == 10 and rollback is None:
                rollback = now - applied
                unchanged()
            if acknowledged == REGISTER and not released and now - last_ack >= 200_000:
                # The one-second liveness tick and five-second retry can skew REGISTER.
                check(transfer.held and transfer.dropped and
                      74_000_000 <= last_ack - previous <= 82_000_000,
                      "missing expiry and re-registration")
                check(now - applied < 60_000_000, "missed original confirmation window")
                print("REGISTER ACK gap us", last_ack - previous, "release us", now - applied,
                      "job", current, flush=True)
                inject(transfer.held)
                released = True
        check(released and rollback is not None, "missing reconnect or rollback")
        check(int(field("state.controller.acks")) == before + 1 and
              field("state.controller.status") == "online", "REGISTER ACK not consumed")
        return rollback

    def cut_during_save():
        # Stop midway through the public records, before the RC1 header.
        start = 0x7f000
        flash_path = d / "virtual-nor"
        before = flash_path.read_bytes()
        hit = sim.run_until("fl_addr", ">", start + len(data) // 2, width=4, max_ms=5000)
        check(hit is not None and job() == 7 and sim.peek("fl_kind", 1) == b"\x02",
              "missed managed save")
        sim.powercut()
        after = flash_path.read_bytes()
        sector = after[start:start + 4096]
        check(before[:start] == after[:start] and before[start + 4096:] == after[start + 4096:],
              "write outside startup")
        check(sector[:8] == b"\xff" * 8 and sector[8:32] != b"\xff" * 24 and
              sector[len(data):] == b"\xff" * (4096 - len(data)), "missing interrupted records")
        return after

    def trial(data):
        nonlocal transfer, acknowledged
        before = int(field("state.controller.acks"))
        previous = last_ack
        acknowledged = None
        if ram_case == "reconnect":
            while sim.time()[1] - previous < 25_000_000:
                pump(100)
        success = ram_case in ("confirm", "restart-after")
        unarmed = managed and ram_case == "confirm"
        if unarmed:
            transfer = Trial(device, mac, machine, build, data, ram_case)
            dispatch(sim, True)
            for _ in range(160):
                pump(100)
                if job() == 10:
                    break
            check(transfer.seq == 1 and not transfer.offered and job() == 10,
                  "unarmed daemon delivered a publication")
            check("deploy aborted" in cli("deploy status"), "missing aborted status")
            unchanged()
        arm(daemon, 42 if managed else 1)
        pump(100)
        unchanged()
        check(job() == (10 if unarmed else 0), "automatic dispatch")
        transfer = Trial(device, mac, machine, build, data, ram_case)
        start = sim.time()[1]
        dispatch(sim, managed)
        while sim.time()[1] - start < 15_100_000:
            pump(20)
            if job() == 7:
                break
            check(job() in (6, 2), "trial rejected")
        check(job() == 7 and live_name() == NAME.encode(), "missing hostname trial")
        check(transfer.seq == (2 if unarmed else 1), "unexpected request sequence")
        applied = sim.time()[1]
        trial_settings = settings()
        check(trial_settings == (sim.peek("om_stage", size),) * 2 and
              sim.peek("cfg_roll", size) == baseline[0], "unexpected OM changes")
        no_flash()
        if ram_case == "reconnect":
            elapsed = reconnect(previous, applied, before)
        else:
            while job() == 7 and sim.time()[1] - applied < 62_000_000:
                if ram_case == "powercut" and transfer.confirm:
                    return cut_during_save()
                if save and transfer.confirm and success:
                    # Stop on the first transition, including a premature RAM result.
                    sim.run_until(job_symbol, "!=", 7, width=1, max_ms=100)
                else:
                    pump(100 if transfer.confirm else 20)
            elapsed = sim.time()[1] - applied
        check(transfer.applied and transfer.confirm == (ram_case != "restart-before"),
              "unexpected confirmation state")
        if ram_case in RESTART_CASES:
            check(restarted, "missed daemon restart")
        terminal = (12 if save else 9) if success else 10
        check(job() == terminal, f"expected job {terminal}, got {job()}")
        if success:
            merged = int.from_bytes(sim.peek("deploy_result" if managed else "sim_result", 2), "little")
            check(merged == len(data) + 46, "missing local binding")
            if save:
                saved_once()
            for _ in range(610):
                pump(100)
                check(job() == terminal, "trial restarted after settlement")
            check(acknowledged == HEARTBEAT and last_ack > start and
                  int(field("state.controller.acks")) > before and
                  field("state.controller.status") == "online", "no post-start heartbeat")
            check_fields(field, dense)
            check(settings() == trial_settings, "confirmed settings changed")
        else:
            if ram_case == "reconnect":
                check(74_000_000 <= applied + elapsed - previous <= 82_000_000,
                      "wrong liveness rollback time")
            else:
                check(59_000_000 <= elapsed <= 62_000_000, "wrong rollback deadline")
            unchanged()
        if restarted:
            check(acknowledged == HEARTBEAT and last_ack > applied and
                  field("state.controller.status") == "online", "no heartbeat after daemon restart")
        expected = NAME.encode() if success else original
        check(field("sys.hostname").encode() == expected and live_name() == expected
              and job() == terminal, "settled hostname changed")
        if managed:
            check(("deploy saved" if success else "deploy aborted") in cli("deploy status"),
                  "wrong serial outcome")
        if not save or not success:
            no_flash()
            if save:
                check(field("state.cfg.save") == "idle", "unexpected save attempt")
        print(ram_case, "job", terminal, "trial us", elapsed, flush=True)
        return trial_settings

    def health():
        peak = int(field("state.sched.pass_max_us"))
        print("stack left B", field("state.health.stack_headroom"),
              "pass max us", peak, "ctrl max us", field("state.sched.task.ctrl.max_us"))
        check(peak < 50_000, "scheduler pass reached 50 ms")
        check(field("state.health.hw_timeouts") == "0" and
              sim.peek("sched_overruns", 2) == bytes(2), "timeout or overrun")

    binary = "rtlpgd-managed" if managed else "rtlpgd-ram" if ram_case else "rtlpgd"
    args = [bins / binary, "ctrl0", mac.hex(":"), d / "registry", d / "run", "--l2-config"]
    with ExitStack() as children:
        daemon = start_daemon(children, args, interactive=bool(ram_case))
        for _ in range(400):
            pump(100)
            if (device / "pending").exists():
                break
        pump(250)
        check(field("state.controller.status") == "pending", "missing M1 offer")
        cli("do controller.accept")
        time.sleep(1.05)  # Clear rtlpgd's per-second M1 response limit.
        cli("apply")  # Establish the local M1 binding in RAM only.
        if managed:
            save_and_reset(sim, cli, field)
        heartbeat(REGISTER)
        check((device / "mode").read_bytes() == b"l2", "wrong enrollment mode")
        baseline = settings()
        unchanged()
        print(machine, build, "M1 online", flush=True)

        for revision, (case, length) in enumerate((
                ("single", 52), ("wrong-build", 52), ("wrong-peer", 52),
                ("multi", 1038), ("drop", 1024)), 1):
            data = fixture(bins, device, machine, image, None if ram_case else length, dense=dense)
            version = "wrong-build" if case == "wrong-build" else build
            subprocess.run([bins / "rtlpg-publish", "--l2", d / "registry", mac.hex(":"),
                            machine, version, str(42 if managed else revision)], check=True, timeout=5)
            heartbeat()
            unchanged()
            if revision == 1:
                check(job() == 0, "automatic receipt")
            if ram_case:
                result = trial(data)
                break
            transfer = Transfer(device, mac, machine, build, revision, data, case)
            start = sim.time()[1]
            sim.poke("sim_job", b"\x01")
            busy = False
            while sim.time()[1] - start < 15_100_000:
                pump(20)
                current = job()
                busy |= current == 2
                if current in (4, 5):
                    break
            elapsed = sim.time()[1] - start
            merged = int.from_bytes(sim.peek("deploy_result" if managed else "sim_result", 2), "little")
            print(case, "job", current, "elapsed us", elapsed, "merged", merged,
                  "GETs", transfer.gets, flush=True)
            check(busy and transfer.seq is not None and elapsed <= 15_100_000,
                  "missing busy/query or exceeded deadline")
            if case.startswith("wrong"):
                check(current == 5 and merged == 0, "expected failure")
                if case == "wrong-peer":
                    check(transfer.gets == [0, 0, 0] and not transfer.pending,
                          "unexpected repeat count")
            else:
                blocks = (length + 511) // 512
                expected = list(range(blocks))
                if case == "drop":
                    expected.insert(0, 0)
                check(current == 4 and transfer.gets == expected and transfer.block == blocks, "incomplete transfer")
                # M1 instance header, two field headers, MAC and passkey.
                check(merged == length + 46 and sim.peek("om_input", length) == data,
                      "wrong merged length or public bytes")
            transfer = None
            unchanged()
        if not ram_case:
            heartbeat()
            unchanged()
        if ram_case != "powercut":
            health()
        check(daemon.poll() is None, "daemon exited")
    if ram_case == "powercut":
        # No controller or relay after the cut. Verify a usable local CLI.
        original = transfer = None
        cli()
        check(job() == 0 and field("state.cfg.format") == "blank" and
              field("state.controller.status") == "searching" and
              field("mgmt.ip") == "192.168.10.247" and field("port.2.pvid") == "1",
              "factory fallback after interrupted managed save")
        cli("set sys.hostname recovered")
        cli("apply")
        check(field("sys.hostname") == "recovered" and field("state.cfg.pending") == "0",
              "local recovery unavailable")
        no_flash()
        check((d / "virtual-nor").read_bytes() == result, "implicit recovery write")
        print("Managed power cut, offline factory boot and local Apply passed", flush=True)
    if save and ram_case in ("confirm", "restart-after"):
        saved_once()
        reboot_offline(result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--bin-dir", type=Path, default=HERE / "build")
    parser.add_argument("--ovs", type=Path, default=Path("/home/mick/src/ovs-rtlpg"))
    parser.add_argument("--ram-case", choices=("confirm", "lost", "wrong-seq", "reconnect", "powercut", *RESTART_CASES))
    parser.add_argument("--save", action="store_true", help="verify SAVE=sim with --ram-case")
    parser.add_argument("--dense", action="store_true", help="apply 64 VLANs in exactly 2048 bytes")
    args = parser.parse_args()
    if args.ram_case == "powercut" and not (args.save and args.dense):
        parser.error("powercut requires --save --dense")
    if args.dense and not args.ram_case:
        parser.error("--dense requires --ram-case")
    if args.save and not args.ram_case:
        parser.error("--save requires --ram-case")
    profile = "l2ram-save" if args.save else "l2ram" if args.ram_case else "l2"
    image = args.image
    if args.ram_case and args.save and image.name.endswith("-rx-managed.bin"):
        profile = "managed"
    if args.ram_case and "-rx-dualram" in image.name:
        profile = "dualram-save" if args.save else "dualram"
    machine = next((m for m in BOARDS if image.name.endswith(
        f"-{m}-compact-digest-1-strict-rx-{profile}.bin")), None)
    check(machine and image.name.startswith("rtlplayground-v"), f"expected RX={profile} application")
    check(socket.if_nameindex() == [(1, "lo")] and
          not os.path.samefile("/proc/self/ns/net", "/proc/1/ns/net"),
          "run inside a fresh unshare --net namespace")
    os.umask(0o077)
    sys.path.insert(0, str(args.ovs / "tests"))
    from rtlsim_ctl import Sim
    board = args.ovs / "boards" / (machine.lower() + ".json")
    with tempfile.TemporaryDirectory() as tmp, open("/dev/net/tun", "r+b", buffering=0) as tap:
        bridge(tap)
        source = {"image": str(image)}
        if args.ram_case == "powercut":
            flash_path = Path(tmp) / "virtual-nor"
            app = image.read_bytes()
            check(len(app) == 0x3a000, "expected compact application")
            flash_path.write_bytes(app.ljust(2**21 if machine == "KEEPLINK_KP_9000_9XHPML_V1_2" else 2**19, b"\xff"))
            source = {"flash": str(flash_path)}
        with Sim(**source, board=str(board), map=str(image.parent / "rtlplayground.map"),
                 args=("--quiet",), stderr=subprocess.DEVNULL) as sim:
            exercise(sim, tap.fileno(), Path(tmp), args.bin_dir, machine, image, args.ram_case, args.save, args.dense)
        isolated()
    print("PASS", machine)


if __name__ == "__main__":
    main()
