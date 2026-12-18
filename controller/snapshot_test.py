"""Offline end-to-end first snapshot test. Run in a fresh network namespace."""
import argparse
import os
from pathlib import Path
import secrets
import subprocess
import tempfile

from routed_test import CLIENT, CTRL_MAC, GW, HERE, MAC, boot, check, daemon, ip, network, state


def saved(cmd):
    # Strip console framing only. Never print a captured command or configuration.
    answer = cmd('get -s')
    _, echo, body = answer.partition(b'get -s\n')
    check(echo and body.endswith(b'ok\n\n> '), 'unexpected saved reply framing')
    return body[:-3]


def web_export(password, d, schema=None):
    # The terminal input and cookies stay in this private fixture.
    jar = d / 'cookies'
    curl = ['curl', '-q', '--noproxy', '*', '-sS', '--max-time', '10']
    result = subprocess.run([*curl, '-c', jar,
                             '-o', '/dev/null', '-w', '%{redirect_url}',
                             '--data-binary', '@-', 'http://' + CLIENT + '/login'],
                            input=b'pwd=' + password, capture_output=True)
    check(result.returncode == 0 and result.stdout.endswith(b'/index.html'),
          'nondefault web login failed')
    if schema is not None:
        result = subprocess.run([*curl, '-f', '-b', jar, '-D', str(d / 'headers'),
                                 'http://' + CLIENT + '/schema.bin'], capture_output=True)
        headers = (d / 'headers').read_bytes().lower()
        check(result.returncode == 0 and b'application/octet-stream' in headers and
              b'content-encoding:' not in headers and result.stdout == schema,
              'web schema differs from firmware resource')
        print('PASS authenticated schema.bin byte comparison', flush=True)
    result = subprocess.run([*curl, '-f', '-b', jar, 'http://' + CLIENT + '/config'],
                            capture_output=True)
    check(result.returncode == 0, 'configuration download failed')
    return result.stdout.replace(b'\r\n', b'\n')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('image', type=Path)
    parser.add_argument('--ovs', type=Path, default=Path('/home/mick/src/ovs-rtlpg'))
    parser.add_argument('--tests', type=Path, default=Path('/home/mick/src/rtlpg-tests'))
    args = parser.parse_args()
    os.umask(0o077)
    with network(), tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        ip('tuntap', 'add', 'dev', 'tap0', 'mode', 'tap')
        ip('link', 'set', 'tap0', 'address', CTRL_MAC.hex(':'), 'up')
        ip('addr', 'add', GW + '/24', 'dev', 'tap0')
        registry = d / 'registry'
        device = registry / MAC.hex()
        config = device / 'config.om'
        password = secrets.token_hex(8).encode()

        def ingest(data, expect):
            r = subprocess.run([HERE / 'build/rtlpg-import', registry, MAC.hex(':')],
                               input=data, capture_output=True, timeout=5)
            check(r.returncode == expect, 'unexpected importer exit code')
            check(password not in r.stderr + r.stdout and key not in r.stderr + r.stdout,
                  'credential in importer diagnostic')

        with daemon(d, [], True), boot(d, args, 0) as cmd:
            state(cmd, 'pending')
            cmd('do controller.accept')
            cmd('apply')
            state(cmd, 'online')
            cmd('set sys.hostname lab-switch')
            cmd('set port.3.name Work bench')
            cmd('set web.password ' + password.decode())
            cmd('apply')
            cmd('save')
            key = (device / 'passkey').read_bytes()
            export = saved(cmd)
            check(password not in export and key not in export and b'controller.' not in export
                  and b'web.password' not in export, 'protected fields exported')
            ingest(b'ok\n', 1)
            check(not config.exists(), 'empty import created a snapshot')
            schema = args.image.parent / 'om/schema.bin'
            download = web_export(password, d, schema.read_bytes() if '-s-managed-' in args.image.name else None)
            check(download == export, 'web and serial exports differ')
            ingest(download, 0)
            check(config.stat().st_mode & 0o777 == 0o600, 'wrong snapshot mode')
            lines = config.read_bytes().splitlines()
            check(b'set sys.hostname lab-switch' in lines and b'set port.3.name Work bench' in lines,
                  'public settings missing')
            check(saved(cmd) == export, 'import changed saved settings')
            edit = b'set sys.hostname operator-edit\n'
            config.write_bytes(edit)
            ingest(export, 1)
            check(config.read_bytes() == edit, 'edit overwritten')
            print('PASS redaction, blank refusal, import, no replacement', flush=True)
            cmd('do controller.release')
            cmd('load default')
            check(b'\nport.3.name \nok\n' in cmd('get -c port.3.name'),
                  'default did not clear candidate port name')
            for line in lines:
                cmd(line.decode('ascii'))
            check(b'\nport.3.name Work bench\nok\n' in cmd('get -c port.3.name'),
                  'replay did not restore candidate port name')
            cmd('set sys.hostname reapplied')
            cmd('apply')
            cmd('save')
            state(cmd, 'online')
            check(web_export(password, d) == saved(cmd), 'replayed export mismatch')

        with daemon(d, [], True), boot(d, args, 1) as cmd:
            state(cmd, 'online')
            check(b'sys.hostname reapplied\n' in cmd('get sys.hostname'), 'hostname lost')
            check(b'port.3.name Work bench\n' in cmd('get port.3.name'), 'port name lost')
            check(b'state.cfg.load.skipped 0\n' in cmd('get state.cfg'), 'skipped settings')
            check((device / 'passkey').read_bytes() == key, 'binding changed')
            check(web_export(password, d) == saved(cmd), 'replayed export mismatch')
        check(config.read_bytes() == edit, 'daemon restart replaced operator edit')
        print('PASS ownership, nondefault web login, replay and reboot')


if __name__ == '__main__':
    main()
