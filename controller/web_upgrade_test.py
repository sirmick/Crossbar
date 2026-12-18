"""Compact web update regression. Use a fresh unshare --net per board."""
import argparse
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time

from routed_test import CLIENT, CTRL_MAC, GW, check, ip, process
from routed_rx_test import BOARDS


def exercise(args, d):
    machine, = [m for m in BOARDS if m in args.boot.name and m in args.install.name]
    boot = args.boot.read_bytes()
    image = args.install.read_bytes()
    check(args.boot.name.startswith("rtlplayground-boot-") and len(boot) == 0x80000 and
          args.install.name.startswith("rtlplayground-install-") and len(image) == 0x3e000,
          "expected compact boot and install images")
    app = image[:0x3a000]
    version = args.install.name.split("install-")[1].split("-" + machine)[0].encode()
    flash = d / "flash"
    flash.write_bytes(boot.ljust(2**21 if machine == BOARDS[0] else 2**19, b"\xff"))
    os.environ["RTLSIM_OVS"] = str(args.ovs)
    sys.path.insert(0, str(args.tests / "lib"))
    from console import Console, PROMPT
    board = args.ovs / "boards" / (machine.lower() + ".json")
    sock = d / "nic"
    jar = d / "fixture"
    password = secrets.token_hex(8).encode()
    console = Console(args.ovs / "build/rtlsim", args.boot,
                      ["--flash", flash, "--board", board, "--nic", sock, "--nic-port", "4"])

    def cli(command):
        console.log = b""
        console.send(command)
        check(console.expect(PROMPT, 15) and b"\nok\n" in console.log, "fixture CLI failed")
        return console.log

    def http(path, *options, body=None):
        r = subprocess.run(["curl", "-q", "--noproxy", "*", "--max-time", "150",
                            "-sS", "-b", jar, "-c", jar, *options, "http://" + CLIENT + path],
                           input=body, capture_output=True, timeout=155)
        check(r.returncode == 0, f"{path} curl error {r.returncode}")
        return r.stdout

    def login():
        result = http("/login", "-o", "/dev/null", "-w", "%{redirect_url}",
                      "--data-binary", "@-", body=b"pwd=" + password)
        check(result.endswith(b"/index.html"), "fixture login failed")

    def upload(payload):
        return http("/upload", "-F", "uploadedfile=@" + str(payload) +
                    ";type=application/octet-stream", "-H", "Connection: close")

    def install():
        console.log = b""
        verdict = upload(args.install)
        check(b"checksum verified" in verdict, "missing upload verification")
        check(console.expect(PROMPT, 120) and b"Installed\n" in console.log, "loader did not install")
        check(version in cli("get state.sys.version"), "wrong build")
        check(b"sys.hostname web-upgrade\n" in cli("get sys.hostname"), "lost hostname")
        check(b"load.skipped 0\n" in cli("get state.cfg.load.skipped"), "skipped records")
        now = flash.read_bytes()
        check(now[0x7f000:0x80000] == sector and now[:0x4000] == boot[:0x4000],
              "startup sector or loader changed")
        check(now[0x4000:0x3a000] == app[0x4000:] and now[0x3c000:0x3fffe] == app[2:0x4000],
              "installed bytes differ")
        login()
        check(http("/schema.bin") == (args.install.parent / "om/schema.bin").read_bytes(),
              "web schema after reboot")
        print(machine, "PASS install, reboot, startup and HTTP schema", flush=True)

    try:
        with process([sys.executable, "-B", args.tests / "net/tapbridge.py", sock, "tap0"]):
            check(console.expect(PROMPT, 60), "initial boot timeout")
            time.sleep(.1)
            cli("set web.password " + password.decode())
            cli("set sys.hostname web-upgrade")
            cli("apply")
            cli("save")
            sector = flash.read_bytes()[0x7f000:0x80000]
            check(sector.startswith(b"\0RC1"), "missing startup sector")
            login()
            install()
            bad = d / "bad.bin"
            damaged = bytearray(image)
            damaged[0x5000] ^= 1
            bad.write_bytes(damaged)
            check(b"checksum failed" in upload(bad), "damaged firmware not rejected")
            check(version in cli("get state.sys.version"), "lost CLI after refusal")
            print(machine, "PASS refused corrupted image", flush=True)
            install()  # Also check that the receiver on the new image still works.
    finally:
        console.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("boot", type=Path)
    parser.add_argument("install", type=Path)
    parser.add_argument("--ovs", type=Path, default=Path("../ovs-rtlpg").resolve())
    parser.add_argument("--tests", type=Path, default=Path("../rtlpg-tests").resolve())
    args = parser.parse_args()
    check(socket.if_nameindex() == [(1, "lo")] and
          not os.path.samefile("/proc/self/ns/net", "/proc/1/ns/net"), "need fresh namespace")
    os.umask(0o077)
    with tempfile.TemporaryDirectory() as tmp:
        ip("tuntap", "add", "dev", "tap0", "mode", "tap")
        ip("link", "set", "tap0", "address", CTRL_MAC.hex(":"), "up")
        ip("addr", "add", GW + "/24", "dev", "tap0")
        exercise(args, Path(tmp))
