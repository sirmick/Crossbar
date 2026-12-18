"""Local timed Apply in a private two-switch fabric. See controller/M3T.md."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import re
import socket
import sys
import time

from routed_test import check

KEEP = "keeplink_kp_9000_9xhpml_v1_2"
SWGT = "swgt024_v2_0_unmanaged"
PROMPT = re.compile(rb"\n(\[confirm [0-9]+\] )?\*?> ")
MGMT = {"a": "192.168.10.11", "b": "192.168.10.12"}


def exercise(net):
    def cli(sw, line, *, polling=False):
        console = net.labs[sw].console
        start = len(console.log)
        console.send(line)
        check(console.expect(PROMPT, 10), f"{sw} timeout on {line}")
        reply = console.log[start:]
        if polling and b"\nerr: applying\n" in reply:
            return b""  # The undo walk has exclusive use of the OM cursor.
        check(b"\nok\n" in reply, f"{sw} refused {line}")
        return reply

    def setup(net):
        for sw, ip in MGMT.items():
            for line in (f"set mgmt.ip {ip}", "set vlan.30.members 2,4",
                         "set vlan.30.tagged 4", "set port.2.pvid 30", "apply"):
                cli(sw, line)

    def ping(host, ip):
        return net.sh(host, "ping", "-n", "-c", "1", "-W", "1", ip).returncode == 0

    def page(sw):
        reply = net.sh("admin", "curl", "-q", "--noproxy", "*", "-fsS", "--max-time", "4",
                       "-o", "/dev/null", "-w", "%{http_code}", f"http://{MGMT[sw]}/login.html")
        return reply.returncode == 0 and reply.stdout == "200"

    net.start(ready=PROMPT, after_boot=setup)
    time.sleep(1)
    for sw in MGMT:
        check(ping("admin", MGMT[sw]) and page(sw), f"unreachable management on {sw}")
    check(ping("left", "10.30.0.2"), "missing VLAN 30 path")
    print("Both management addresses and the tagged data trunk are reachable", flush=True)

    # VLAN 40 exists on b but has no member on the cable. No confirm is sent.
    cli("b", "set vlan.40.members 3")
    cli("b", "set mgmt.vlan 40")
    cli("b", "apply 20")
    check(b"state.cfg.apply confirm\n" in cli("b", "get state.cfg.apply"), "missing trial")
    check(not ping("admin", MGMT["b"]), "remote management did not disappear")
    with ThreadPoolExecutor(max_workers=2) as pool:
        traffic = pool.submit(net.sh, "left", "ping", "-n", "-c", "12", "-i", "0.2",
                              "-W", "1", "10.30.0.2")
        web = pool.submit(page, "a")
        for _ in range(4):
            check(b"mgmt.vlan 40\n" in cli("b", "get mgmt.vlan"), "trial ended early")
        check(web.result(), "near switch web UI stopped responding")
        result = traffic.result()
        check(result.returncode == 0 and "12 received" in result.stdout, "VLAN 30 lost packets")
    check(b"state.cfg.apply confirm\n" in cli("b", "get state.cfg.apply"), "missed window")
    print("Remote management down, near HTTP up, 12/12 VLAN 30 probes delivered", flush=True)
    end = time.monotonic() + 90
    while b"\nstate.cfg.apply rolled_back\n" not in cli("b", "get state.cfg.apply", polling=True):
        check(time.monotonic() < end, "rollback timeout")
        time.sleep(.25)
    for cmd in ("get mgmt.vlan", "get -c mgmt.vlan"):
        check(b"mgmt.vlan 1\n" in cli("b", cmd), "management VLAN not restored")
    check(ping("admin", MGMT["b"]) and page("b"), "remote management did not recover")
    check(ping("left", "10.30.0.2"), "VLAN 30 lost after rollback")
    print("PASS rollback restored remote ICMP and HTTP, VLAN 30 still reachable")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("keep", type=Path)
    parser.add_argument("swgt", type=Path)
    parser.add_argument("--ovs", type=Path, default=Path(__file__).resolve().parents[2] / "ovs-rtlpg")
    args = parser.parse_args()
    check(socket.if_nameindex() == [(1, "lo")], "run in a fresh network namespace")
    sys.path.insert(0, str(args.ovs / "tools"))
    from rtlswitch import Net

    def board(image, machine):
        suffix = f"-{machine.upper()}-compact-digest-1-strict-rx-"
        check(image.name.startswith("rtlplayground-v") and image.name.endswith(
            (suffix + "dualram-save.bin", suffix + "managed.bin")), "wrong image")
        return {"image": str(image), "board": str(args.ovs / "boards" / (machine + ".json"))}

    topo = {
        "switches": {"a": board(args.keep, KEEP), "b": board(args.swgt, SWGT)},
        "links": [["a.4", "b.4"]],
        "hosts": {"admin": {"port": "a.1", "ip": "192.168.10.10/24"},
                  "left": {"port": "a.2", "ip": "10.30.0.1/24"},
                  "right": {"port": "b.2", "ip": "10.30.0.2/24"}},
    }
    with open(os.devnull, "w") as quiet:
        net = Net(str(args.keep), topo, str(args.ovs / "build/rtlsim"),
                  prefix=f"m{os.getpid()}", stderr=quiet)
        try:
            exercise(net)
        finally:
            net.stop()


if __name__ == "__main__":
    main()
