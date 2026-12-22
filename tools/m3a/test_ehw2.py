#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fake-proxy test of ehw2.py. Run: python3 -I tools/m3a/test_ehw2.py   (no device, no m1n1 checkout).
Asserts: no write-type call is ever made (any other proxy attribute raises), the exception guard is set before the first read and
restored at exit, gated blocks are not read, a mismatching ADT address is skipped, faults are detected per read, SART entries are
intersected with the RAM list, dry-run makes no proxy call, and the source never imports m1n1.setup or touches NVRAM."""
import ast
import contextlib
import importlib.util
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("ehw2", os.path.join(HERE, "ehw2.py"))
e2 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(e2)

FAILED = []


def check(c, m):
    print(("ok   " if c else "FAIL ") + m)
    if not c:
        FAILED.append(m)


class FakeProxy:
    """Only read32, read64, set_exc_guard, get_exc_count exist. Anything else (every write method included) raises."""

    def __init__(self, mem, fault_at=(), marker_at=()):
        self.mem, self.fault_at, self.marker_at, self.log, self.exc = mem, set(fault_at), set(marker_at), [], 0

    def __getattr__(self, name):
        raise AssertionError("forbidden proxy call: " + name)

    def set_exc_guard(self, mode):
        self.log.append(("guard", mode))

    def get_exc_count(self):                 # like proxy.c:91-94: returns the count and RESETS it
        c, self.exc = self.exc, 0
        return c

    def read32(self, a):
        self.log.append(("r", a))
        if a in self.fault_at:
            self.exc += 1
            return 0xacce5515abad1dea
        if a in self.marker_at:
            return 0xacce5515abad1dea        # marker without a count (must still be rejected)
        return self.mem.get(a, 0)

    read64 = read32


class Node:
    def __init__(self, path, regs, props=None):
        self._path, self._regs = path, regs
        self._properties = dict(props or {})
        self._properties["reg"] = regs

    def get_reg(self, i):
        return self._regs[i]


class FakeAdt:
    def __init__(self, nodes):
        self.nodes = {n._path: n for n in nodes}

    def __getitem__(self, p):
        return self.nodes[p]

    def walk_tree(self):
        return iter(self.nodes.values())


def make(ans2_active=True, ans_addr=0x277400000, fault=(), marker=(), apcie_st=True):
    mem = {}
    ps = lambda v: v
    mem[e2.PMGR0 + 0x3f0] = 0xff if ans2_active else 0x00      # ACTUAL = 0xf / 0
    mem[e2.PMGR0 + 0x10018] = 0xff                              # disp0_cpu0 active
    mem[e2.PMGR0 + 0x418] = 0xff if apcie_st else 0x00          # apcie_st
    mem[0x277400000 + 0x44] = 0x10                              # ANS CPU running
    mem[0x27bcc0000 + 0x1300] = 0xde71ce55
    sart = 0x27bc50000
    mem[sart + 0] = (0xff << 24) | 0x10                         # entry 0: 16 pages
    mem[sart + 0x40] = 0x802100000 >> 12                        # inside guest RAM
    mem[sart + 4] = (0xff << 24) | 0x4
    mem[sart + 0x44] = 0x9e0000000 >> 12                        # outside guest RAM
    nodes = [
        Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)]),
        Node("/arm-io/ans", [(ans_addr, 0x4000), (0, 0), (0, 0), (0x27bcc0000, 0x40000)]),
        Node("/arm-io/sart-ans", [(0x27bc50000, 0x10000)]),
        Node("/arm-io/dcp", [(0x231c00000, 0x4000)]),
        Node("/arm-io/smc", [(0x23e400000, 0x4000)]),
        Node("/chosen", [], {"unique-chip-id": b"SECRET-SERIAL", "mac-address": b"\x01\x02"}),
    ]
    return FakeProxy(mem, fault, marker), FakeAdt(nodes)


def go(p, adt, ram=((0x802078000, 0x9df45c000),), **kw):
    out = []
    lines = e2.run(p, adt, "SKIPSILENT", "OFF", list(ram), None, **kw)
    out.extend(lines)
    return "\n".join(out)


# 1. normal run: no forbidden call, guard order, restore
p, adt = make()
txt = go(p, adt)
check(p.log[0] == ("guard", "SKIPSILENT"), "guard set before the first read")
first_read = next(i for i, x in enumerate(p.log) if x[0] == "r")
check(first_read > 0, "first read comes after the guard")
check(p.log[-1] == ("guard", "OFF"), "guard restored to OFF at exit")
check("ANS ASC @0x277400000" in txt and "running" in txt, "ANS ASC read and decoded as running")
check("FIRMWARE UP" in txt, "ANS boot status decoded")
check("OVERLAPS guest RAM" in txt and "outside guest RAM" in txt, "SART entries intersected with the RAM list")
check("SECRET-SERIAL" not in txt and "unique-chip-id[" in txt, "/chosen listed by property name and length only")
check("SKIP SMC ASC" in txt, "SMC skipped: no known power domain")

# 2. gated block is not read
p, adt = make(ans2_active=False)
txt = go(p, adt)
reads = [x[1] for x in p.log if x[0] == "r"]
check(not any(0x277400000 <= a < 0x277400000 + 0x10000 for a in reads), "gated ANS ASC not read")
check(not any(0x27bc50000 <= a < 0x27bc60000 for a in reads), "gated SART not read")
check(not any(0x27bcc0000 <= a < 0x27bcc0000 + 0x40000 for a in reads), "gated ANS NVMe not read")
check("SKIP ANS ASC" in txt and "not ACTIVE" in txt, "skip reason printed")

# 2b. ATC PHY words: ADT atc-phy<N> reg[0] is the USB2 PHY block (M1 device tree, ioreg 2026-12-22): only with phy=True, all gates ACTIVE
def phy_case(off=(), reg0=(0x382a90000, 0x502a90000), **kw):
    p, adt = make()
    for c in (0, 1):
        adt.nodes["/arm-io/atc-phy%d" % c] = Node("/arm-io/atc-phy%d" % c, [(reg0[c], 0x4000), (0x382800000 + c * 0x180000000, 0x4000)])
        for nm in ("atc%d_common" % c, "atc%d_usb" % c, "atc%d_usb_aon" % c):
            k, o = e2.PS[nm]
            p.mem[(e2.PMGR1 if k else e2.PMGR0) + o] = 0 if nm in off else 0xff
    t = go(p, adt, **kw)
    return [x[1] for x in p.log if x[0] == "r" and any(b <= x[1] < b + 0x4000 for b in (0x382a90000, 0x502a90000))], t


r_, t_ = phy_case()
check(not r_, "default run: zero reads in the USB2 PHY blocks, gates ACTIVE and ADT matching")
check("PHY: not read (needs --phy and Marco's yes)" in t_, "default run says why the PHY is not read")
r_, t_ = phy_case(phy=True)
check(r_ == [b + o for b in (0x382a90000, 0x502a90000) for o in (0, 4, 8, 0x1c)], "phy=True: the four words of both ports")
for nm in ("atc0_common", "atc0_usb", "atc0_usb_aon"):
    r_, t_ = phy_case(off=(nm,), phy=True)
    check(not any(a < 0x500000000 for a in r_) and "SKIP ATC PHY 0" in t_, "ATC PHY 0 not read with %s off" % nm)
r_, t_ = phy_case(reg0=(0x383000000, 0x503000000), phy=True)
check(not r_ and "mismatch" in t_, "another ADT reg[0] is skipped")
# main(): --phy reaches run(), and only then (fake m1n1 modules); no other tool passes it
import types

seen, real_run = [], e2.run
e2.run = lambda *a, **kw: seen.append(kw.get("phy", False))
for name, attrs in (("m1n1", {}), ("m1n1.proxy", {"UartInterface": lambda: None, "M1N1Proxy": lambda *a, **k: None,
                                                   "GUARD": types.SimpleNamespace(SKIP=1, SILENT=2, OFF=0)}),
                    ("m1n1.proxyutils", {"ProxyUtils": lambda p: types.SimpleNamespace(adt=None), "bootstrap_port": lambda i, p: None})):
    sys.modules[name] = types.SimpleNamespace(**attrs)
e2.main([])
e2.main(["--phy"])
e2.run = real_run
for name in ("m1n1", "m1n1.proxy", "m1n1.proxyutils"):
    del sys.modules[name]
check(seen == [False, True], "main: PHY off by default, on with --phy")
check("--phy" not in open(os.path.join(HERE, "monday.py")).read(), "monday.py never passes --phy")

# 3. ADT mismatch is skipped
p, adt = make(ans_addr=0x277000000)
txt = go(p, adt)
check("mismatch" in txt and "SKIP ANS ASC" in txt, "ADT/constant mismatch skipped")
check(not any(0x277000000 <= x[1] < 0x277010000 for x in p.log if x[0] == "r"), "mismatching base never read")

# 4. per-read fault detection (count is reset on every get_exc_count)
p, adt = make(fault=[0x277400000 + 0x44, 0x277400000 + 0x48])
txt = go(p, adt)
check("2 faulted" in txt, "two consecutive faulting reads both detected")
check("ANS ASC @0x277400000" in txt and "+0x8110" in txt, "clean reads after a fault are still reported")
check(txt.count("FAULT") >= 2, "faults printed as FAULT")
check(p.log[-1] == ("guard", "OFF"), "guard restored after a fault")
p, adt = make(marker=[0x277400000 + 0x44])
txt = go(p, adt)
check("1 faulted" in txt, "marker value without a count is rejected")

# 4b. NVMe region needs ans2 AND apcie_st; PMP never read
p, adt = make(apcie_st=False)
txt = go(p, adt)
reads = [x[1] for x in p.log if x[0] == "r"]
check(not any(0x27bcc0000 <= a < 0x27bcc0000 + 0x40000 for a in reads), "NVMe region not read when apcie_st is gated")
check(any(0x277400000 <= a < 0x277410000 for a in reads), "ANS ASC still read (ans2 only)")
check("PMP ASC" not in txt, "PMP ASC not read")

# 4c. Reader failing at construction still restores the guard
class Boom(FakeProxy):
    def get_exc_count(self):
        raise RuntimeError("proxy died")
p = Boom({})
try:
    e2.run(p, FakeAdt([]), "S", "OFF", [], None)
except RuntimeError:
    pass
check(p.log and p.log[0] == ("guard", "S") and p.log[-1] == ("guard", "OFF"), "guard restored even if the Reader cannot start")

# 5. dry run: no proxy at all
class NoProxy:
    def __getattr__(self, n):
        raise AssertionError("proxy touched in dry run: " + n)
buf = []
e2.dry_run(buf.append)
check(len(buf) > 20 and "DRY RUN" in buf[0], "dry run prints a plan")
with contextlib.redirect_stdout(io.StringIO()):
    rc = e2.main(["--dry-run"])
check(rc == 0, "main --dry-run returns 0 without importing m1n1")
check("m1n1" not in sys.modules, "m1n1 not imported in dry run")

# 6. source scan: no writes, no m1n1.setup, no NVRAM call
tree = ast.parse(open(os.path.join(HERE, "ehw2.py")).read())
bad = []
for n in ast.walk(tree):
    if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute):
        a = n.func.attr
        if a.startswith(("write", "set32", "clear32", "mask32", "memcpy", "memset", "nvram", "kboot", "reboot", "smp")):
            bad.append(a)
    if isinstance(n, (ast.Import, ast.ImportFrom)):
        mod = getattr(n, "module", None) or ""
        names = [x.name for x in n.names]
        if "setup" in mod.split(".") or "m1n1.setup" in names:
            bad.append("import " + mod)
check(not bad, "source: no write/NVRAM/setup calls %s" % bad)

# 7. PMGR device table parse on synthetic bytes built from struct pmgr_device (pmgr.c:23-48; proxyclient adt.py:84-112)
def table(devs, ps_entries):
    dev = bytearray(0x30 * len(devs))
    for i, (id2, nm, addr_off, psidx, flags) in enumerate(devs):
        b = i * 0x30
        dev[b] = flags
        dev[b + 3] = 5                                            # id1 identical -> u16 ids (id2) are used
        dev[b + 0x0a], dev[b + 0x0b] = addr_off, psidx
        dev[b + 0x1a:b + 0x1c] = id2.to_bytes(2, "little")
        dev[b + 0x20:b + 0x20 + len(nm)] = nm
    ps = b"".join(r.to_bytes(4, "little") + o.to_bytes(4, "little") + (0).to_bytes(4, "little") for r, o in ps_entries)
    return FakeAdt([Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {"devices": bytes(dev), "ps-regs": ps})])


good = table([(7, b"ANS2", 2, 0, 0), (9, b"DART", 0, 0, 0), (11, b"VIRT", 0, 0, 0x10)], [(0, 0x3e0)])
d = e2.pmgr_devices(good, lambda s: None)
check(d.get(7) == ("ANS2", e2.PMGR0 + 0x3f0), "table parsed with the real offsets: ANS2 -> PMGR0+0x3f0")
check(11 not in d, "virtual device (flags 0x10) has no register")
bad_name = table([(7, b"ANS2", 2, 0, 0), (9, b"\x01\x02", 0, 0, 0)], [(0, 0x3e0)])
check(e2.pmgr_devices(bad_name, lambda s: None) == {}, "unprintable name fails the sanity check -> {}")
wrong = table([(7, b"ANS2", 3, 0, 0), (9, b"DART", 0, 0, 0)], [(0, 0x3e0)])
check(e2.pmgr_devices(wrong, lambda s: None) == {}, "ANS2 not at PMGR0+0x3f0 -> feature off")
outside = table([(7, b"ANS2", 2, 0, 0), (9, b"FAR", 0, 1, 0)], [(0, 0x3e0), (0, 0x20000)])
d = e2.pmgr_devices(outside, lambda s: None)
check(7 in d and 9 not in d, "address outside the PMGR window is ignored")
unaligned = table([(7, b"ANS2", 2, 0, 0), (9, b"ODD", 0, 1, 0)], [(0, 0x3e0), (0, 0x1001)])
check(9 not in e2.pmgr_devices(unaligned, lambda s: None), "unaligned address is ignored")

# 8. F-45: m1n1 f41fa7b hands `devices` / `ps-regs` over already PARSED (lists of Containers); virtual devices; parents
import struct


class Cont(dict):
    __getattr__ = dict.__getitem__


class DevType:                     # stands in for the construct type m1n1 recorded in node._types[key][0]
    def build(self, v):
        b = bytearray()
        for c in v:
            d = bytearray(0x30)
            d[0], d[3], d[0x0a], d[0x0b] = c.flags, c.id1, c.addr_off, c.psidx
            struct.pack_into("<HH", d, 4, *c.parents)
            struct.pack_into("<H", d, 0x1a, c.id2)
            d[0x20:0x20 + len(c.name)] = c.name
            b += d
        return bytes(b)


class PsType:
    def build(self, v):
        return b"".join(struct.pack("<III", c.ridx, c.roff, 0) for c in v)


def tdev(id2, nm, flags=0, parents=(0, 0), psidx=0, addr_off=0):
    return Cont(flags=flags, id1=5, addr_off=addr_off, psidx=psidx, id2=id2, name=nm, parents=parents)


def ptable(devs, ps_entries, parsed=True):
    node = Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {})
    if parsed:
        node._types = {"devices": (DevType(),), "ps-regs": (PsType(),)}
        node._properties["devices"] = list(devs)
        node._properties["ps-regs"] = [Cont(ridx=r, roff=o) for r, o in ps_entries]
    else:
        node._properties["devices"] = DevType().build(devs)
        node._properties["ps-regs"] = PsType().build([Cont(ridx=r, roff=o) for r, o in ps_entries])
    return FakeAdt([node])


# t8103 USB gates seen on the real M1 (2026-12-11): dart-usb0 gate 322, usb-drd0 gates 260 and 345, atc-phy0 gates 349 and 221.
# The real domain ids/names below are invented; only the virtual gate ids come from the logs.
ATC_USB, ATC_COM, ATC_AON = 0x30, 0x31, 0x32
devs8103 = [tdev(7, b"ANS2", psidx=0, addr_off=2),
            tdev(ATC_USB, b"ATC0_USB", psidx=1, parents=(ATC_COM, ATC_AON)),
            tdev(ATC_COM, b"ATC0_COMMON", psidx=2),
            tdev(ATC_AON, b"ATC0_USB_AON", psidx=3),
            tdev(322, b"DART_USB0", flags=0x10, parents=(ATC_USB, 0)),
            tdev(260, b"USB_DRD0", flags=0x10, parents=(345, 0)),
            tdev(345, b"USB_DRD0_B", flags=0x10, parents=(ATC_USB, ATC_COM)),
            tdev(349, b"ATC0_PHY", flags=0x10, parents=(ATC_AON, ATC_COM)),
            tdev(221, b"ATC0_PHY_B", flags=0x10, parents=(349, 0))]
ps8103 = [(0, 0x3e0), (1, 0x98 - 0x00), (0, 0x420), (1, 0x88)]
PA = {ATC_USB: e2.PMGR1 + 0x98, ATC_COM: e2.PMGR0 + 0x420, ATC_AON: e2.PMGR1 + 0x88}

for shape in (True, False):
    d = e2.pmgr_devices(ptable(devs8103, ps8103, parsed=shape), lambda s: None)
    check(d.get(7) == ("ANS2", e2.PMGR0 + 0x3f0) and d.get(ATC_COM) == ("ATC0_COMMON", PA[ATC_COM]),
          "%s ADT properties: table parsed, real devices have registers" % ("m1n1-parsed" if shape else "raw-bytes"))
    check(322 not in d and d.parents[322][0] and d.parents[322][2] == (ATC_USB, 0), "virtual device kept in .parents, not in the register map")
    r, why = e2.resolve_gate(d, 322)
    check(r and {x[0] for x in r} == {ATC_USB, ATC_COM, ATC_AON} and all(x[2] == PA[x[0]] for x in r), "virtual 322 -> its real ancestors (%s)" % why)
    r, why = e2.resolve_gate(d, 221)
    check(r and {x[0] for x in r} == {ATC_AON, ATC_COM}, "chain of virtuals 221 -> 349 -> real parents")
    out = []
    e2.resolve_gate(d, 322, out)
    r, why = e2.resolve_gate(d, 260, out)
    check(r is out and len(out) == 3 and r and len({x[0] for x in out}) == 3, "gates sharing ancestors are listed once (diamond: 260 -> 345 -> USB, COMMON, AON)")

# a parsed property without a recorded type, or of an unknown shape: the table is not trusted
nt = ptable(devs8103, ps8103)
nt.nodes["/arm-io/pmgr"]._types = {}
msgs = []
check(e2.pmgr_devices(nt, msgs.append) == {} and "no type" in " ".join(msgs), "parsed property with no recorded type -> table not used")
bn = ptable(devs8103, ps8103)
bn.nodes["/arm-io/pmgr"]._properties["devices"] = bytearray(DevType().build(devs8103))
check(e2.pmgr_devices(bn, lambda s: None).get(7) is not None, "bytearray property accepted")

# no state between calls: a second table does not see the first one's devices
d2 = e2.pmgr_devices(table([(7, b"ANS2", 2, 0, 0), (9, b"DART", 0, 0, 0)], [(0, 0x3e0)]), lambda s: None)
check(322 not in d2.parents and 9 in d2.parents, "no stale parents across calls")
bad = e2.pmgr_devices(wrong, lambda s: None)
check(bad == {} and bad.parents == {}, "untrusted table: empty devs and empty parents")
r, why = e2.resolve_gate(bad, 322)
check(r is None and "not in the table" in why, "untrusted table resolves nothing")

# virtual with no real ancestor; missing parent; cycle; self parent; real device without register; duplicate id
def one(devlist, gid, ps=ps8103):
    d = e2.pmgr_devices(ptable(devs8103[:4] + devlist, ps), lambda s: None)
    return e2.resolve_gate(d, gid)


r, why = one([tdev(400, b"VIRT_ONLY", flags=0x10)], 400)
check(r is None and "no real PMGR ancestor" in why, "virtual device with no real ancestor refused (%s)" % why)
r, why = one([tdev(400, b"VIRT", flags=0x10, parents=(999, 0))], 400)
check(r is None and "999" in why and "not in the table" in why, "missing parent id refused (%s)" % why)
r, why = one([tdev(400, b"VA", flags=0x10, parents=(401, 0)), tdev(401, b"VB", flags=0x10, parents=(400, 0))], 400)
check(r is None and "cycle" in why, "cycle of virtuals refused (%s)" % why)
r, why = one([tdev(400, b"SELF", flags=0x10, parents=(400, 0))], 400)
check(r is None and "itself" in why, "self parent refused (%s)" % why)
r, why = one([tdev(400, b"NOREG", psidx=40)], 400)
check(r is None and "no usable PS register" in why, "real device without a PS register refused (%s)" % why)
r, why = one([tdev(400, b"VIRT", flags=0x10, parents=(401, 0)), tdev(401, b"NOREG", psidx=40)], 400)
check(r is None and "NOREG" in why, "virtual whose real parent has no PS register refused (%s)" % why)
r, why = one([tdev(400, b"REAL", psidx=1, parents=(401, 0)), tdev(401, b"NOREG2", psidx=40)], 400)
check(r is None and "NOREG2" in why, "real device whose own parent has no register refused (%s)" % why)
r, why = one([tdev(400, b"D1", flags=0x10, parents=(ATC_COM, 0)), tdev(400, b"D2", flags=0x10, parents=(ATC_AON, 0))], 400)
check(r is None and "twice" in why, "id listed twice with different content refused (%s)" % why)
r, why = one([tdev(400, b"V", flags=0x10, parents=(0, ATC_COM))], 400)
check(r and [x[0] for x in r] == [ATC_COM], "parent id 0 means none; the second parent slot is read")
r, why = one([tdev(400, b"V", flags=0x10, parents=(0, 0))], 400)
check(r is None, "virtual with only zero parents refused")
# bare dict without .parents (older callers): only real devices, as before
r, why = e2.resolve_gate({5: ("ATC0_USB", 0x23d280098)}, 5)
check(r == [(5, "ATC0_USB", 0x23d280098)], "bare dict: real device resolves to itself")
r, why = e2.resolve_gate({5: ("ATC0_USB", 0x23d280098)}, 6)
check(r is None, "bare dict: unknown id refused")

# u8-id layout: ids from byte 3, four parent bytes at 4..7
u8 = bytearray(0x30 * 3)
for i, (nid, nm, fl, par, ps_i) in enumerate([(1, b"ANS2", 0, (0, 0, 0, 0), 0), (2, b"REAL", 0, (0, 0, 0, 0), 1), (3, b"VIRT", 0x10, (2, 0, 0, 0), 0)]):
    b = i * 0x30
    u8[b], u8[b + 3] = fl, nid
    u8[b + 4:b + 8] = bytes(par)
    u8[b + 0x0a] = 2 if nm == b"ANS2" else 0
    u8[b + 0x0b] = ps_i
    u8[b + 0x20:b + 0x20 + len(nm)] = nm
ps_u8 = struct.pack("<III", 0, 0x3e0, 0) + struct.pack("<III", 0, 0x500, 0)
u8adt = FakeAdt([Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {"devices": bytes(u8), "ps-regs": ps_u8})])
d = e2.pmgr_devices(u8adt, lambda s: None)
r, why = e2.resolve_gate(d, 3)
check(r == [(2, "REAL", e2.PMGR0 + 0x500)], "8-bit id layout: virtual 3 -> parent byte 2")

# 9. F-54: the real M1 chains. A node may skip a gate whose whole chain is virtual, only if it also has a real gate
fspec = importlib.util.spec_from_file_location("m1_usb_gates", os.path.join(HERE, "testdata", "m1_usb_gates.py"))
m1 = importlib.util.module_from_spec(fspec)
fspec.loader.exec_module(m1)


def m1devs(**kw):
    devs, ps = m1.table(**kw)
    rows = [tdev(i, n.encode(), flags=f, parents=p, psidx=x, addr_off=o) for i, n, f, p, x, o in devs]
    return e2.pmgr_devices(ptable(rows, ps), lambda s: None)


def node(gates, strict=False, **kw):
    skipped = None if strict else []
    ents, why = e2.resolve_node_gates(m1devs(**kw), gates, skipped)
    return (None if ents is None else {(x[0], x[2]) for x in ents}), skipped, why


A = lambda *ids: {(i, m1.DEVICES[i][3]) for i in ids}
d = m1devs()
r, why = e2.resolve_gate(d, 345)
check(r is None and isinstance(why, e2.VirtualOnly) and why.gate_id == 345 and why.chain == ((345, "ATC0-USB-AUD-V"), (294, "USB-AUDIO-V")),
      "F-54: an all-virtual chain is refused by resolve_gate with a structured VirtualOnly reason")
for ctl, ids, virt in ((0, (260, 258, 221), 345), (1, (261, 259, 226), 346)):
    g = m1.CLOCK_GATES["usb-drd%d" % ctl]
    for order in (g, g[::-1]):
        got, sk, why = node(order)
        check(got == A(*ids) and len(sk) == 1 and str(virt) in sk[0] and "skipped" in sk[0],
              "usb-drd%d %s: real chain resolved, virtual gate %d skipped and reported" % (ctl, order, virt))
        check(node(order, strict=True)[0] is None, "usb-drd%d %s without a skip list: still refused" % (ctl, order))
    got, sk, why = node(m1.CLOCK_GATES["dart-usb%d" % ctl])
    check(got == A(*ids) and sk == [], "dart-usb%d: virtual gate with a real parent resolves, nothing skipped" % ctl)
for gates in ([345], [345, 346], [346, 345]):
    got, sk, why = node(gates)
    check(got is None and "no real PMGR ancestor" in why, "only virtual gates %s: refused (%s)" % (gates, why))
for lab, kw, word in (
        ("missing parent", dict(drop=(294,)), "not in the table"),
        ("cycle", dict(change={294: ("USB-AUDIO-V", True, (345, 0), None)}), "cycle"),
        ("duplicate id", dict(extra=[(294, "OTHER-V", True, (0, 0), None)]), "twice"),
        ("real parent without PS register", dict(change={294: ("NOPS", False, (0, 0), None)}), "no usable PS register")):
    for order in ([260, 345], [345, 260]):
        got, sk, why = node(order, **kw)
        check(got is None and word in why, "%s %s: refused (%s)" % (lab, order, why))
for order in ([260, 999], [999, 260], [345, 999], [999, 345]):
    check(node(order)[0] is None, "gate id not in the table %s: refused" % order)

print("\n%s: %d failure(s)" % ("FAIL" if FAILED else "PASS", len(FAILED)))
sys.exit(1 if FAILED else 0)
