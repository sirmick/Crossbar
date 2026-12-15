"""Generate read-only descriptors in RC1 traversal order. Never emit secrets."""
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
from rtlpg_client import Board, Schema, CPU, CONFIG_LEN

machines = ["KEEPLINK_KP_9000_9XHPML_V1_2", "SWGT024_V2_0_UNMANAGED"]


def array(values):
    return "{" + ", ".join(map(str, values)) + "}"


def generate(s, number):
    b = s.board
    rows = []
    max_size = 0
    for o in s.objs:
        fields = [f for f in o.cfields if f.typ.code != "SECRET"]
        if not fields or o.pattern.split(".")[0] == "controller":
            continue
        name = o.regname.replace(".", "_")
        ident = name.upper()
        keyed = "KEY" in s.kinds(o)
        if keyed:
            if name != "vlan" or [k for k, _ in o.entries] != [1]:
                raise ValueError("review keyed table handling")
            _, capacity, key, _ = o.levels[0]
            if not number:
                print(f"enum {{ VLAN_LIMIT={capacity}, VID_MIN={key.lo}, VID_MAX={key.hi} }};")
        if not number:
            print(f"enum {{ OBJ_{ident}={o.id} }};")
        defaults = bytearray()
        descriptors = []
        for f in fields:
            t = f.typ
            offset = len(defaults)
            defaults.extend(s.default(o, f))
            if not number:
                print(f"enum {{ {ident}_{f.cname.upper()}={offset} }};")
                if t.code == "ENUM":
                    for i, word in enumerate(t.words):
                        print(f"enum {{ E_{ident}_{f.cname.upper()}_{word.upper()}={i} }};")
            words = json.dumps(" ".join(t.words or []))
            descriptors.append(array([json.dumps(f.name), f.id, offset, t.size,
                                      "T_" + t.code, t.arg, t.lo or 0, t.hi or 0, words]))
        if len(fields) > 32:
            raise ValueError("field mask too small")
        max_size = max(max_size, len(defaults))
        if not number:
            print(f"static const struct field {name}_fields[] = {{")
            for d in descriptors:
                print(f"  {d},")
            print("};")
        default = f"{name}_default_{number}"
        print(f"static const uint8_t {default}[] = {array(defaults)};")
        if keyed:
            initial = b"".join(s.default(o, f, o.entries[0][1]) for f in fields)
            print(f"static const uint8_t vlan_initial_{number}[] = {array(initial)};")
        for ix in ([(1,)] if keyed else s.instances(o)):
            path = s.path(o, ix, fields[0]).rsplit(".", 1)[0]
            lp = s.lport(o, ix)
            mask = sum(1 << i for i, f in enumerate(fields) if b.when(f.when, lp))
            rows.append(array([json.dumps("vlan" if keyed else path), o.id,
                               0 if keyed else s.rec_ix(o, ix), lp, mask, len(fields),
                               name + "_fields", default, len(defaults)]))
    print(f"static const struct instance instances_{number}[] = {{")
    for row in rows:
        print(f"  {row},")
    print("};")
    ports = [255] + [b.log_of(n) if n in b.fronts() else 255 for n in range(1, 10)]
    return array([json.dumps(b.name), array(ports), array(b.sfp),
                  sum(1 << p for p in b.ten_g), f"vlan_initial_{number}",
                  f"instances_{number}", len(rows)]), max_size, len(rows)


print(f"enum {{ CPU_PORT={CPU}, IMAGE_SIZE={CONFIG_LEN} }};")
boards = [generate(Schema(board=Board(m)), i) for i, m in enumerate(machines)]
print(f"enum {{ ROW_SIZE={max(b[1] for b in boards)}, ROW_COUNT={max(b[2] for b in boards)} }};")
print("static const struct board boards[] = {")
for descriptor, _, _ in boards:
    print(f"  {descriptor},")
print("};")
