"""Offline C peer acceptance checks. Synthetic pipe input only."""
import argparse
import secrets
import struct

from link_test import Peer, controller, peer_command
from routed_test import MAC, check


def test(command, path, size):
    now = 1000
    peer = Peer(MAC, secrets.token_bytes(16), path, "board", "build", bytes(size), "offline")
    with controller(command, peer, lambda: now):
        hello = b"RTM4\x01" + MAC + secrets.token_bytes(16) + bytes(19)
        check(not peer.request(hello[:-1]), "short hello")
        peer.exchange(hello)
        seq = 0

        def send(kind, *, index=0, revision=bytes(8), extra=b"", reject=False):
            nonlocal seq
            seq += 1
            payload = bytes([kind, index]) + bytes(4) + revision + bytes(8) + extra
            header = b"R\x04" + struct.pack("!HI", len(payload), seq)
            packet = header + peer.incoming.encrypt(seq.to_bytes(12, "big"), payload, header)
            damaged = packet[:-1] + bytes([packet[-1] ^ 1])
            check(not peer.request(damaged), "damaged request")
            reply = peer.request(packet)
            if reject:
                check(not reply, "unexpected authorization")
                return
            check(reply and reply[:2] == b"R\x04", "missing reply")
            body = peer.outgoing.decrypt(bytes(8) + reply[4:8], reply[8:], reply[:8])
            check(body[0] == (kind | 128) and body[2:6] == header[4:], "correlation")
            return body

        send(1)
        send(2, extra=peer.target, reject=True)
        peer.request(b"")
        send(2, extra=bytes(64), reject=True)
        send(2, extra=peer.target)
        send(2, extra=peer.target, reject=True)
        send(3, revision=bytes(8), reject=True)
        send(3, index=1, revision=peer.revision, reject=True)
        send(4, revision=peer.revision, reject=True)
        for index, pos in enumerate(range(0, size, 480)):
            body = send(3, index=index, revision=peer.revision)
            check(body[22:] == peer.data[pos:pos+480], "block boundary")
        count = (size + 479) // 480
        send(3, index=count, revision=peer.revision, reject=True)
        now += 60000 if size == 480 else 59999
        send(4, index=count, revision=peer.revision, reject=size == 480)
        send(4, index=count, revision=peer.revision, reject=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--peer", choices=("native", "sanitize", "mips"), default="native")
    mode = parser.parse_args().peer
    for transport in (1, 2):
        for length in (480, 481, 4096):
            test(peer_command(mode), transport, length)
    print("PASS", mode, "both paths, authorization, correlation, block boundaries and expiry")
