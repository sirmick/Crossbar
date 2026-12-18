"""Public changes shared by the isolated Apply simulations."""

# PHY 4 is front port 1 on SWGT024 and 5 on KeepLink. Leave both alone.
CHANGES = {
    "vlan.23.name": "Lab",
    "vlan.23.members": "2-3",
    "port.3.pvid": "23",
    "port.2.pvid": "23",
    "port.3.name": "Bench",
    "lag.1.mode": "static",
    "lag.1.members": "2-3",
}
DECLARATIONS = ["set " + path + " " + value for path, value in CHANGES.items()]


# Fill the other 62 slots alongside VLANs 1 and 23. The public RC1 is
# exactly four 512-byte blocks on both boards, including a short sixth name.
DENSE = {}
for vid in range(2, 65):
    if vid != 23:
        DENSE[f"vlan.{vid}.name"] = f"Lab{vid:012d}"
        DENSE[f"vlan.{vid}.members"] = "2-3"
        DENSE[f"vlan.{vid}.tagged"] = "2-3"
for port in (1, 2, 4, 5, 6):
    DENSE[f"port.{port}.name"] = f"P{port:030d}" if port != 6 else "Z"


def factory_offset(image):
    # The managed resource build moves the read-only defaults to the tail.
    return 0x39dfc if "-s-managed-" in image.name or "-rx-managed-probe-" in image.name else 0x39000


def check_fields(field, dense=False):
    expected_fields = CHANGES.copy()
    if dense:
        for path in ("vlan.2.name", "vlan.64.name", "vlan.64.tagged", "port.6.name"):
            expected_fields[path] = DENSE[path]
    for path, expected in expected_fields.items():
        if field(path) != expected:
            raise AssertionError("wrong managed setting " + path)
