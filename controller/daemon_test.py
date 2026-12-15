"""Run under sudo unshare --net. Only touches the test veth pair."""
import socket
import subprocess
import tempfile
from pathlib import Path

def ip(*args):
    subprocess.run(['ip', *args], check=True)

ip('link','add','controller0','type','veth','peer','name','switch0')
server=bytes.fromhex('020000000011')
client=bytes.fromhex('020000000022')
for name, mac in [('controller0',server), ('switch0',client)]:
    ip('link','set',name,'address',mac.hex(':'),'up')
sock=socket.socket(socket.AF_PACKET,socket.SOCK_RAW,socket.htons(0x88b5))
sock.bind(('switch0',0))
sock.settimeout(.35)
def packet(kind,key=bytes(32),source=client):
    dest=server if kind!=1 else bytes([255])*6
    return dest+source+bytes.fromhex('88b5')+b'RTLC'+bytes([1,kind,0,42])+key+bytes(6)
def ignore(data):
    sock.send(data)
    try:
        sock.recv(1514)
    except TimeoutError:
        return
    raise AssertionError('unexpected response')

with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    def start():
        proc=subprocess.Popen([Path(__file__).parent/'build/rtlpgd','controller0',
                               client.hex(':'),d/'state',d/'run'],stdout=subprocess.PIPE)
        assert proc.stdout.readline().startswith(b'listening')
        return proc
    proc=start()
    try:
        ignore(packet(1,source=bytes.fromhex('020000000033')))
        ignore(packet(1)[:18])
        ignore(packet(1)+bytes(1))
        ignore(packet(3))
        sock.send(packet(1))
        offer=sock.recv(1514)
        assert offer[19]==2 and offer[:6]==client
        key=offer[22:54]
        assert key!=bytes(32)
        proc.terminate()
        proc.wait()
        proc=start()
        ignore(packet(4,key))
        ignore(packet(3,bytes(32)))
        sock.send(packet(3,key))
        assert sock.recv(1514)[19]==5
        assert (d/'state'/client.hex()/'passkey').read_bytes()==key
        assert (d/'state'/client.hex()/'mode').read_bytes()==b'l2'
        proc.terminate()
        proc.wait()
        proc=start()
        ignore(packet(1))
        sock.send(packet(4,key))
        assert sock.recv(1514)[19]==5
        print('PASS: filtering, ownership, persistence and heartbeat')
    finally:
        proc.terminate()
        proc.wait()
