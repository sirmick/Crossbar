"""M3EY/M3EU. Run one compact static UDP/TFTP trial under sudo -n unshare --net."""
import argparse
from contextlib import ExitStack
from functools import partial
import hashlib
import os
from pathlib import Path
import re
import secrets
import select
import signal
import socket
import struct
import subprocess
import time

from apply_fixture import check_fields
from l2_rx_test import RESTART_CASES, arm, dispatch, fixture, save_and_reset, start_daemon
from routed_rx_test import BOARDS, NAME, PHY, TFTP, Transfer, simulate, udp
from routed_test import (ACK, CLIENT, HEARTBEAT, HERE, PORT, REGISTER, SERVER,
                         SPORT, WIRE, check, process, provision)

QUERY, REVISION, APPLIED, CONFIRM = 6, 7, 10, 11
ENDPOINTS = socket.inet_aton(CLIENT) + socket.inet_aton(SERVER)


def wrong_sequence(frame):
    # Rewrite only the sequence and recompute the IPv4 UDP checksum.
    packet = bytearray(frame)
    struct.pack_into("!H", packet, 42 + 12, 2)
    packet[40:42] = bytes(2)
    pseudo = packet[26:34] + b"\0\x11" + packet[38:40]
    length = int.from_bytes(packet[38:40], "big")
    body = pseudo + packet[34:34 + length] + bytes(length % 2)
    total = sum(word for word, in struct.iter_unpack("!H", body))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    struct.pack_into("!H", packet, 40, 0xffff - total or 0xffff)
    return bytes(packet)


def exercise(sim, tap, d, enter, machine, image, *, bins, case, save, dense=False):
    managed = image.name.endswith("-rx-managed.bin")
    job_symbol = "deploy_job" if managed else "sim_job"
    sim.link(PHY, True)
    sim.nic_capture()
    pending = acknowledged = last_ack = None
    revision = 42 if managed else 1
    query = 12 if managed else QUERY
    requested = offered = applied = confirmed = dropped = False
    held = None
    dispatched = False
    paused = False
    rejoined = False
    heartbeat_sent = None

    def job():
        return sim.peek(job_symbol, 1)[0]

    def live_name():
        return sim.peek("hostname", 24).split(b"\0", 1)[0]

    restarted = False

    def control(frame, payload, outbound):
        nonlocal daemon, restarted
        nonlocal pending, acknowledged, last_ack, dropped, held
        nonlocal requested, offered, applied, confirmed, heartbeat_sent, rejoined
        check(len(payload) >= WIRE.size and payload[:11] == mac + b"RTLC\x01",
              "bad control packet")
        kind, seq = struct.unpack_from("!BH", payload, 11)
        if outbound and kind in (REGISTER, HEARTBEAT):
            check(payload == WIRE.pack(mac, b"RTLC", 1, kind, seq, key.encode(), bytes(6)),
                  "wrong static binding")
            if case == "reconnect" and dispatched and kind == REGISTER:
                time.sleep(1.05)  # Clear the host ACK throttle with rtlsim stopped.
            pending = kind, seq, sim.time()[1]
        elif not outbound and kind == ACK:
            check(pending and pending[1] == seq, "unmatched ACK")
            request, _, sent = pending
            pending = None
            if case == "reconnect" and dispatched and not rejoined and request == HEARTBEAT:
                dropped = True
                return None
            if request == REGISTER and dispatched:
                rejoined = True
            if request == HEARTBEAT:
                heartbeat_sent = sent
            acknowledged = request
            last_ack = sim.time()[1]
        else:
            check(dispatched and outbound == (kind in (query, APPLIED)),
                  "unsolicited or wrong direction")
            header = WIRE.pack(mac, b"RTLC", 1, kind, 1,
                               key.encode() if kind == query else bytes(32), bytes(6))
            if kind == query:
                check(job() == 2 and not requested and payload == header + target + bytes(8),
                      "unexpected query")
                requested = True
            elif kind == REVISION:
                check(requested and not offered and payload == header + target +
                      struct.pack("!QHH", revision, len(data), TFTP) + hashlib.sha256(data).digest(),
                      "unexpected offer")
                offered = True
            else:
                transfer.complete()
                check(kind in (APPLIED, CONFIRM) and outbound != applied and not confirmed
                      and payload == header + struct.pack("!QB", revision, 0)
                      and live_name() == NAME.encode(), "unexpected APPLIED or CONFIRM")
                if case in RESTART_CASES and outbound == (case == "restart-before"):
                    check(not restarted, "duplicate restart")
                    daemon = start_daemon(children, args, previous=daemon)
                    restarted = True
                if outbound:
                    applied = True
                else:
                    no_flash()
                    confirmed = True
                    if case in ("lost", "restart-lost"):
                        return None
                    if case == "reconnect":
                        held = frame
                        return None
                    if case == "wrong-seq":
                        return wrong_sequence(frame)
        return frame

    def relay(frame, outbound):
        nonlocal paused
        check(frame[12:14] != b"\x88\xb5", "unexpected Ethernet control path")
        src, dst, payload = udp(frame)
        if src is not None:
            check(frame[26:34] == (ENDPOINTS if outbound else ENDPOINTS[4:] + ENDPOINTS[:4]),
                  "wrong IPv4 endpoints")
            if (src, dst) == ((SPORT, PORT) if outbound else (PORT, SPORT)):
                return control(frame, payload, outbound)
            check(offered and job() == 2, "unexpected UDP traffic")
            if outbound and dst == TFTP:
                check(src and transfer.client_port is None and payload == b"\0\1config.bin\0octet\0",
                      "unexpected RRQ")
                transfer.client_port = src
            elif outbound:
                transfer.forward_ack(src, dst, payload)
                if case == "queued-ack" and transfer.block == len(data) // 512 + 2:
                    # Stop only the nsenter -F daemon before
                    # the relay writes the validated final ACK to the TAP.
                    transfer.complete()
                    resume.callback(daemon.send_signal, signal.SIGCONT)
                    daemon.send_signal(signal.SIGSTOP)
                    _, status = os.waitpid(daemon.pid, os.WUNTRACED)
                    check(os.WIFSTOPPED(status), "daemon did not stop")
                    paused = True
            else:
                transfer.data(src, dst, payload)
        return frame if frame[12:14] in (b"\x08\x00", b"\x08\x06") else None

    def inject(frame):
        try:
            taken = sim.nic_inject(PHY, frame)
        except Exception:
            raise RuntimeError("simulator injection failed") from None
        check(taken, "TAP frame dropped")

    def pump(ms):
        nonlocal paused
        sim.run(ms)
        for _, port, frame in sim.nic_read():
            if port == PHY:
                packet = relay(frame, True)
                if packet:
                    os.write(tap, packet)
                    if paused and applied:
                        # Let both datagrams reach their separate UDP queues
                        # before the daemon processes either socket.
                        time.sleep(.05)
                        resume.close()
                        paused = False
        while select.select([tap], [], [], 0)[0]:
            packet = relay(os.read(tap, 65536), False)
            if packet:
                inject(packet)

    def concurrent_reads():
        # Strict validation owns OM. A CLI read must get a busy reply,
        # while the static login page can still be served over the TAP.
        sim.uart_write("get sys.hostname\r")
        args = ["curl", "-q", "--noproxy", "*", "-fsS", "--max-time", "10",
                "-o", "/dev/null", "-w", "%{http_code}", f"http://{CLIENT}/login.html"]
        start = sim.time()[1]
        with process(args, stdout=subprocess.PIPE) as web:
            while web.poll() is None:
                pump(5)
                check(job() == 2 and sim.peek("om_phase", 1)[0] and sim.time()[1] - start < 2_000_000,
                      "HTTP did not finish during validation")
            check(web.returncode == 0 and web.stdout.read() == b"200", "HTTP read failed")
        check("err: applying\n" in sim.uart_text(), "CLI command not refused while busy")
        print("Concurrent CLI busy and HTTP 200 in us", sim.time()[1] - start, flush=True)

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

    cli()
    mac = sim.peek("board_mac", 6)
    original = field("sys.hostname").encode()
    build = field("state.sys.version")
    suffix = "-rtsave" if save else "-routedram"
    if managed:
        suffix = "-managed"
    if "-rx-dualram" in image.name:
        suffix = "-dualsave" if save else "-dualram"
    check(build.endswith(suffix) and
          original != NAME.encode() and job() == 0,
          "unexpected boot state")
    device = d / "registry" / mac.hex()
    status = d / "run" / mac.hex()
    states = re.findall(r"^\s*(S_\w+),", (image.parent / "sched/sched_gen.h").read_text(), re.M)
    flash = {name: i for i, name in enumerate(states) if name.startswith("S_FL_")}
    check({"S_FL_ERASE", "S_FL_PROG", "S_FL_VERIFY", "S_FL_DONE"} <= flash.keys(),
          "missing flash counters")
    base = sim.sym("sched_st_runs")[1]
    size = sim.sym("cfg_cand")[1] - sim.sym("cfg_run")[1]
    check(size > 0 and size == sim.sym("cfg_roll")[1] - sim.sym("cfg_cand")[1],
          "unexpected OM layout")

    def settings():
        return sim.peek("cfg_run", size), sim.peek("cfg_cand", size)

    def no_flash():
        check(sim.peek("fl_kind", 1) == bytes(1) and
              all(sim.peek(f"x:{base + 2*i}", 2) == bytes(2) for i in flash.values()),
              "unexpected flash job")

    def one_save():
        def runs(step):
            return int.from_bytes(sim.peek(f"x:{base + 2*flash[step]}", 2), "little")

        check(runs("S_FL_ERASE") == runs("S_FL_DONE") == 1 and
              runs("S_FL_PROG") and runs("S_FL_VERIFY") and
              sim.peek("fl_kind", 1) == bytes(1), "expected one completed save")

    def unchanged():
        check(settings() == baseline, "running or candidate changed")
        no_flash()

    def online(count, kind):
        for _ in range(450):
            pump(100)
            if acknowledged == kind and status.exists() and f"checkins={count}\n" in status.read_text():
                pump(150)
                check(field("state.controller.status") == "online" and
                      int(field("state.controller.acks")) == count, "missing firmware ACK")
                return
        raise AssertionError("missing daemon check-in")

    key = secrets.token_hex(16)
    provision(d, key.encode(), mac)
    data = fixture(bins, device, machine, image, None, dense=dense)
    target = struct.pack("!32s32s", machine.encode(), build.encode())
    transfer = Transfer(data, None)
    args = [*enter, bins / ("rtlpgd-managed" if managed else "rtlpgd-routed-ram"), "ctrl0", mac.hex(":"), d / "registry",
            d / "run", SERVER, str(TFTP)]
    with ExitStack() as children, ExitStack() as resume:
        daemon = start_daemon(children, args)
        cli("set controller.address " + SERVER)
        cli("set controller.passkey " + key)
        cli("apply")
        if managed:
            save_and_reset(sim, cli, field)
        online(1, REGISTER)
        baseline = settings()
        check(all(key.encode() in cfg and socket.inet_aton(SERVER) in cfg for cfg in baseline),
              "missing local binding in baseline")
        subprocess.run([bins / "rtlpg-publish", d / "registry", mac.hex(":"),
                        machine, build, str(revision)], check=True, timeout=5)
        online(2, HEARTBEAT)
        previous = last_ack
        acknowledged = None
        if case == "reconnect":
            while sim.time()[1] - previous < 25_000_000:
                pump(100)
        check(job() == 0, "automatic receipt")
        arm(daemon, 42 if managed else 1)
        pump(100)
        unchanged()
        check(job() == 0 and live_name() == original, "automatic dispatch")
        dispatched = True
        start = sim.time()[1]
        dispatch(sim, managed)
        reads_pending = dense
        while sim.time()[1] - start < 15_100_000 and job() != 7:
            pump(20)
            check(job() in (6, 2, 7), "trial rejected")
            if reads_pending and sim.peek("om_phase", 1)[0]:
                concurrent_reads()
                reads_pending = False
        check(not reads_pending, "missed strict validation")
        trial = sim.time()[1]
        check(job() == 7 and live_name() == NAME.encode(), "missing hostname trial")
        transfer.complete()
        check(int.from_bytes(sim.peek("deploy_result" if managed else "sim_result", 2), "little") == len(data) + 44,
              "missing static binding")
        changed = settings()
        name = NAME.encode()
        check(changed == (sim.peek("om_stage", size),) * 2 and
              sim.peek("cfg_roll", size) == baseline[0], "unexpected OM changes")
        no_flash()
        success = case in ("confirm", "queued-ack", "restart-after")
        terminal = (12 if save else 9) if success else 10
        settled = released = None
        while sim.time()[1] - trial < 61_000_000:
            if terminal == 12 and confirmed and settled is None:
                pump(1)  # Sample through the asynchronous write and readback.
            else:
                pump(100 if confirmed else 20)
            now = sim.time()[1]
            current = job()
            if case == "queued-ack" and current == 10 and applied and not confirmed:
                raise AssertionError("rollback without CONFIRM after queued ACK and APPLIED")
            check(current == terminal or (current == 7 and settled is None), "wrong settlement")
            if current == terminal and settled is None:
                settled = now - trial
                if terminal == 12:
                    check(confirmed, "save before CONFIRM")
                    one_save()
                elif terminal == 10:
                    unchanged()
            if (case == "reconnect" and acknowledged == REGISTER and
                    released is None and now - last_ack >= 200_000):
                check(held and dropped and 74_000_000 <= last_ack - previous <= 82_000_000,
                      "missing expiry or re-registration")
                check(current == 10 and field("state.controller.status") == "online" and
                      int(field("state.controller.acks")) == 3,
                      "firmware did not consume REGISTER ACK before delayed confirmation")
                released = sim.time()[1] - trial
                check(released < 60_000_000, "missed original confirmation window")
                inject(held)
        check(applied and confirmed == (case != "restart-before") and settled is not None,
              "unexpected CONFIRM or settlement")
        if case in RESTART_CASES:
            check(restarted, "missed daemon restart")
        if case == "reconnect":
            check(released and 74_000_000 <= trial + settled - previous <= 82_000_000 and
                  int(field("state.controller.acks")) == 3, "wrong expiry or reconnect")
            print("REGISTER ACK gap us", last_ack - previous, "release us", released)
        else:
            check(acknowledged == HEARTBEAT and last_ack > start and
                  int(field("state.controller.acks")) > 2, "no post-start heartbeat")
            if terminal == 10:
                check(59_000_000 <= settled <= 61_000_000, "wrong rollback deadline")
        # Start a new observation after settlement and the original trial window.
        # A pending pre-window request or a still-live lease cannot qualify.
        expected = name if success else original
        final_settings = changed if success else baseline
        count = int(field("state.controller.acks"))
        after = sim.time()[1]
        while sim.time()[1] - after < 45_000_000:
            pump(100)
            check(job() == terminal and live_name() == expected, "unstable terminal state")
            if heartbeat_sent is not None and heartbeat_sent > after:
                pump(150)
                check(int(field("state.controller.acks")) > count,
                      "post-settlement heartbeat ACK not consumed")
                break
        else:
            raise AssertionError("missing fresh post-settlement heartbeat and ACK")
        check(field("state.controller.status") == "online" and
              field("sys.hostname").encode() == expected and live_name() == expected and
              settings() == final_settings and job() == terminal,
              "wrong final state")
        print(machine, build, case, "job", terminal, "dispatch to trial us", trial - start,
              "trial us", settled)
        peak = int(field("state.sched.pass_max_us"))
        print("stack left B", field("state.health.stack_headroom"),
              "pass max us", peak, "ctrl max us", field("state.sched.task.ctrl.max_us"))
        check(peak < 50_000, "scheduler pass reached 50 ms")
        if managed:
            check(("deploy saved" if success else "deploy aborted") in cli("deploy status"),
                  "wrong serial outcome")
        if success:
            check_fields(field, dense)
        if terminal == 12:
            check(field("state.cfg.save") == "done" and
                  int(field("state.cfg.saved_bytes")) == len(data) + 44 and
                  field("state.cfg.dirty") == "off", "save readback failed")
            one_save()
        else:
            no_flash()
        check(field("state.health.hw_timeouts") == "0" and
              sim.peek("sched_overruns", 2) == bytes(2), "timeout or overrun")
        check(daemon.poll() is None, "daemon exited")

    if terminal == 12:
        # The daemon has exited. Keep the router for ARP, and use the same
        # simulator instance so its in-memory NOR survives the reset.
        pending = acknowledged = None
        dispatched = False
        sim.reset()
        sim.link(PHY, True)
        sim.nic_capture()
        cli()

        def restored():
            check(job() == 0 and live_name() == name and settings() == changed,
                  "offline boot changed settings or started another trial")

        restored()
        check_fields(field, dense)
        check(field("state.cfg.format") == "ok" and field("state.cfg.load.skipped") == "0"
              and int(field("state.cfg.saved_bytes")) == len(data) + 44
              and field("state.cfg.apply") == "idle" and field("state.cfg.save") == "idle"
              and field("sys.hostname").encode() == name, "wrong startup after reset")
        for _ in range(610):
            pump(100)
            restored()
        check(pending and pending[0] == REGISTER and acknowledged is None and
              field("state.controller.acks") == "0" and
              field("state.controller.status") == "connecting",
              "expected unanswered registration after reset")
        no_flash()
        print("offline reboot preserved both OM copies and static binding")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--bin-dir", type=Path, default=HERE / "build")
    parser.add_argument("--ovs", type=Path, default=Path("/home/mick/src/ovs-rtlpg"))
    parser.add_argument("--ram-case", required=True,
                        choices=("confirm", "queued-ack", "lost", "wrong-seq", "reconnect", *RESTART_CASES))
    parser.add_argument("--save", action="store_true", help="require SAVE=sim firmware")
    parser.add_argument("--dense", action="store_true", help="apply 64 VLANs in exactly 2048 bytes")
    args = parser.parse_args()
    profile = "routedram-save" if args.save else "routedram"
    if args.save and args.image.name.endswith("-rx-managed.bin"):
        profile = "managed"
    if "-rx-dualram" in args.image.name:
        profile = "dualram-save" if args.save else "dualram"
    board = next((m for m in BOARDS if args.image.name.endswith(
        f"-{m}-compact-digest-1-strict-rx-{profile}.bin")), None)
    check(board and args.image.name.startswith("rtlplayground-v"), f"expected {profile} application")
    simulate(args.image, board, args.ovs,
             partial(exercise, bins=args.bin_dir, case=args.ram_case, save=args.save, dense=args.dense))
