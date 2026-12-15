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


def ip(*args):
    subprocess.run(['ip', *args], check=True)


def setup():
    # Keep the client sockets in a second namespace to exercise SO_BINDTODEVICE.
    with open('/proc/self/ns/net', 'rb') as original:
        ip('link', 'add', 'controller0', 'type', 'veth', 'peer', 'name', 'switch0')
        ip('addr', 'add', server[0] + '/24', 'dev', 'controller0')
        ip('link', 'set', 'controller0', 'up')
        os.unshare(os.CLONE_NEWNET)
        with open('/proc/self/ns/net', 'rb') as client:
            os.setns(original.fileno())
            # Move the peer by inheriting the destination namespace descriptor.
            subprocess.run(['ip', 'link', 'set', 'switch0', 'netns',
                            f'/proc/self/fd/{client.fileno()}'],
                           pass_fds=(client.fileno(),), check=True)
            os.setns(client.fileno())
        ip('addr', 'add', '192.0.2.2/24', 'dev', 'switch0')
        ip('link', 'set', 'switch0', 'up')
        sockets = []
        for port in (49269, 49270):
            sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            sock.bind(('192.0.2.2', port))
            sock.settimeout(.25)
            sockets.append(sock)
        os.setns(original.fileno())
        return sockets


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


client, wrong_port = setup()
with tempfile.TemporaryDirectory() as temp:
    root = Path(temp)
    registry = root / 'state'
    device = registry / mac.hex()
    command = [daemon, 'controller0', mac.hex(':'), registry, root / 'run']
    for invalid in ('0.0.0.0', '224.0.0.1', '192.0.2.2', '255.255.255.255'):
        rejected(invalid)
    discover = packet(1)
    with running():
        ignore(discover, client)
        assert not (registry / 'controller-id').exists()
    with running(server[0]):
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
    with running(server[0]):
        ignore(discover, client)
        ignore(packet(3, key), client)
        ignore(packet(4, key), client)
        assert exchange(register) == ack
        time.sleep(1.05)
        assert exchange(packet(4, key, identity)) == ack
        assert (device / 'passkey').read_bytes() == key

    # Retire the discovered entry before explicit provisioning.
    device.rename(root / 'retired')
    device.mkdir(mode=0o700)
    secret = device / 'passkey'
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
        ignore(packet(3, key, b'x'*6), client)
        assert exchange(packet(3, key)) == packet(5)
    with running(server[0]):
        assert exchange(packet(4, key)) == packet(5)
    (registry / 'controller-id').write_bytes(zero)
    rejected(server[0])
    print('PASS UDP discovery, filtering, persistence, retries and static provisioning')
