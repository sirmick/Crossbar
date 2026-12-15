"""Run with sudo unshare --net python3 controller/udp_test.py (Python 3.12+)."""
from contextlib import contextmanager
import os
from pathlib import Path
import re
import secrets
import socket
import subprocess
import tempfile
import time

daemon = Path(__file__).parent / 'build/rtlpgd'
mac = bytes.fromhex('020000000022')
server = ('192.0.2.1', 49268)
zero = bytes(6)
nic = bytes.fromhex('020000000011')


def ip(*args):
    subprocess.run(['ip', *args], check=True)


def setup():
    # Keep the client sockets in a second namespace to exercise SO_BINDTODEVICE.
    with open('/proc/self/ns/net', 'rb') as original:
        ip('link', 'add', 'controller0', 'type', 'veth', 'peer', 'name', 'switch0')
        ip('addr', 'add', server[0] + '/24', 'dev', 'controller0')
        ip('link', 'set', 'controller0', 'address', nic.hex(':'), 'up')
        os.unshare(os.CLONE_NEWNET)
        with open('/proc/self/ns/net', 'rb') as client:
            os.setns(original.fileno())
            # Move the peer by inheriting the destination namespace descriptor.
            subprocess.run(['ip', 'link', 'set', 'switch0', 'netns',
                            f'/proc/self/fd/{client.fileno()}'],
                           pass_fds=(client.fileno(),), check=True)
            os.setns(client.fileno())
        ip('addr', 'add', '192.0.2.2/24', 'dev', 'switch0')
        ip('link', 'set', 'switch0', 'address', mac.hex(':'), 'up')
        sockets = []
        for port in (49269, 49270):
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind(('192.0.2.2', port))
            sock.settimeout(.25)
            sockets.append(sock)
        raw = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(0x88b5))
        raw.bind(('switch0', 0))
        raw.settimeout(.25)
        os.setns(original.fileno())
        return *sockets, raw


def other_ingress():
    # Reach the same listener address via a different controller interface.
    # A separate client namespace avoids changing the original client's route.
    with open('/proc/self/ns/net', 'rb') as original:
        ip('link', 'add', 'other0', 'type', 'veth', 'peer', 'name', 'other1')
        ip('addr', 'add', '198.51.100.1/24', 'dev', 'other0')
        ip('link', 'set', 'other0', 'up')
        os.unshare(os.CLONE_NEWNET)
        with open('/proc/self/ns/net', 'rb') as client_ns:
            os.setns(original.fileno())
            subprocess.run(['ip', 'link', 'set', 'other1', 'netns',
                            f'/proc/self/fd/{client_ns.fileno()}'],
                           pass_fds=(client_ns.fileno(),), check=True)
            os.setns(client_ns.fileno())
        ip('addr', 'add', '198.51.100.2/24', 'dev', 'other1')
        ip('link', 'set', 'other1', 'up')
        ip('route', 'add', server[0] + '/32', 'via', '198.51.100.1')
        sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        sock.bind(('198.51.100.2', 49269))
        sock.settimeout(.5)
        os.setns(original.fileno())
        return sock


def packet(kind, key=bytes(32), identity=zero):
    return mac + b'RTLC' + bytes([1, kind, 0xab, 0xcd]) + key + identity


def ignore(data, sock):
    sock.sendto(data, server)
    try:
        sock.recvfrom(1024)
    except TimeoutError:
        return
    raise AssertionError('unexpected UDP reply')


def exchange(request):
    client.sendto(request, server)
    data, source = client.recvfrom(1024)
    assert source == server and len(data) == 52
    return data


@contextmanager
def running(*args):
    with subprocess.Popen(command + list(args), stdout=subprocess.PIPE) as proc:
        try:
            assert proc.stdout.readline().startswith(b'listening')
            yield
        finally:
            proc.terminate()


def rejected(address):
    result = subprocess.run(command + [address], capture_output=True, timeout=2)
    assert result.returncode in (1, 2)


def ethernet(kind, key, expect=False):
    raw.send(nic + mac + bytes.fromhex('88b5') + packet(kind, key)[6:])
    try:
        reply = raw.recv(1514)
    except TimeoutError:
        assert not expect
        return
    assert expect and reply == mac + nic + bytes.fromhex('88b5') + packet(5)[6:]


client, wrong_port, raw = setup()
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    registry = root / 'state'
    device = registry / mac.hex()
    mode = device / 'mode'
    secret = device / 'passkey'
    pending = device / 'pending'
    command = [daemon, 'controller0', mac.hex(':'), registry, root / 'run']
    for invalid in ('0.0.0.0', '224.0.0.1', '192.0.2.2', '255.255.255.255'):
        rejected(invalid)
    discover = packet(1)
    with running():
        ignore(discover, client)
        assert not (registry / 'controller-id').exists()
    with running(server[0]):
        with other_ingress() as other:
            ignore(discover, other)
        assert not pending.exists(), 'discovery accepted on wrong interface'
        ignore(discover, wrong_port)
        for bad in (discover[:-1], discover+b'x', packet(2), packet(5),
                    packet(1, b'a'*32), packet(1, identity=mac),
                    zero+discover[6:], discover.replace(b'RTLC', b'RTLD'),
                    discover[:10]+b'\x02'+discover[11:]):
            ignore(bad, client)
        assert not (device / 'pending').exists()
        offer = exchange(discover)
        key, identity = offer[14:46], offer[46:]
        assert offer == packet(2, key, identity)
        assert re.fullmatch(b'[0-9a-f]{32}', key) and identity[0] & 3 == 2
        assert (registry / 'controller-id').read_bytes() == identity
    with running(server[0]):
        assert exchange(discover) == offer
        time.sleep(1.05)
        for bad in (packet(4, key, identity), packet(3, key),
                    packet(3, key, b'x'*6), packet(3, bytes(32), identity)):
            ignore(bad, client)
        assert not (device / 'passkey').exists()
        register = packet(3, key, identity)
        ack = packet(5, identity=identity)
        assert exchange(register) == ack
    assert mode.read_bytes() == b'udp'
    assert mode.stat().st_mode & 0o777 == 0o600
    with running(server[0]):
        ethernet(3, key)
        ethernet(4, key)
        ignore(discover, client)
        ignore(packet(3, key), client)
        ignore(packet(4, key), client)
        assert exchange(register) == ack
        time.sleep(1.05)
        assert exchange(packet(4, key, identity)) == ack
        assert (device / 'passkey').read_bytes() == key

    # Reconstruct the crash window after the mode write, before promotion.
    secret.rename(pending)
    with running(server[0]):
        ignore(discover, client)
        ethernet(3, key)
        ignore(packet(4, key, identity), client)
        assert exchange(register) == ack
    assert secret.read_bytes() == key and not pending.exists()
    (registry / 'controller-id').unlink()
    rejected(server[0])
    (registry / 'controller-id').write_bytes(identity)
    (registry / 'controller-id').chmod(0o600)

    # Retire the discovered entry before explicit provisioning.
    device.rename(root / 'retired')
    device.mkdir(mode=0o700)
    mode.write_bytes(b'static')
    mode.chmod(0o600)
    rejected(server[0])
    secret.write_bytes(b'Z'*32)
    secret.chmod(0o600)
    rejected(server[0])
    key = secrets.token_hex(16).encode()
    secret.write_bytes(key+b'\n')
    rejected(server[0])
    secret.write_bytes(key)
    secret.chmod(0o644)
    rejected(server[0])
    secret.chmod(0o600)
    with running(server[0]):
        ignore(discover, client)
        ethernet(3, key)
        ethernet(4, key)
        ignore(packet(3, key, identity), client)
        ignore(packet(4, key, identity), client)
        ignore(packet(3, key, b'x'*6), client)
        assert exchange(packet(3, key)) == packet(5)
    with running(server[0]):
        assert exchange(packet(4, key)) == packet(5)
    mode.chmod(0o644)
    rejected(server[0])
    mode.chmod(0o600)
    for bad in (b'', b'UDP', b'udp\0', b'static\n', b'l2\n'):
        mode.write_bytes(bad)
        rejected(server[0])
    mode.write_bytes(b'static')
    pending.write_bytes(key)
    pending.chmod(0o600)
    rejected(server[0])
    secret.unlink()
    rejected(server[0])  # static with pending
    mode.write_bytes(b'l2')
    with running(server[0]):
        ignore(packet(3, key, identity), client)
        ethernet(3, key, expect=True)
    assert secret.read_bytes() == key
    for legacy in (False, True):
        if legacy:
            mode.unlink()
        with running(server[0]):
            for kind in (3, 4):
                ignore(packet(kind, key), client)
                ignore(packet(kind, key, identity), client)
            ethernet(4, key, expect=True)
    obsolete = device / 'discovered'
    obsolete.write_bytes(b'1')
    obsolete.chmod(0o600)
    rejected(server[0])
    obsolete.unlink()
    (registry / 'controller-id').write_bytes(zero)
    rejected(server[0])
    print('PASS UDP discovery, filtering, persistence, retries and static provisioning')
