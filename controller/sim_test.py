"""Run as root inside an isolated network namespace, with a compact KeepLink boot image."""
import os, subprocess, sys, time, tempfile
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
sys.path.insert(0,str(root/'rtlpg-tests/lib'))
from console import Console, PROMPT
sim=root/'ovs-rtlpg'
mac='00:e0:4c:90:09:12'
port='adopt0'

def cmd(line):
    pos=len(c.log)
    for b in (line+'\r').encode():
        c.p.stdin.write(bytes([b]))
        c.p.stdin.flush()
        time.sleep(.006)
    assert c.expect(PROMPT,8), c.log[-180:]
    answer=c.log[pos:].decode(errors='replace')
    print(answer,flush=True)
    return answer

def start():
    return subprocess.Popen([here/'build/rtlpgd',port,mac,d/'registry',d/'run'])

def wait_state(state):
    for _ in range(10):
        time.sleep(1)
        if 'status '+state+'\n' in cmd('get state.controller'):
            return
    raise AssertionError(state)

def stop(proc):
    proc.terminate()
    proc.wait(timeout=4)

with tempfile.TemporaryDirectory() as tmp:
    d=Path(tmp)
    img=Path(sys.argv[1]).resolve()
    flash=bytearray(img.read_bytes().ljust(0x200000,b'\xff'))
    flash[0x1fc000:0x1fc006]=bytes.fromhex(mac.replace(':',''))
    (d/'flash').write_bytes(flash)
    for args in (['tuntap','add','dev',port,'mode','tap'],['link','set',port,'address','02:00:00:00:00:25','up']):
        subprocess.run(['ip',*args],check=True)
    server=start()
    try:
        for first in (True,False):
            sock=d/('socket1' if first else 'socket2')
            c=Console(sim/'build/rtlsim',img,['--flash',d/'flash','--board',sim/'boards/keeplink_kp_9000_9xhpml_v1_2.json','--nic',sock,'--nic-port','1'])
            bridge=subprocess.Popen([sys.executable,root/'rtlpg-tests/net/tapbridge.py',sock,port])
            try:
                assert c.expect(PROMPT,45), c.log[-300:]
                if first:
                    wait_state('pending')
                    assert 'ok\n' in cmd('do controller.accept')
                    assert 'ok\n' in cmd('apply')
                    assert 'ok\n' in cmd('save')
                wait_state('online')
                assert 'err' in cmd('do controller.accept')
                assert 'passkey *' in cmd('get controller')
                assert 'state=online' in (d/'run'/mac.replace(':','')).read_text()
            finally:
                c.close()
                stop(bridge)
            if first:
                stop(server)
                server=start()
        print('PASS: saved binding survives both restarts')
    finally:
        stop(server)
