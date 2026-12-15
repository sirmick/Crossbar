"""Load native compiler output on two simulated switches and compare firmware saves."""
from pathlib import Path
import argparse
import sys
import subprocess
import tempfile
import time

HERE = Path(__file__).resolve().parent
KEEP = "KEEPLINK_KP_9000_9XHPML_V1_2"
SMALL = "SWGT024_V2_0_UNMANAGED"


def run(args, machine, board, size, boot):
    from console import Console, PROMPT
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        chip = d / 'flash'
        image = bytearray(boot.read_bytes())
        if len(image) != 0x80000 or image[0x3b000:0x3b004] != b'RTLB':
            raise ValueError('expected a 512 KiB compact boot image')
        image = image.ljust(size, b'\xff')
        if machine == KEEP:
            image[0x1fc000:0x1fc006] = bytes.fromhex('00e04c900912')
        source = d / 'config.om'
        binary = d / 'config.bin'
        source.write_text('set sys.hostname compiler-check\nset port.3.name Work bench\n'
                          'set vlan.37.members 1-3\nset vlan.37.tagged 1\n'
                          'set port.3.pvid 37\nset port.2.mtu 1500\n'
                          'set mgmt.ip 192.0.2.33\nset mgmt.gateway 192.0.2.1\n')
        def compile_config():
            subprocess.run([args.compiler, machine, source, binary], check=True)
            return binary.read_bytes()

        rc1 = compile_config()
        assert 8 < len(rc1) <= 4096
        image[0x7f000:0x80000] = rc1.ljust(4096, b'\xff')
        chip.write_bytes(image)
        c = Console(args.ovs / 'build/rtlsim', boot,
                    ['--flash', chip, '--board', args.ovs / 'boards' / board])

        def cmd(line):
            start = len(c.log)
            for b in (line + '\r').encode():
                c.p.stdin.write(bytes([b]))
                c.p.stdin.flush()
                time.sleep(.005)
            assert c.expect(PROMPT, 12), line
            reply = c.log[start:]
            assert b'\nok\n' in reply, line
            return reply

        try:
            assert c.expect(PROMPT, 45), 'boot'
            assert b'state.cfg.format ok\n' in cmd('get state.cfg.format')
            assert b'state.cfg.load.skipped 0\n' in cmd('get state.cfg.load.skipped')
            for line in source.read_text().splitlines():
                path, value = line[4:].split(' ', 1)
                assert (path + ' ' + value + '\n').encode() in cmd('get ' + path), path
            # Change a field so the test cannot pass by reading the input sector back.
            cmd('set sys.hostname firmware-check')
            cmd('apply')
            cmd('save')
            assert b'state.cfg.save done\n' in cmd('get state.cfg.save')
        finally:
            c.close()
        source.write_text(source.read_text().replace('compiler-check', 'firmware-check'))
        expected = compile_config()
        assert expected != rc1 and chip.read_bytes()[0x7f000:0x7f000+len(expected)] == expected, machine
        print(machine, 'PASS: loaded and saved matching RC1', len(expected), 'bytes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('keep_boot', type=Path)
    parser.add_argument('small_boot', type=Path)
    parser.add_argument('--compiler', type=Path, default=HERE / 'build/rtlpg-compile')
    parser.add_argument('--ovs', type=Path, default=HERE.parents[1] / 'ovs-rtlpg')
    parser.add_argument('--tests', type=Path, default=HERE.parents[1] / 'rtlpg-tests')
    args = parser.parse_args()
    sys.path.insert(0, str(args.tests / 'lib'))
    run(args, KEEP, 'keeplink_kp_9000_9xhpml_v1_2.json', 0x200000, args.keep_boot)
    run(args, SMALL, 'swgt024_v2_0_unmanaged.json', 0x80000, args.small_boot)
