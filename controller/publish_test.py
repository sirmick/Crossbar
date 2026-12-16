"""Exercise the CLI and the separately linked daemon reader on the same files."""
import fcntl
import hashlib
import os
from pathlib import Path
import resource
import signal
import subprocess as sp
import sys
import tempfile

publisher, reader, *runner = sys.argv[1:]
mac = "02:AB:cd:00:00:01"
machine = "KEEPLINK_KP_9000_9XHPML_V1_2"
build = "v0.1.0-abcd-dirty"
key = b"abcdef0123456789" * 2
config = b"set sys.hostname test\n"
maximum = 2**64 - 1


def args(rev, board=machine, version=build, address=mac):
    return [*runner, publisher, root, address, board, version, str(rev)]


def check(command, ok=True, **options):
    result = sp.run(command, stdin=sp.DEVNULL, capture_output=True, timeout=10, **options)
    assert result.returncode == (0 if ok else 1), (command, result.stderr)
    assert key not in result.stderr + result.stdout
    return result.stdout


def expected(rev, board=machine, version=build):
    binary = root / "compiled"
    check(["build/rtlpg-compile", board, source, binary])
    data = binary.read_bytes()
    return (f"{board} {version} {rev} {len(data)}\n".encode()
            + hashlib.sha256(data).digest() + data)


def short_write():
    signal.signal(signal.SIGXFSZ, signal.SIG_IGN)
    resource.setrlimit(resource.RLIMIT_FSIZE, (16, 16))


os.umask(0o077)
with tempfile.TemporaryDirectory(dir="build") as tmp:
    root = Path(tmp)
    device = root / mac.lower().replace(":", "")
    device.mkdir()
    source = device / "config.om"
    path = device / "published"
    mode = device / "mode"
    credential = device / "passkey"
    controller = root / "controller-id"
    load = [*runner, reader, device]
    credential.write_bytes(key)
    mode.write_bytes(b"udp")
    source.write_bytes(config)
    check(load, False)
    check(args(1), False)
    controller.write_bytes(b"\x02abcde")
    lock = os.open(root, os.O_RDONLY)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX)
        check(args(1))
    finally:
        os.close(lock)
    original = path.read_bytes()
    assert path.stat().st_mode & 0o777 == 0o600 and key not in original
    assert hashlib.sha256(original[32:]).digest() == original[:32]
    assert check(load) == expected(1)

    for rev in ["", 0, 1, -1, "+2", "02", " 2", "2x", maximum + 1]:
        check(args(rev), False)
    for version in ["", "a b", "x" * 32, "x/y", "a\n", "é"]:
        check(args(2, version=version), False)
    for address in ["00:00:00:00:00:00", "01:ab:cd:00:00:01", mac + "a"]:
        check(args(2, address=address), False)
    check(args(2, board=machine.lower()), False)
    for marker in ["pending", "discovered"]:
        (device / marker).symlink_to("missing")
        check(args(2), False)
        (device / marker).unlink()
    for file, bad in [(mode, b"l2"), (mode, b"udp\n"), (controller, b"\x01abcde"),
                      (credential, key.upper()), (credential, key[:-1]),
                      (source, b"set port.1.pvid 999\n"), (source, b"\0RC1"),
                      (source, b"set controller.passkey " + key + b"\n")]:
        saved = file.read_bytes()
        file.write_bytes(bad)
        check(args(2), False)
        file.write_bytes(saved)
    for file in [root, device, mode, source, credential, controller, path]:
        permissions = file.stat().st_mode
        file.chmod(permissions | 0o040)
        check(args(2), False)
        if file == path:
            check(load, False)
        file.chmod(permissions)
    source.unlink()
    os.mkfifo(source)
    check(args(2), False)
    source.unlink()
    source.symlink_to("published")
    check(args(2), False)
    source.unlink()
    source.write_bytes(config)
    check(args(2), False, preexec_fn=short_write)
    assert path.read_bytes() == original

    for data in [original[:-1], original + b"x", b"x" * 5000] + [
            original[:i] + bytes([original[i] ^ 1]) + original[i+1:]
            for i in [0, 32, 36, 75, 76, 108, len(original)-1]]:
        path.write_bytes(data)
        check(load, False)
        check(args(2), False)
        assert path.read_bytes() == data
    # Even with a fresh checksum, reject zero revision, malformed target
    # padding, invalid RC1 magic and wrong inner length.
    for offset in [75, 107, 139, 141, 144]:
        damaged = bytearray(original)
        damaged[offset] ^= 1
        damaged[:32] = hashlib.sha256(damaged[32:]).digest()
        path.write_bytes(damaged)
        check(load, False)
    path.unlink()
    path.symlink_to("missing")
    check(load, False)
    check(args(2), False)
    path.unlink()
    path.write_bytes(original)
    (device / ".published.tmp").write_bytes(b"interrupted")
    with sp.Popen(load, stdin=sp.PIPE, stdout=sp.PIPE) as watch:
        snapshot = expected(1)
        assert watch.stdout.read(len(snapshot)) == snapshot
        source.write_bytes(b"set sys.hostname replacement\n")
        writers = [sp.Popen(args(2), stderr=sp.DEVNULL) for _ in range(6)]
        assert sorted(p.wait(timeout=10) for p in writers) == [0, 1, 1, 1, 1, 1]
        watch.communicate(b"x", timeout=10)
        assert watch.returncode == 0
    assert check(load) == expected(2)
    # Two atomic replacements with identical targets and RC1 bytes.
    with sp.Popen(load, stdin=sp.PIPE, stdout=sp.PIPE) as watch:
        snapshot = expected(2)
        assert watch.stdout.read(len(snapshot)) == snapshot
        check(args(3))
        check(args(4))
        watch.communicate(b"c", timeout=10)
        assert watch.returncode == 0
    assert check(load) == expected(4)
    credential.write_bytes(b"b" * 32)
    check(load, False)
    check(args(1), False)
    check(args(4), False)
    mode.write_bytes(b"static")
    controller.unlink()
    l2 = [*runner, publisher, "--l2", root, mac, machine, "v1-l2", "5"]
    check(l2, False)
    mode.write_bytes(b"l2")
    check(args(5), False)
    check(l2)
    check(l2, False)
    check(load, False)  # Routed reader cannot consume an Ethernet publication.
    mode.write_bytes(b"static")
    check(args(5), False)
    target = maximum, "SWGT024_V2_0_UNMANAGED", "a" * 31
    check(args(*target))
    assert check(load) == expected(*target)
    check(args(maximum), False)
print("Publisher, reader and SHA-256 tests passed")
