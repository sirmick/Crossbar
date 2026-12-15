"""Feed synthetic Python RC1 records to the sanitized firmware checks."""
from pathlib import Path
import struct
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "controller"))
from compile_test import SCHEMAS, declarations, rc


def frame(body):
    return rc.MAGIC + struct.pack("<HH", len(body), rc.crc16(body)) + body


def exercise(machine, schema):
    stream = bytearray()
    local = ["set controller.peer 02:00:00:00:00:00",
             "set controller.passkey " + "a"*32, "set web.password " + "b"*20]

    def send(data, size=0):
        stream.extend(f"{len(data)} {size}:".encode())
        if len(data) <= rc.CONFIG_LEN:
            stream.extend(data)

    def encode(*lines):
        return rc.txt2bin(schema, lines)

    def accept(lines):
        data = encode(*lines)
        merged = encode(*(lines + local))
        send(data, len(merged))
        return data, len(merged)

    if schema.board.min_port == 0:
        # A reduced synthetic startup sector reaches both sides of the size gate.
        _, exact = accept(["set sys.hostname xx"])
        assert exact == 100
        send(encode("set sys.hostname xxx"))
        subprocess.run(["build/strict/checksmall"], input=stream, check=True)
        stream.clear()

    base, _ = accept(["set sys.hostname sample"])
    accept(["set web.session_timeout_s 1234"])
    accept(list(declarations(schema, True)))
    accept(["del vlan.1", "set mgmt.vlan 2"] +
           [f"set port.{p}.pvid 2" for p in schema.board.fronts()] +
           [f"set vlan.{v}.members all" for v in range(2, 66)])
    dense = list(declarations(schema, False))
    for v in range(2, 65):
        dense.extend(f"set vlan.{v}." + f for f in ("members all", "tagged all", "name " + "x"*15))
    public, size = accept(dense)
    print(machine, "dense public", len(public), "merged", size, flush=True)

    for lines in [
        local, local[:1], local[1:2], local[2:], ["set controller.port 1234"],
        ["set port.1.pvid 99"], ["set mgmt.vlan 88"], ["del vlan.1"],
        ["set vlan.1.members 2", "set vlan.1.tagged 1"],
        ["set vlan.1.name bad name"], ["set sys.hostname bad name"],
        ["set lag.1.mode static", "set lag.2.mode lacp",
         "set lag.1.members 1-2", "set lag.2.members 2-3"],
        ["set lag.1.mode static", "set lag.1.members 1-2", "set port.2.pvid 0"],
        ["set mirror.enabled on"], ["set stp.fwd_delay_s 4"],
        ["set port.1.bw_in_kbps 17"],
    ]:
        send(encode(*lines))

    # Move a copper-only field to an SFP port, then to an unknown port.
    enabled = bytearray(encode("set port.1.enabled off")[8:])
    for port in (schema.board.fronts()[-1], 255):
        enabled[-6] = port
        send(frame(enabled))
    enabled[-6] = 1
    enabled[-1] = 1  # explicitly encoded default
    send(frame(enabled))

    # Extra keyed entry beyond the 64 slots, despite a valid CRC.
    full = encode(*(f"set vlan.{v}.members all" for v in range(2, 65)))[8:]
    send(frame(full + bytes([full[0], 65, 0, 0])))

    for i in range(len(base)):
        send(base[:i])
    for i in range(8):
        send(base[:i] + bytes([base[i] ^ 1]) + base[i+1:])
    send(base + b'\0')
    send(bytes(4097))
    body = base[8:]
    for changed in [b'', bytes(4088), body + b'\0', body * 2, body[12:] + body[:12],
                    body[:12] * 2 + body[12:], body[:6] + b's\0mple' + body[12:]]:
        send(frame(changed))
    for i in range(len(body)):
        send(frame(body[:i]))
    for offset in (0, 1, 2, 3, 4, 5):
        send(frame(body[:offset] + b'\xff' + body[offset+1:]))
    for path, bad in [('mirror.port 1', 254), ('mirror.enabled on', 2),
                      ('port.1.mtu 1500', 255)]:
        data = bytearray(encode('set ' + path)[8:])
        data[-1] = bad
        send(frame(data))
    accept(["set sys.hostname after"])
    subprocess.run([f"build/strict/check{schema.board.min_port}"], input=stream, check=True)


for name, s in SCHEMAS.items():
    exercise(name, s)
