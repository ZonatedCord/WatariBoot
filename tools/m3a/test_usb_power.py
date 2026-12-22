#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of tools/m3a/usb_power.py against the PMGR shapes of the real M1 (failure F-45, 2026-12-11).
Run: python3 -I tools/m3a/test_usb_power.py   (no device, no m1n1 checkout, nothing downloaded)
Asserts: ADT properties already parsed by construct (m1n1 f41fa7b) and raw bytes give the same result; a virtual PMGR clock-gate
resolves to its real ancestors and ALL of them must be ACTIVE; an unresolvable gate never widens the check (the static gate is still
read); the check only reads."""
import importlib.util
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("usb_power_t2", os.path.join(HERE, "usb_power.py"))
up = importlib.util.module_from_spec(spec)
spec.loader.exec_module(up)
e2 = up.load_ehw2()

FAILED = []


def check(c, m):
    print(("ok   " if c else "FAIL ") + m)
    if not c:
        FAILED.append(m)


class Cont(dict):
    __getattr__ = dict.__getitem__


class DevType:
    def build(self, v):
        b = bytearray()
        for c in v:
            d = bytearray(0x30)
            d[0], d[3], d[0x0a], d[0x0b] = c.flags, 5, c.addr_off, c.psidx
            struct.pack_into("<HH", d, 4, *c.parents)
            struct.pack_into("<H", d, 0x1a, c.id2)
            d[0x20:0x20 + len(c.name)] = c.name
            b += d
        return bytes(b)


class PsType:
    def build(self, v):
        return b"".join(struct.pack("<III", c.ridx, c.roff, 0) for c in v)


class Node:
    def __init__(self, regs, props):
        self._regs, self._properties = regs, dict(props)

    def get_reg(self, i):
        return self._regs[i]


class Adt:
    def __init__(self, nodes):
        self.nodes = nodes

    def __getitem__(self, p):
        return self.nodes[p]


class Target:
    def __init__(self, adt, values):
        self.adt, self.values, self.calls = adt, values, []

    def ps_read(self, a):
        self.calls.append(a)
        return self.values.get(a, 0xff)


U, C, A = 0x30, 0x31, 0x32      # invented ids of atc0_usb / atc0_common / atc0_usb_aon; the virtual gate ids 322, 260, 345 are from the M1 logs
P = lambda *x: tuple(list(x) + [0] * (2 - len(x)))
dv = lambda i, nm, flags=0, par=(), ps=0, off=0: Cont(flags=flags, addr_off=off, psidx=ps, id2=i, name=nm, parents=P(*par))
ADDR = {"u": e2.PMGR1 + 0x98, "c": e2.PMGR0 + 0x420, "a": e2.PMGR1 + 0x88}


def adt(parsed=True, drop=(), gates=None):
    devs = [dv(1, b"ANS2", ps=0, off=2), dv(U, b"ATC_USB", par=(C, A), ps=1), dv(C, b"ATC_COMMON", ps=2), dv(A, b"ATC_USB_AON", ps=3),
            dv(322, b"DART_V", 0x10, (U,)), dv(260, b"DRD_V", 0x10, (345,)), dv(345, b"DRD_V2", 0x10, (U, C))]
    devs = [d for d in devs if d.id2 not in drop]
    ent = [Cont(ridx=0, roff=0x3e0), Cont(ridx=1, roff=0x98), Cont(ridx=0, roff=0x420), Cont(ridx=1, roff=0x88)]
    pm = Node([(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {})
    if parsed:
        pm._properties.update(devices=devs, **{"ps-regs": ent})
        pm._types = {"devices": (DevType(),), "ps-regs": (PsType(),)}
    else:
        pm._properties.update(devices=DevType().build(devs), **{"ps-regs": PsType().build(ent)})
    g = gates or {"drd": [260, 345], "dart": [322, 322]}
    return Adt({"/arm-io/pmgr": pm, "/arm-io/usb-drd0": Node([(0x382280000, 0xcd00)], {"clock-gates": g["drd"]}),
                "/arm-io/dart-usb0": Node([(0x382f00000, 0x4000)], {"clock-gates": g["dart"]})})


say = lambda s: None
for shape in (True, False):
    t = Target(adt(parsed=shape), {})
    mask, rows = up.check(t, 0, say, e2)
    check(mask == 7, "%s properties, virtual gates, all ACTIVE -> mask 0x7" % ("parsed" if shape else "raw"))
    check(set(t.calls) == {ADDR["u"], ADDR["c"], ADDR["a"]} and "ATC_COMMON" in rows[0][3], "the real ancestors' PS registers are read (atc0_common is the one the static table lacks)")
    for lab in ("c", "a", "u"):
        t = Target(adt(parsed=shape), {ADDR[lab]: 0x44})
        mask, rows = up.check(t, 0, say, e2)
        check(mask == 0, "ancestor %s not ACTIVE: every block refused (mask 0x%x)" % (lab, mask))
t = Target(adt(), {ADDR["c"]: 0x44})
mask, rows = up.check(t, 0, say, e2)
check(mask == 0, "atc0_common off: usb-drd and both DART streams refused (virtual gates reach it)")
# an unresolvable ADT gate (trusted table) refuses that block, never guesses; the static gate is still read and the reason shown
t = Target(adt(drop=(345,)), {})
mask, rows = up.check(t, 0, say, e2)
check(mask == 7 & ~(1 << up.BIT_DWC3) and "ADT gates unresolved" in rows[0][3] and ADDR["u"] in t.calls, "gate that cannot be resolved: usb-drd refused, DARTs unaffected, static gate still read, reason reported")
t = Target(adt(drop=(345,)), {ADDR["u"]: 0x44})
check(up.check(t, 0, say, e2)[0] == 0, "gate that cannot be resolved and the static gate off: refused")
# untrusted table (bad ANS2): static only, as before
t = Target(adt(), {})
t.adt.nodes["/arm-io/pmgr"]._properties["devices"] = b"\x00" * 0x30
check(up.check(t, 0, say, e2)[0] == 7 and set(t.calls) == {ADDR["u"]}, "untrusted PMGR table: static gate only")
fspec = importlib.util.spec_from_file_location("m1_usb_gates", os.path.join(HERE, "testdata", "m1_usb_gates.py"))
m1 = importlib.util.module_from_spec(fspec)
fspec.loader.exec_module(m1)


def m1adt(ctl, order=1, gates=None):
    rows, ps = m1.table()
    devs = [Cont(flags=f, addr_off=o, psidx=x, id2=i, name=n.encode(), parents=p) for i, n, f, p, x, o in rows]
    pm = Node([(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {})
    pm._properties.update(devices=devs, **{"ps-regs": [Cont(ridx=r, roff=o) for r, o in ps]})
    pm._types = {"devices": (DevType(),), "ps-regs": (PsType(),)}
    drd = gates or m1.CLOCK_GATES["usb-drd%d" % ctl][::order]
    return Adt({"/arm-io/pmgr": pm,
                "/arm-io/usb-drd%d" % ctl: Node([(e2.DWC3[ctl][3], 0xcd00)], {"clock-gates": drd}),
                "/arm-io/dart-usb%d" % ctl: Node([(0, 0x4000)], {"clock-gates": m1.CLOCK_GATES["dart-usb%d" % ctl]})})


for ctl, ids, virt in ((0, (260, 258, 221), 345), (1, (261, 259, 226), 346)):
    for order in (1, -1):
        t, out = Target(m1adt(ctl, order), {}), []
        mask = up.require_all(t, ctl, out.append, e2)
        check(mask == 7 and set(t.calls) == {m1.DEVICES[i][3] for i in ids}, "F-54 usb%d order %d: mask 0x7, the three real PS words read" % (ctl, order))
        check(any("WARNING" in s and str(virt) in s and "skipped" in s for s in out), "F-54 usb%d: the loader prints the skipped gate" % ctl)
    for i in ids:
        t = Target(m1adt(ctl), {m1.DEVICES[i][3]: 0x44})
        check(up.check(t, ctl, say, e2)[0] == 0, "F-54 usb%d: %s not ACTIVE: everything refused" % (ctl, m1.DEVICES[i][0]))
    t = Target(m1adt(ctl, gates=[virt]), {})
    mask, rows = up.check(t, ctl, say, e2)
    check(mask == 7 & ~(1 << up.BIT_DWC3) and "no real PMGR ancestor" in rows[0][3], "F-54 usb%d: a node with only a virtual gate is refused" % ctl)
got, why = up.adt_gates(e2, m1adt(0), "/arm-io/usb-drd0", e2.pmgr_devices(m1adt(0), say))
check(got == [] and "no real PMGR ancestor" in why, "adt_gates without a skip list (spi_power) stays strict")

for ctl in (0, 1):
    t = Target(m1adt(ctl), {})
    up.require_all(t, ctl, say, e2)
    check(not any(b <= a < b + 0x4000 for a in t.calls for b in (0x382a90000, 0x502a90000)), "usb%d: zero reads in the USB2 PHY blocks" % ctl)

check(not any(w in open(os.path.join(HERE, "usb_power.py")).read() for w in (".write", "write32", "write64", "set32", "clear32", "mask32", "memcpy")), "usb_power.py has no write call")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
