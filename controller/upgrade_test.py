"""Check a staged compact upgrade with an existing M1 binding and unmarked registry."""
import argparse
import os
import tempfile
from pathlib import Path
from routed_test import MAC, boot, check, daemon, ip, network, state

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path, help='M1 KeepLink compact boot image')
    parser.add_argument('application', type=Path, help='M2 plain compact application')
    parser.add_argument('--ovs', type=Path, default=Path('/home/mick/src/ovs-rtlpg'))
    parser.add_argument('--tests', type=Path, default=Path('/home/mick/src/rtlpg-tests'))
    args = parser.parse_args()
    blob = args.application.read_bytes()
    check(len(blob) == 0x3a000 and blob[:3] == b'\x00\x40\x02', 'expected plain compact application')
    os.umask(0o077)
    with network(), tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        ip('tuntap', 'add', 'dev', 'tap0', 'mode', 'tap')
        ip('link', 'set', 'tap0', 'address', '02:00:00:00:00:25', 'up')
        with daemon(d, [], True), boot(d, args, 0) as cmd:
            state(cmd, 'pending')
            check(b'controller.address ' not in cmd('get controller'), 'expected M1 schema')
            cmd('do controller.accept')
            cmd('apply')
            cmd('save')
            state(cmd, 'online')
        device = d / 'registry' / MAC.hex()
        (device / 'mode').unlink()  # legacy M1 had no mode marker
        key = (device / 'passkey').read_bytes()
        with (d / 'flash').open('r+b') as f:
            f.seek(0x7f000)
            sector = f.read(4096)
            f.seek(0x40000)
            f.write(blob)
        with daemon(d, [], True), boot(d, args, 1) as cmd:
            state(cmd, 'online')
            check(b'controller.address 0.0.0.0' in cmd('get controller'), 'missing M2 Ethernet binding')
            check(b'state.cfg.load.skipped 0' in cmd('get state.cfg'), 'skipped config records')
            check((device / 'passkey').read_bytes() == key, 'credential rotated')
            for query in ('get -s', 'get -d'):
                export = cmd(query)
                check(b'ok\n' in export and b'err ' not in export, query + ' failed')
                check(b'controller.' not in export and key not in export, 'exported binding')
        chip = (d / 'flash').read_bytes()
        check(chip[0x7f000:0x80000] == sector, 'saved config changed')
        check(chip[0x4000:0x3a000] == blob[0x4000:] and chip[0x3c000:0x3fffe] == blob[2:0x4000], 'wrong image')
        print('PASS M1 to M2 upgrade, preserved config and original enrollment')

if __name__ == '__main__':
    main()
