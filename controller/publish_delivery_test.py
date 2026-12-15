"""End-to-end publication test. Run with sudo unshare --net python3 -B."""
import hashlib
import os
import secrets
import select
import signal
import struct
import subprocess
import tempfile
import time
from pathlib import Path

from routed_test import (ACK, DISCOVER, HERE, MAC, OFFER, PORT, REGISTER, SERVER,
                         SPORT, WIRE, ZERO, check, network, packet, process, provision, udp)

TFTP = 1069
RRQ = b'\0\1config.bin\0octet\0'
BUILD = 'v0.1.0-lab'
BINS = HERE / 'build'


def transaction(d, enter, board, static):
    key = secrets.token_hex(16).encode()
    identity = ZERO
    registry = d / 'registry'
    device = registry / MAC.hex()
    if static:
        provision(d, key)
    args = [*enter, BINS/'rtlpgd', 'ctrl0', MAC.hex(':'), registry, d/'run', SERVER, str(TFTP)]
    target = struct.pack('!32s32s', board.encode(), BUILD.encode())
    revision = 2**63 + 17

    def publish(n):
        subprocess.run([BINS/'rtlpg-publish', registry, MAC.hex(':'), board, BUILD, str(n)],
                       check=True, timeout=5)
        subprocess.run([BINS/'rtlpg-compile', board, device/'config.om', d/'reference'],
                       check=True, timeout=5)
        return (d/'reference').read_bytes()

    def exchange(request):
        ctrl.sendto(request, (SERVER, PORT))
        data, src = ctrl.recvfrom(1024)
        check(src == (SERVER, PORT), 'incorrect reply source')
        return data

    def offer(n, payload):
        time.sleep(1.05)
        reply = exchange(packet(6, 3, key, identity) + target + bytes(8))
        expected = (packet(7, 3, peer=identity) + target +
                    struct.pack('!QHH', n, len(payload), TFTP) + hashlib.sha256(payload).digest())
        check(reply == expected, 'wrong revision, target, length or digest')

    def begin():
        data.sendto(RRQ, (SERVER, TFTP))
        block, tid = data.recvfrom(1024)
        check(tid[0] == SERVER and tid[1] != TFTP and block[:4] == b'\0\3\0\1',
              'invalid first block')
        return block[4:], tid

    def interrupted(tid):
        data.sendto(b'\0\4\0\1', tid)
        check(not select.select([data], [], [], .35)[0], 'revoked transfer continued')

    def finish_with_queued_request(last, tid):
        # Queue the last ACK (or cancellation) and another RRQ before
        # the same poll wake. A completed offer cannot start a new TID.
        daemon.send_signal(signal.SIGSTOP)
        try:
            os.waitpid(daemon.pid, os.WUNTRACED)
            data.sendto(last, tid)
            ctrl.sendto(RRQ, (SERVER, TFTP))
            time.sleep(.05)
        finally:
            daemon.send_signal(signal.SIGCONT)
        check(not select.select([ctrl, data], [], [], .35)[0],
              'transfer restarted without a new offer')

    with udp('192.0.2.1', SPORT) as ctrl, udp('192.0.2.1', 0) as data, \
            process(args, stdout=subprocess.PIPE) as daemon:
        ctrl.settimeout(3)
        data.settimeout(3)
        check(select.select([daemon.stdout], [], [], 5)[0] and
              daemon.stdout.readline().startswith(b'listening'), 'daemon startup')
        if not static:
            reply = exchange(packet(DISCOVER, 1))
            *_, key, identity = WIRE.unpack(reply)
            check(identity != ZERO and reply == packet(OFFER, 1, key, identity), 'bad offer')
            time.sleep(1.05)
        check(exchange(packet(REGISTER, 2, key, identity)) == packet(ACK, 2, peer=identity),
              'registration failed')
        saved = b'sys.hostname lab\n' + b''.join(
            f'vlan.{n}.name Network{n}\nvlan.{n}.members 1-3\n'.encode()
            for n in range(2, 45)) + b'ok\n'
        subprocess.run([BINS/'rtlpg-import', registry, MAC.hex(':')], input=saved, check=True)
        query = packet(6, 3, key, identity) + target + bytes(8)
        ctrl.sendto(query, (SERVER, PORT))
        check(not select.select([ctrl], [], [], .3)[0], 'import implicitly published')
        old = publish(revision)
        check(len(old) > 512, 'test needs multiple blocks')
        offer(revision, old)
        first, tid = begin()
        check(first == old[:512], 'incorrect initial snapshot')
        # Two equal-length replacements before another client ACK.
        for i in (1, 2):
            (device/'config.om').write_bytes((device/'config.om').read_bytes().replace(
                b'sys.hostname lab' if i == 1 else b'sys.hostname one',
                b'sys.hostname one' if i == 1 else b'sys.hostname two'))
            fresh = publish(revision + i)
        check(len(fresh) == len(old), 'replacement length changed')
        check(fresh != old, 'unchanged replacement')
        interrupted(tid)
        offer(revision + 2, fresh)
        _, tid = begin()
        finish_with_queued_request(b'\0\5\0\0cancel\0', tid)
        offer(revision + 2, fresh)
        part, tid = begin()
        output = bytearray()
        index = 1
        while True:
            output.extend(part)
            check(len(output) <= 4096, 'unbounded transfer')
            ack = struct.pack('!HH', 4, index)
            if len(part) < 512:
                finish_with_queued_request(ack, tid)
                break
            data.sendto(ack, tid)
            index += 1
            block, src = data.recvfrom(1024)
            check(src == tid and block[:4] == struct.pack('!HH', 3, index), 'block order')
            part = block[4:]
        check(output == fresh and key not in output, 'download mismatch or exposed credential')
        offer(revision + 2, fresh)
        _, tid = begin()
        (device/'passkey').unlink()
        interrupted(tid)
        check(daemon.poll() is None, 'daemon exited')
        print('PASS', board, 'static' if static else 'discovered', len(output), 'bytes', flush=True)


if __name__ == '__main__':
    os.umask(0o077)
    with network() as enter:
        for machine, static in [('KEEPLINK_KP_9000_9XHPML_V1_2', False),
                                ('SWGT024_V2_0_UNMANAGED', True)]:
            with tempfile.TemporaryDirectory() as tmp:
                transaction(Path(tmp), enter, machine, static)
