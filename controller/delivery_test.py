"""Run via make -f delivery.mk test-delivery with the synthetic publication."""
from contextlib import contextmanager
from pathlib import Path
import os
import signal
import socket
import subprocess
import tempfile
import time


def ip(*args):
    subprocess.run(['ip', *args], check=True)


def peer(address, port):
    sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    sock.bind((address, port))
    sock.settimeout(.2)
    return sock


def setup():
    with open('/proc/self/ns/net', 'rb') as original:
        ip('link', 'add', 'controller0', 'type', 'veth', 'peer', 'name', 'switch0')
        ip('addr', 'add', '192.0.2.1/24', 'dev', 'controller0')
        ip('link', 'set', 'controller0', 'up')
        os.unshare(os.CLONE_NEWNET)
        with open('/proc/self/ns/net', 'rb') as client:
            os.setns(original.fileno())
            subprocess.run(['ip', 'link', 'set', 'switch0', 'netns',
                            f'/proc/self/fd/{client.fileno()}'],
                           pass_fds=(client.fileno(),), check=True)
            os.setns(client.fileno())
        ip('link', 'set', 'switch0', 'up')
        for addr in ('192.0.2.2', '192.0.2.3'):
            ip('addr', 'add', addr + '/24', 'dev', 'switch0')
        sockets = peer('192.0.2.2', 49269), peer('192.0.2.3', 49269), peer('192.0.2.2', 49270)
        os.setns(original.fileno())
        return sockets


@contextmanager
def running(*args):
    with subprocess.Popen(command + list(args), stdout=subprocess.PIPE) as proc:
        try:
            assert proc.stdout.readline().startswith(b'listening')
            yield proc
            assert proc.poll() is None
        finally:
            proc.terminate()


def silent(sock, msg, endpoint):
    sock.sendto(msg, endpoint)
    try:
        sock.recv(1024)
    except TimeoutError:
        return
    raise AssertionError('unexpected reply')


def finish_with_queued_rrq(proc, tid, terminal):
    # Put both sockets in the same poll wake, using another client port.
    proc.send_signal(signal.SIGSTOP)
    try:
        assert os.WIFSTOPPED(os.waitpid(proc.pid, os.WUNTRACED)[1])
        data.sendto(terminal, tid)
        client.sendto(rrq, tftp)
        time.sleep(.05)
    finally:
        proc.send_signal(signal.SIGCONT)
    try:
        client.recv(1024)
    except TimeoutError:
        closed()
        return
    raise AssertionError('queued RRQ reused the completed offer')


def closed():
    # A fresh bind proves the listener is gone even if it ignores our peer.
    peer(*tftp).close()


def exchange(sock, msg, expected):
    sock.sendto(msg, server)
    assert sock.recvfrom(1024) == (expected, server)


def packet(kind, token):
    return mac + b'RTLC' + bytes([1, kind, 1, 2]) + token + identity


os.umask(0o077)
client, moved, data = setup()
server = ('192.0.2.1', 49268)
tftp = (server[0], 1069)
mac = bytes.fromhex('020000000022')
key = b'a'*32
target = b'SWGT024_V2_0_UNMANAGED'.ljust(32, b'\0') + b'v1'.ljust(32, b'\0')
revision = (2**63+1).to_bytes(8, 'big')
rrq = b'\0\1config.bin\0octet\0'
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    registry = root / 'state'
    device = registry / mac.hex()
    device.mkdir(parents=True)
    secret = device / 'passkey'
    pub = device / 'published'
    command = [Path(__file__).parent/'build/rtlpgd', 'controller0', mac.hex(':'),
               registry, root/'run', server[0]]
    for port in ('0', '69', '49268', '49269', '65536', '+1234', '1069x'):
        assert subprocess.run(command+[port], capture_output=True, timeout=2).returncode == 2
    for mode in (b'udp', b'static'):
        identity = mac if mode == b'udp' else bytes(6)
        (registry/'controller-id').write_bytes(mac)
        (device/'mode').write_bytes(mode)
        secret.write_bytes(key)
        pub.touch()
        query = packet(6, key) + target + bytes(8)
        offer = packet(7, bytes(32)) + target + revision + b'\x02\x01\x04\x2d\x01' + bytes(31)
        ack = packet(5, bytes(32))
        with running():
            exchange(client, packet(3, key), ack)
            silent(client, query, server)
            closed()
        with running('1069'):
            silent(client, query, server)
            exchange(client, packet(4, key), ack)
            exchange(client, query, offer)
            silent(moved, rrq, tftp)
            data.sendto(rrq, tftp)
            block, tid = data.recvfrom(1024)
            assert block == b'\0\3\0\1*' + bytes(511)
            (device/'next').touch()
            (device/'next').replace(pub)
            silent(data, b'\0\4\0\1', tid)
            closed()
            time.sleep(1)
            exchange(client, query, offer)
            exchange(moved, packet(4, key), ack)
            silent(client, rrq, tftp)
            closed()
            time.sleep(1)
            silent(client, query, server)
            exchange(moved, query, offer)
            secret.unlink()
            silent(moved, rrq, tftp)
            closed()
        secret.write_bytes(key)
        with running('1069') as proc:
            exchange(client, packet(3, key), ack)
            silent(data, query, server)
            for offset in (0, 6, 10, 11, 14, 46):
                bad = bytearray(query)
                bad[offset] ^= 1
                silent(client, bad, server)
            silent(client, query+b'x', server)
            silent(client, query[:-1], server)
            for bad in (query[:-8]+revision, query[:-8]+b'\xff'*8,
                        query[:52]+b'x'+query[53:], query[:-9]+b'x'+bytes(8)):
                silent(client, bad, server)
                closed()
                time.sleep(1)
            exchange(client, query, offer)
            assert 'checkins=1\n' in (root/'run'/mac.hex()).read_text()
            data.sendto(rrq, tftp)
            block, tid = data.recvfrom(1024)
            assert len(block) == 516
            data.sendto(b'\0\4\0\1', tid)
            assert data.recvfrom(1024) == (b'\0\3\0\2\0', tid)
            finish_with_queued_rrq(proc, tid, b'\0\4\0\2')
            time.sleep(1)
            exchange(client, query, offer)
            data.sendto(rrq, tftp)
            block, tid = data.recvfrom(1024)
            assert len(block) == 516
            finish_with_queued_rrq(proc, tid, b'\0\5\0\0cancel\0')
            time.sleep(1)
            exchange(client, query, offer)
            data.sendto(rrq, tftp)
            assert len(data.recv(1024)) == 516
    # Retransmitting the same query must not move either deadline.
    with running('1069'):
        exchange(client, packet(4, key), ack)
        exchange(client, query, offer)
        time.sleep(10)
        exchange(client, query, offer)
        time.sleep(6)
        closed()
        time.sleep(54)
        exchange(client, query, offer)
        time.sleep(6)
        closed()
        silent(client, query, server)
        assert 'state=offline\n' in (root/'run'/mac.hex()).read_text()
print('PASS opt-in, query filtering, revision offer, revocation and transfer')
