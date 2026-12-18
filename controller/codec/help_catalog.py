"""Package generated switch metadata for static controller UI delivery."""
import gzip
import hashlib
import json
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from rtlpg_client import Board


def package(source, root):
    doc = json.loads(source.read_text())
    machine, build = doc["machine"], doc["build"]
    for key in (machine, build):
        if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.+-]{0,30}", key):
            raise ValueError("invalid machine or build key")
    blob = source.with_name("schema.bin").read_bytes()
    if (doc["format"] != "OMS1" or not blob.startswith(b"OMS1") or
            hashlib.sha256(blob).hexdigest() != doc["sha256"]):
        raise ValueError("sidecar does not match the generated schema")
    board = Board(machine)
    doc["ports"] = {front: dict(sfp=board.when(2, board.log_of(front)),
                                ten_g=board.when(3, board.log_of(front)))
                    for front in board.fronts()}
    path = root / machine / (build + ".json.gz")
    path.parent.mkdir(parents=True, exist_ok=True)
    data = json.dumps(doc, separators=(",", ":")).encode()
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as f:
        f.write(gzip.compress(data, compresslevel=9, mtime=0))
    tmp = Path(f.name)
    try:
        tmp.chmod(0o644)
        tmp.replace(path)
    finally:
        tmp.unlink(missing_ok=True)
    print(path, path.stat().st_size, "bytes")


if __name__ == "__main__":
    if len(sys.argv) < 3:
        sys.exit("usage: help_catalog.py OUT SCHEMA-HELP.JSON... (build RX=managed first)")
    for source in sys.argv[2:]:
        package(Path(source), Path(sys.argv[1]))
