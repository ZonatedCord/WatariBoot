#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of ehw3.py (U-13, TEST-STRATEGY 4.4): fake proxy + fake ADT, no device, no m1n1 checkout.
Run: python3 -I tools/m3a/test_ehw3.py
Asserts: the proxy wrapper's write methods raise; the module has no write call and no m1n1.setup import; per-block power guards
(powered/unpowered/not derivable) with the reads recorded; all five DART verdicts and their precedence; the M5-before-M4 order and the
"not valid in device mode" record; ctl 1 twin addresses; --dry-run equals the golden files and makes no proxy call; a fault stops the
day (exit 3) and restores the guard; ADT mismatch refuses; M7 redaction; M8 answer; the text report is stable."""
import ast
import contextlib
import importlib.util
import io
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("ehw3", os.path.join(HERE, "ehw3.py"))
e3 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(e3)
e2 = e3.e2

FAILED = []


def check(c, m):
    print(("ok   " if c else "FAIL ") + m)
    if not c:
        FAILED.append(m)


class FakeProxy:
    """Only read32, set_exc_guard, get_exc_count exist. Anything else raises AssertionError."""

    def __init__(self, mem, fault_at=()):
        self.mem, self.fault_at, self.log, self.exc = mem, set(fault_at), [], 0

    def __getattr__(self, name):
        raise AssertionError("forbidden proxy call: " + name)

    def set_exc_guard(self, mode):
        self.log.append(("guard", mode))

    def get_exc_count(self):
        c, self.exc = self.exc, 0
        return c

    def read32(self, a):
        self.log.append(("r", a))
        if a in self.fault_at:
            self.exc += 1
            return 0xacce5515abad1dea
        return self.mem.get(a, 0)


class Node:
    def __init__(self, path, regs, props=None, children=()):
        self._path, self._regs, self._children = path, regs, list(children)
        self._properties = dict(props or {})
        self._properties["reg"] = regs
        self.name = path.rsplit("/", 1)[-1]

    def get_reg(self, i):
        return self._regs[i]


class FakeAdt:
    def __init__(self, nodes):
        self.nodes = {n._path: n for n in nodes}

    def __getitem__(self, p):
        return self.nodes[p]

    def walk_tree(self):
        return iter(self.nodes.values())


def pmgr_node(devs, ps_entries):
    dev = bytearray(0x30 * len(devs))
    for i, (id2, nm, addr_off, psidx) in enumerate(devs):
        b = i * 0x30
        dev[b + 3] = 5
        dev[b + 0x0a], dev[b + 0x0b] = addr_off, psidx
        dev[b + 0x1a:b + 0x1c] = id2.to_bytes(2, "little")
        dev[b + 0x20:b + 0x20 + len(nm)] = nm
    ps = b"".join(r.to_bytes(4, "little") + o.to_bytes(4, "little") + (0).to_bytes(4, "little") for r, o in ps_entries)
    return Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {"devices": bytes(dev), "ps-regs": ps})


# ids: ctl0 drd 100, dart 101, phy 102 ; ctl1 110, 111, 112 ; PS registers PMGR0+0x600.. (entries 1..6)
PS_OFF = {100: 0x600, 101: 0x608, 102: 0x610, 110: 0x618, 111: 0x620, 112: 0x628}
ACT, OFF = 0xff, 0x00


def machine(ctl=0, drd=True, dart=True, phy=True, common=True, prtcapdir=1, dart_regs=None, no_gate=(), bad_gate_id=(), drd_reg0=None,
            fault=(), dram_base=0x800000000, memmap=(), serial=True, dart_adt=None, pipe_adt=None, caplen=0x40):
    t = e3.CTL[ctl]
    ids = {"usb-drd": 100 + 10 * ctl, "dart-usb": 101 + 10 * ctl, "atc-phy": 102 + 10 * ctl}
    mem = {}
    mem[e2.PMGR0 + 0x3f0] = 0xff
    for nm, key, on in (("usb-drd", "usb-drd", drd), ("dart-usb", "dart-usb", dart), ("atc-phy", "atc-phy", phy)):
        mem[e2.PMGR0 + PS_OFF[ids[key]]] = ACT if on else OFF
    mem[e2.PMGR0 + e2.PS["atc%d_common" % ctl][1]] = ACT if common else OFF
    mem[e2.PMGR1 + e2.PS["atc%d_usb" % ctl][1]] = ACT
    mem[e2.PMGR1 + e2.PS["atc%d_usb_aon" % ctl][1]] = ACT
    # DART registers
    dr = dart_regs or [{}, {}]
    for n, base in enumerate(t["dart"]):
        d = dict(params1=0x04000000, params2=1, config=0, streams=3, error=0, tcr={0: 0x80, 1: 0x80})
        d.update(dr[n])
        mem[base + 0x00], mem[base + 0x04], mem[base + 0x60] = d["params1"], d["params2"], d["config"]
        mem[base + 0xfc], mem[base + 0x40] = d["streams"], d["error"]
        for sid, v in d["tcr"].items():
            mem[base + 0x100 + 4 * sid] = v
    # DWC3 / xHCI
    b = t["dwc3"]
    mem[b + 0xc120] = 0x55330000 | 0x330a
    mem[b + 0xc110] = prtcapdir << 12
    mem[b + 0xc140] = 0x20204000
    mem[b + 0x00] = 0x01100000 | caplen                    # HCIVERSION 0x0110, CAPLENGTH 0x40
    mem[b + 0x04] = (2 << 24) | 0x40             # 2 ports
    mem[b + 0x10] = 1 | (0x0c << 16)             # AC64, xECP at 0x30
    mem[b + 0x30] = 0x01 | (4 << 8)              # id 1, next +4 dwords
    mem[b + 0x40] = 0x0a                         # id 0x0a debug capability, next 0 (overlaps USBCMD in this fake; fine)
    mem[b + 0x40 + 0x400] = 0x2a0                # PORTSC1
    mem[b + 0x40 + 4] = 1                        # USBSTS.HCH
    mem[b + 0x40 + 0x40] = 0
    pipe = t["pipe"] or 0x502a84000
    mem[pipe + 0x0c] = 0x11
    nodes = [pmgr_node([(1, b"ANS2", 2, 0)] + [(i, nm, 0, k + 1) for k, (i, nm) in enumerate(
        [(100, b"USB_DRD0"), (101, b"DART_USB0"), (102, b"ATC0_PHY"), (110, b"USB_DRD1"), (111, b"DART_USB1"), (112, b"ATC1_PHY")])],
        [(0, 0x3e0)] + [(0, PS_OFF[i]) for i in (100, 101, 102, 110, 111, 112)])]
    cg = lambda key: None if key in no_gate else [999 if key in bad_gate_id else ids[key]]
    drd_regs = [(drd_reg0 if drd_reg0 is not None else t["dwc3"], 0x100000), (0, 0), (0, 0), pipe_adt or (pipe, 0x4000)]
    props = {"usb-drd": {"clock-gates": cg("usb-drd"), "compatible": "usb-drd,t8103"},
             "dart-usb": {"clock-gates": cg("dart-usb"), "compatible": "dart,t8020", "serial-number": b"SECRET-SERIAL", "iommu-parent": 7},
             "atc-phy": {"clock-gates": cg("atc-phy"), "compatible": "atc-phy,t8103"}}
    for key, kind in (("usb-drd", "drd"), ("dart-usb", "dart"), ("atc-phy", "phy")):
        pr = {k: v for k, v in props[key].items() if v is not None}
        regs = {"usb-drd": drd_regs, "dart-usb": dart_adt if dart_adt is not None else [(t["dart"][0], 0x4000), (t["dart"][1], 0x4000)], "atc-phy": [(0x382a90000 + ctl * 0x180000000, 0x4000), (0x382800000 + ctl * 0x180000000, 0x4000)]}[key]
        nodes.append(Node(e3.ADT_NODES[kind] % ctl, regs, pr, children=[Node(e3.ADT_NODES[kind] % ctl + "/child", [], {"name": b"child"})] if key == "dart-usb" else ()))
    mm = {k: (a, s) for k, a, s in memmap}
    nodes.append(Node("/chosen", [], {"dram-base": dram_base, "dram-size": 0x400000000, "unique-chip-id": b"SECRET-CHIP"}))
    nodes.append(Node("/chosen/memory-map", [], mm))
    return FakeProxy(mem, fault), FakeAdt(nodes)


def go(p, adt, ctl=0, steps=None, trail=None):
    lines = []
    code, rep, lines = e3.run(e3.ReadOnlyProxy(p), adt, ctl, steps or list(e3.STEP_ORDER), "SKIPSILENT", "OFF", None, trail)
    return code, rep, "\n".join(lines)


def reads(p):
    return [x[1] for x in p.log if x[0] == "r"]


def inwin(a, base, size):
    return base <= a < base + size


# ---- 1. the proxy wrapper: write methods raise
class Spy(FakeProxy):
    pass
wp = e3.ReadOnlyProxy(Spy({0x10: 7}))
check(wp.read32(0x10) == 7, "wrapper forwards read32")
wp.set_exc_guard("g")
check(wp.get_exc_count() == 0, "wrapper forwards set_exc_guard and get_exc_count")
for nm in ("write32", "write64", "write8", "set32", "clear32", "mask32", "memcpy", "memset", "write_regs", "iface"):
    try:
        getattr(wp, nm)
        check(False, "wrapper refuses " + nm)
    except e3.WriteForbidden:
        check(True, "wrapper refuses " + nm)
try:
    wp.write32(0x10, 1)
    check(False, "write attempt does not execute")
except e3.WriteForbidden as e:
    check("read-only" in str(e), "write attempt raises WriteForbidden")
check(("w", 0x10) not in wp._ReadOnlyProxy__p.log, "nothing reached the underlying proxy")

# ---- 2. everything powered, host mode, ctl 0
p, adt = machine()
code, rep, txt = go(p, adt)
check(code == 0, "all powered: exit 0 (got %d)" % code)
check(p.log[0] == ("guard", "SKIPSILENT") and p.log[-1] == ("guard", "OFF"), "guard set first, restored last")
first = next(i for i, x in enumerate(p.log) if x[0] == "r")
check(first > 0, "guard set before the first read")
t0 = e3.CTL[0]
check("M1 DART0 CONFIG @0x3_82f0_0060 = 0x00000000 [HW|state-independent] lock=0" in txt, "row format of the design (CONFIG, lock, tag)")
check("M2 DART1 TCR0 @0x3_82f8_0100 = 0x00000080 [HW|pre-shutdown]" in txt, "TCR tagged pre-shutdown")
check("M1 DART0 STREAMS_ENABLE @0x3_82f0_00fc = 0x00000003 [HW|pre-shutdown]" in txt, "STREAMS_ENABLE tagged pre-shutdown")
check("PARAMS2 @0x3_82f0_0004 = 0x00000001 [HW|state-independent] bypass_supported=1" in txt, "PARAMS state-independent")
tags = {(r["name"]): r["life"] for r in rep["rows"] if r["step"] in ("M1", "M2", "M3") and r["tag"] == "HW"}
check(tags["CONFIG"] == "state-independent" and tags["PARAMS1"] == "state-independent" and tags["TTBR0.0"] == "pre-shutdown"
      and tags["ERROR"] == "pre-shutdown", "only lock bit/CONFIG and PARAMS are state-independent among the DART rows")
rd = reads(p)
allowed = [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (t0["dwc3"], 0x10000), (t0["dart"][0], 0x1000), (t0["dart"][1], 0x1000), (t0["pipe"], 0x100)]
check(all(any(inwin(a, b, s) for b, s in allowed) for a in rd), "every read is inside a known window")
for base in t0["dart"]:
    offs = {a - base for a in rd if inwin(a, base, 0x1000)}
    check(0x20 not in offs and 0x34 not in offs, "no STREAM_COMMAND / STREAM_SELECT read at DART %s" % hex(base))
    check({0x00, 0x04, 0x40, 0x60, 0xfc} <= offs, "DART %s PARAMS/ERROR/CONFIG/STREAMS_ENABLE read" % hex(base))
steps_order = [r["step"] for r in rep["rows"] if r["step"] != "M0"]
check(steps_order.index("M5") < steps_order.index("M4"), "M5 rows come before M4 rows")
check(rep["prtcapdir"] == 1 and rep["xhci"]["valid"] and rep["xhci"]["ac64"] == 1 and rep["xhci"]["debug_cap"], "host mode: xHCI facts read, AC64 and debug cap found")
check("M6 PIPE MUX_CTRL @0x3_82a8_400c" in txt, "pipehandler read when atc-phy and common are active")
check("M0 cross-check" in txt and "XCHECK atc0_common" in txt, "named-domain cross-check printed")
check("SECRET-SERIAL" not in txt and "SECRET-CHIP" not in txt, "no identifying value in the report")
check("M8 RAM below 4 GB: NO (as expected)" in txt, "M8: dram-base 0x8_0000_0000 -> no RAM below 4 GB")
p2, adt2 = machine()
check(go(p2, adt2)[2] == txt, "the text report is stable (two runs identical)")
js = json.loads(json.dumps(rep, default=str, sort_keys=True))
check(js["ctl"] == 1 - 1 and js["read_only"] and js["dart_verdict"]["verdict"] and js["ram"]["below_4gb"] == "NO", "JSON carries ctl, verdict and the RAM answer")

# ---- 3. per-block power guards
def guard_case(label, kwargs, blocked_windows, open_windows, step_word):
    p, adt = machine(**kwargs)
    code, rep, txt = go(p, adt)
    rd = reads(p)
    check(code == 2, "%s: exit 2 (got %d)" % (label, code))
    check(not any(inwin(a, b, s) for a in rd for b, s in blocked_windows), "%s: no read of the refused block" % label)
    check(all(any(inwin(a, b, s) for a in rd) for b, s in open_windows), "%s: the other, powered blocks are still read" % label)
    check("REFUSED" in txt and step_word in txt, "%s: REFUSED printed (%s)" % (label, step_word))
    return rep, txt

dart_w = [(b, 0x1000) for b in t0["dart"]]
guard_case("dart-usb0 unpowered", dict(dart=False), dart_w, [(t0["dwc3"], 0x10000), (t0["pipe"], 0x100)], "dart-usb gate")
guard_case("usb-drd0 unpowered", dict(drd=False), [(t0["dwc3"], 0x10000)], dart_w + [(t0["pipe"], 0x100)], "usb-drd gate")
rep, txt = guard_case("atc-phy0 unpowered", dict(phy=False), [(t0["pipe"], 0x100)], dart_w + [(t0["dwc3"], 0x10000)], "atc-phy gate")
guard_case("atc0_common unpowered", dict(common=False), [(t0["pipe"], 0x100)], dart_w + [(t0["dwc3"], 0x10000)], "atc-common gate")

def hard_case(label, kwargs, word, ctl=0, steps=None):
    """Hard stop: no hardware window read at all (only PMGR PS words), exit 2, M7/M8 still run."""
    p, adt = machine(ctl=ctl, **kwargs)
    code, rep, txt = go(p, adt, ctl=ctl, steps=steps)
    t = e3.CTL[ctl]
    rd = reads(p)
    check(code == 2, "%s: exit 2" % label)
    check(not any(inwin(a, t["dwc3"], 0x10000) or any(inwin(a, d, 0x1000) for d in t["dart"]) or inwin(a, t["pipe"], 0x100) for a in rd), "%s: no block window read" % label)
    check("HARD STOP" in txt and word in txt and rep["hard_stop"], "%s: HARD STOP reported (%s)" % (label, word))
    check("== M7" in txt and "M8 RAM below 4 GB" in txt, "%s: M7 and M8 still run" % label)
    check(rep["dart_verdict"]["verdict"] == "Unmeasured", "%s: no verdict" % label)
    check(all(r["hard"] for r in rep["refused"] if "hard" in r) , "%s: refusals flagged hard in JSON" % label)
    return rep, txt, p
rep, txt, p = hard_case("dart gate not derivable", dict(no_gate=("dart-usb",)), "no clock-gates")
check(rep["refused"][0]["block"] == "dart-usb", "refusal recorded in JSON")
check(txt.count("SKIPPED: hard stop") >= 5, "later hardware steps are skipped with a reason")
hard_case("gate id unknown in PMGR table", dict(bad_gate_id=("usb-drd",)), "no PS register in the PMGR device table")
# PMGR table untrusted (ANS2 cross-check fails): every gate underivable
p, adt = machine()
adt.nodes["/arm-io/pmgr"]._properties["devices"] = b"\x00" * 0x30
code, rep, txt = go(p, adt)
check(code == 2 and "HARD STOP" in txt and "PMGR device table untrusted" in txt and not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)), "untrusted PMGR table: hard stop")
# F-45: m1n1 f41fa7b returns the PMGR `devices` / `ps-regs` already parsed, and the USB clock-gates are VIRTUAL devices
import struct


class Cont(dict):
    __getattr__ = dict.__getitem__


class DevType:                     # stands in for the construct type recorded in node._types["devices"][0]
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


def virtual_machine(ctl=0, common=True, aon=True, usb=True, parsed=True, drop=(), cycle=False):
    """The t8103 shape seen on the real M1: gate ids 322 (dart-usb0), 260 and 345 (usb-drd0), 349 and 221 (atc-phy0) are modelled as virtual here (on the M1 221 and 260 are real, see testdata/m1_usb_gates.py) and
    stand for the real domains atc0_usb / atc0_common / atc0_usb_aon (ids of the real domains are invented)."""
    p, adt = machine(ctl=ctl)
    U, C, A = 0x30, 0x31, 0x32
    P = lambda *x: tuple(list(x) + [0] * (2 - len(x)))
    dv = lambda i, nm, flags=0, par=(), ps=0, off=0: Cont(flags=flags, addr_off=off, psidx=ps, id2=i, name=nm, parents=P(*par))
    ent = [(0, 0x3e0), (e2.PS["atc%d_usb" % ctl][0], e2.PS["atc%d_usb" % ctl][1]), (0, e2.PS["atc%d_common" % ctl][1]), (1, e2.PS["atc%d_usb_aon" % ctl][1])]
    base = [dv(1, b"ANS2", ps=0, off=2), dv(U, b"ATC_USB", par=(C, A), ps=1), dv(C, b"ATC_COMMON", ps=2), dv(A, b"ATC_USB_AON", ps=3),
            dv(322 + ctl, b"DART_V", 0x10, (U,)), dv(260 + ctl, b"DRD_V", 0x10, (345 + ctl,)), dv(345 + ctl, b"DRD_V2", 0x10, (U, C)),
            dv(349 + ctl, b"PHY_V", 0x10, (A, C)), dv(221 + ctl, b"PHY_V2", 0x10, (349 + ctl,))]
    if cycle:
        base[6] = dv(345 + ctl, b"DRD_V2", 0x10, (U, 260 + ctl))
    base = [d for d in base if d.id2 not in drop]
    pm = adt.nodes["/arm-io/pmgr"]
    if parsed:
        pm._properties["devices"], pm._properties["ps-regs"] = base, [Cont(ridx=r, roff=o) for r, o in ent]
        pm._types = {"devices": (DevType(),), "ps-regs": (PsType(),)}
    else:
        pm._properties["devices"], pm._properties["ps-regs"] = DevType().build(base), PsType().build([Cont(ridx=r, roff=o) for r, o in ent])
    for key, kind, g in (("usb-drd", "drd", [260 + ctl, 345 + ctl]), ("dart-usb", "dart", [322 + ctl, 322 + ctl]), ("atc-phy", "phy", [349 + ctl, 221 + ctl])):
        adt.nodes[e3.ADT_NODES[kind] % ctl]._properties["clock-gates"] = g
    for nm, on in (("atc%d_common" % ctl, common), ("atc%d_usb_aon" % ctl, aon), ("atc%d_usb" % ctl, usb)):
        k, off = e2.PS[nm]
        p.mem[(e2.PMGR1 if k else e2.PMGR0) + off] = ACT if on else OFF
    return p, adt


for shape in (True, False):
    p, adt = virtual_machine(parsed=shape)
    code, rep, txt = go(p, adt)
    check(code == 0 and "REFUSED" not in txt and "HARD STOP" not in txt, "virtual gates, %s properties: all three blocks resolve and are read (exit %d)" % ("parsed" if shape else "raw", code))
    check(all(any(inwin(a, b, s) for a in reads(p)) for b, s in [(t0["dwc3"], 0x10000), (t0["dart"][0], 0x1000), (t0["pipe"], 0x100)]), "virtual gates: DWC3, DART and pipehandler are read")
    check("ATC_COMMON" in txt and "ATC_USB_AON" in txt and "ATC_USB " in txt, "virtual gates: the real ancestors are listed in M0")
for lab, kw in (("atc0_common", dict(common=False)), ("atc0_usb_aon", dict(aon=False)), ("atc0_usb", dict(usb=False))):
    p, adt = virtual_machine(**kw)
    code, rep, txt = go(p, adt)
    check(code == 2 and "REFUSED" in txt, "virtual gates: a real ancestor (%s) not ACTIVE refuses (exit %d)" % (lab, code))
    check(not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)), "virtual gates: %s off -> DWC3 window not read" % lab)
# the real PARENT of a real gate is checked too: atc0_usb (real) depends on atc0_common
p, adt = virtual_machine(common=False)
adt.nodes[e3.ADT_NODES["drd"] % 0]._properties["clock-gates"] = [0x30]
code, rep, txt = go(p, adt)
check(code == 2 and not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)), "real gate whose real parent is off: refused")
# a gate that cannot be resolved is a HARD STOP, no window read
for lab, kw, word in (("missing gate device", dict(drop=(322,)), "id 322 has no PS register"), ("missing parent device", dict(drop=(0x31,)), "id 49 has no PS register"), ("cycle of virtuals", dict(cycle=True), "cycle")):
    p, adt = virtual_machine(**kw)
    code, rep, txt = go(p, adt)
    check(code == 2 and "HARD STOP" in txt and not any(inwin(a, t0["dwc3"], 0x10000) or inwin(a, t0["dart"][0], 0x1000) for a in reads(p)), "virtual gates, %s: hard stop, no block read" % lab)
    check(word in txt, "virtual gates, %s: reason names it (%s)" % (lab, word))
p, adt = virtual_machine(ctl=1)
code, rep, txt = go(p, adt, ctl=1)
check(code == 0, "virtual gates on controller 1: exit 0 (got %d)" % code)

# F-54: the real M1 PMGR table (testdata/m1_usb_gates.py); the atc-phy gate is not from the M1, any real domain serves here
fspec = importlib.util.spec_from_file_location("m1_usb_gates", os.path.join(HERE, "testdata", "m1_usb_gates.py"))
m1 = importlib.util.module_from_spec(fspec)
fspec.loader.exec_module(m1)


def m1_machine(ctl=0, gates=None, order=1, off=()):
    p, adt = machine(ctl=ctl)
    rows, ps = m1.table()
    pm = adt.nodes["/arm-io/pmgr"]
    pm._properties["devices"] = DevType().build([Cont(flags=f, addr_off=o, psidx=x, id2=i, name=n.encode(), parents=pa) for i, n, f, pa, x, o in rows])
    pm._properties["ps-regs"] = PsType().build([Cont(ridx=r, roff=o) for r, o in ps])
    for kind, g in (("drd", gates or m1.CLOCK_GATES["usb-drd%d" % ctl][::order]), ("dart", m1.CLOCK_GATES["dart-usb%d" % ctl]), ("phy", [(221, 226)[ctl]])):
        adt.nodes[e3.ADT_NODES[kind] % ctl]._properties["clock-gates"] = g
    for i, dev in m1.DEVICES.items():
        if dev[3] is not None:
            p.mem[dev[3]] = OFF if i in off else ACT
    return p, adt


for ctl, ids, virt in ((0, (260, 258, 221), 345), (1, (261, 259, 226), 346)):
    win = e3.CTL[ctl]["dwc3"]
    for order in (1, -1):
        p, adt = m1_machine(ctl=ctl, order=order)
        code, rep, txt = go(p, adt, ctl=ctl)
        check(code == 0 and any(inwin(a, win, 0x10000) for a in reads(p)), "F-54 ctl %d order %d: exit 0 and DWC3 read (got %d)" % (ctl, order, code))
        check(len(rep["warnings"]) == 1 and str(virt) in rep["warnings"][0] and "M0 WARNING: " + rep["warnings"][0] in txt,
              "F-54 ctl %d: the skipped gate is printed and in the JSON warnings" % ctl)
    for i in ids:
        p, adt = m1_machine(ctl=ctl, off=(i,))
        code, rep, txt = go(p, adt, ctl=ctl)
        check(code == 2 and not any(inwin(a, win, 0x10000) for a in reads(p)), "F-54 ctl %d: %s not ACTIVE: refused" % (ctl, m1.DEVICES[i][0]))
    p, adt = m1_machine(ctl=ctl, gates=[virt])
    code, rep, txt = go(p, adt, ctl=ctl)
    check(code == 2 and "HARD STOP" in txt and not rep["warnings"] and not any(inwin(a, win, 0x10000) for a in reads(p)),
          "F-54 ctl %d: a node with only a virtual gate is a hard stop" % ctl)

# a block merely not ACTIVE is a SOFT refusal: not flagged hard, no hard_stop
rep, txt = guard_case("dart-usb0 unpowered (soft)", dict(dart=False), dart_w, [(t0["dwc3"], 0x10000)], "dart-usb gate")
check(rep["hard_stop"] is None and not rep["refused"][0]["hard"] and "SKIPPED" not in txt, "soft refusal: no hard stop, nothing skipped")
check(rep["dart_verdict"]["verdict"] == "Unmeasured", "no verdict from unread DARTs")
# PARENT_OFF / DEV_DISABLE set on an ACTIVE word: refused (soft)
for bit, nm in ((11, "PARENT_OFF"), (10, "DEV_DISABLE")):
    p, adt = machine()
    p.mem[e2.PMGR0 + PS_OFF[100]] = 0xff | (1 << bit)
    code, rep, txt = go(p, adt)
    check(code == 2 and "PARENT_OFF/DEV_DISABLE" in txt and not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)) and rep["hard_stop"] is None,
          "%s set on usb-drd gate: DWC3 refused (soft)" % nm)
# named domains disagree with the ADT gates: WARNING
p, adt = machine()
p.mem[e2.PMGR1 + e2.PS["atc0_usb"][1]] = 0x00
code, rep, txt = go(p, adt)
check("M0 WARNING: named domains atc0_usb/_usb_aon say not ACTIVE but the ADT gates" in txt and rep["warnings"] and code == 0, "named/ADT disagreement printed as WARNING (exit stays 0)")
check("WARNING" not in go(*machine())[2], "no warning when they agree")
# unpowered is refused before the very first read of that window, also for a single step
p, adt = machine(dart=False)
code, rep, txt = go(p, adt, steps=["M1"])
check(code == 2 and not any(inwin(a, b, s) for a in reads(p) for b, s in dart_w), "step M1 alone: refused before any DART read")
# power state comes from a PS word with ACTUAL != 0xf (clock gated 0x40) too
p, adt = machine()
p.mem[e2.PMGR0 + PS_OFF[101]] = 0x44
code, rep, txt = go(p, adt)
check(code == 2 and "CLKGATED" in txt, "clock-gated (0x4) block is not ACTIVE: refused")

# ---- 4. DART verdicts (pure function)
def inst(**kw):
    d = dict(params2=1, config=0, streams_enable=3, error=0, tcr={0: 0x80, 1: 0x80})
    d.update(kw)
    return d
BYP = {0: 0x1100, 1: 0x1100}
v = e3.dart_verdict
check(v([inst(tcr=BYP), inst(tcr=BYP)])[0] == "AlreadyBypass", "verdict AlreadyBypass")
check(v([inst(), inst()])[0] == "CanSetBypass", "verdict CanSetBypass")
check(v([inst(config=0x8000), inst()])[0] == "LockedTranslating", "verdict LockedTranslating (lock bit 15 on one instance)")
check(v([inst(), inst(error=0x80000000)])[0] == "ErrorPending", "verdict ErrorPending (ERROR bit 31)")
check(v([inst(), inst(params2=0)])[0] == "NoBypassSupport", "verdict NoBypassSupport (PARAMS2 bit 0 clear)")
check(v([inst(config=0x8000, tcr=BYP), inst(tcr=BYP)])[0] == "AlreadyBypass", "locked but already bypass: AlreadyBypass (nothing to write)")
check(v([inst(config=0x8000, error=0x80000000, params2=0), inst()])[0] == "LockedTranslating", "precedence: locked before error before no-bypass")
check(v([inst(error=0x80000000, params2=0), inst()])[0] == "ErrorPending", "precedence: error before no-bypass")
check(v([inst(tcr={0: 0x1100, 1: 0x1180}), inst(tcr=BYP)])[0] != "AlreadyBypass", "translate bit 7 set: not bypass")
check(v([inst(tcr={0: 0x100, 1: 0x100}), inst(tcr=BYP)])[0] != "AlreadyBypass", "bypass_dapf (bit 12) missing: not bypass")
check(v([inst(streams_enable=1, tcr={0: 0x1100, 1: 0x80}), inst(streams_enable=1, tcr=BYP)])[0] == "AlreadyBypass", "a stream not enabled is ignored")
r = v([inst(streams_enable=0), inst(streams_enable=0)])
check(r[0] == "NoEnabledStream", "verdict NoEnabledStream (no stream 0/1 enabled)")
check(v([inst(streams_enable=0x4), inst(streams_enable=0x4)])[0] == "NoEnabledStream" and v([inst(streams_enable=0x6), inst(streams_enable=0x3)])[1]["other_enabled_streams"] == ["dart0.s2"],
      "streams above 1 are listed in the detail and do not count as enabled 0/1")
check(v([inst(streams_enable=0, config=0x8000), inst()])[0] == "LockedTranslating" and v([inst(streams_enable=0, params2=0), inst()])[0] == "NoBypassSupport",
      "NoEnabledStream ranks after locked / error / no-bypass")
check(v([None, inst()])[0] == "Unmeasured" and v([inst(error=None), inst()])[0] == "Unmeasured", "missing data: Unmeasured, never a guess")
for name, regs, want in (("Locked", [dict(config=0x8000), dict()], "LockedTranslating"),
                         ("Bypass", [dict(tcr=BYP), dict(tcr=BYP)], "AlreadyBypass"),
                         ("Err", [dict(error=0x80000000), dict()], "ErrorPending"),
                         ("NoBypass", [dict(params2=0), dict()], "NoBypassSupport"),
                         ("NoStream", [dict(streams=0), dict(streams=0)], "NoEnabledStream"),
                         ("Can", [dict(), dict()], "CanSetBypass")):
    p, adt = machine(dart_regs=regs)
    code, rep, txt = go(p, adt)
    check(rep["dart_verdict"]["verdict"] == want and "VERDICT DART ctl0 = %s" % want in txt, "end to end from fake registers: " + want)
check("pre-shutdown verdict" in txt, "the verdict line says it is the pre-shutdown verdict")

# ---- 5. device mode: M4 skipped, recorded
p, adt = machine(prtcapdir=2)
code, rep, txt = go(p, adt)
rd = reads(p)
b = t0["dwc3"]
check(code == 0 and "M4 xHCI not valid in device mode" in txt, "device mode: 'not valid in device mode' recorded")
check(not any(inwin(a, b, 0x100) for a in rd) and not any(inwin(a, b + 0x30, 0x40) for a in rd), "device mode: no xHCI capability/operational/xECP read")
check(any(r["step"] == "M4" and r["tag"] == "NOT-VALID" for r in rep["rows"]) and rep["xhci"]["valid"] is False, "NOT-VALID row in JSON")
check(any(a == b + 0xc110 for a in rd) and any(a == b + 0xc120 for a in rd), "device mode: GCTL and GSNPSID still read (M5)")
p, adt = machine(prtcapdir=1)
code, rep, txt = go(p, adt, steps=["M4"])
rd = reads(p)
check(rd.index(b + 0xc110) < rd.index(b + 0x00), "M4 alone reads GCTL before any xHCI register")
check(rd.count(b + 0xc110) == 1, "GCTL read once")
p, adt = machine(prtcapdir=3)
code, rep, txt = go(p, adt, steps=["M4"])
check("(otg)" in txt and "not valid" in txt, "OTG is not host either: not valid")

# ---- 6. ctl 1 twin addresses
p, adt = machine(ctl=1)
code, rep, txt = go(p, adt, ctl=1)
t1 = e3.CTL[1]
check(t1["dwc3"] == t0["dwc3"] + 0x180000000 and t1["dart"] == (t0["dart"][0] + 0x180000000, t0["dart"][1] + 0x180000000), "ctl1 table = ctl0 + 0x1_8000_0000")
check(t1["dwc3"] == 0x502280000 and t1["dart"] == (0x502f00000, 0x502f80000), "ctl1 absolute addresses of the task")
check(code == 0 and "M1 DART0 CONFIG @0x5_02f0_0060" in txt and "M1 DART1 CONFIG @0x5_02f8_0060" in txt and "M5 DWC3 GSNPSID @0x5_0228_c120" in txt, "ctl1 rows at the twin addresses")
check(not any(inwin(a, t0["dwc3"], 0x10000) or inwin(a, t0["dart"][0], 0x1000) for a in reads(p)), "ctl1 run never touches ctl0 windows")
check("M6 PIPE MUX_CTRL @0x5_02a8_400c" in txt and code == 0, "ctl1 pipehandler at 0x5_02a8_4000, checked against usb-drd1 reg[3]")
check("/arm-io/usb-drd1" in txt and "/arm-io/usb-drd0" not in txt.split("== M7")[1], "M7 dumps the chosen controller's nodes only")

# ---- 7. ADT disagreement is a hard stop
p, adt = machine(drd_reg0=0x382000000)
code, rep, txt = go(p, adt)
check(code == 2 and not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)) and "ADT reg[0]" in txt and rep["hard_stop"], "ADT/table mismatch of the DWC3: hard stop, not read")
check("M4 SKIPPED" in txt and "M6 SKIPPED" in txt and any(inwin(a, t0["dart"][0], 0x1000) for a in reads(p)), "after the DWC3 mismatch M4/M6 are skipped (DARTs were read before)")
for label, kw in (("absent", dict(dart_adt=[])), ("mismatch", dict(dart_adt=[(0x382f40000, 0x4000), (0x382f50000, 0x4000)]))):
    p, adt = machine(**kw)
    code, rep, txt = go(p, adt)
    check(code == 2 and rep["hard_stop"] and not any(inwin(a, b, 0x1000) for a in reads(p) for b in t0["dart"]) and "do not contain" in txt,
          "DART address %s in dart-usb0 reg entries: refused, hard stop" % label)
    check(not any(inwin(a, t0["dwc3"], 0x10000) for a in reads(p)), "DART address %s: DWC3 not read either (hard stop)" % label)
p, adt = machine(dart_adt=[(0x382f00000, 0x4000), (0x382f80000, 0x4000)])
check(go(p, adt)[0] == 0, "DART addresses found among the reg entries: accepted")
p, adt = machine(dart_adt=[(0x382f80000, 0x4000), (0x382f00000, 0x4000)])
check(go(p, adt)[0] == 0, "reg entry order does not matter")
for label, ctl, pk in (("ctl0 wrong address", 0, (0x382a80000, 0x4000)), ("ctl0 too small", 0, (0x382a84000, 0x20)),
                       ("ctl1 wrong address", 1, (0x502a80000, 0x4000)), ("ctl1 too small", 1, (0x502a84000, 0x10))):
    p, adt = machine(ctl=ctl, pipe_adt=pk)
    code, rep, txt = go(p, adt, ctl=ctl)
    check(code == 2 and rep["hard_stop"] and "M6 PIPE REFUSED" in txt and not any(inwin(a, e3.CTL[ctl]["pipe"], 0x100) for a in reads(p)), "pipehandler %s: refused, not read" % label)
p, adt = machine(caplen=0x42)
code, rep, txt = go(p, adt)
check("CAPLENGTH 0x42 implausible" in txt and rep["xhci"]["valid"] is False and code == 0, "CAPLENGTH not a multiple of 4: operational registers not read")
p, adt = machine(caplen=0x3c)
check(go(p, adt)[2].count("USBSTS") >= 1, "CAPLENGTH 0x3c (multiple of 4) is accepted")
# GHWPARAMS offsets and the hypothesis tag in the output
p, adt = machine()
code, rep, txt = go(p, adt)
rd = set(reads(p))
check(all(t0["dwc3"] + 0xc140 + 4 * i in rd for i in range(8)) and t0["dwc3"] + 0xc600 in rd and t0["dwc3"] + 0xc160 not in rd, "GHWPARAMS0..7 at 0xc140..0xc15c, GHWPARAMS8 at 0xc600, 0xc160 (GDBGFIFOSPACE) not read")
check("M5 DWC3 GHWPARAMS8 @0x3_8228_c600 = " in txt and "[offset: hypothesis]" in txt.split("GHWPARAMS8")[1].splitlines()[0], "GHWPARAMS8 row carries the hypothesis tag")
check("M5 DWC3 GSNPSID" in txt and "[offset: hypothesis]" not in [l for l in txt.splitlines() if "M5 DWC3 GSNPSID" in l][0], "verified offsets carry no hypothesis tag")
check(all("[offset: hypothesis]" in l for l in txt.splitlines() if l.startswith("M4 xHCI") and "@" in l and "[HW" in l), "every xHCI row carries the hypothesis tag")
check(all(r.get("hypothesis") for r in rep["rows"] if r["block"] == "xHCI") and not any(r.get("hypothesis") for r in rep["rows"] if r["block"] == "DART0"), "hypothesis flag in JSON rows")

# ---- 8. a fault stops the day
p, adt = machine(fault=[t0["dart"][0] + 0x60])
trail = []
code, rep, txt = go(p, adt, trail=trail.append)
check(code == 3 and "STOP:" in txt and "faulted" in txt, "fault: exit 3 and STOP")
check(p.log[-1] == ("guard", "OFF"), "fault: guard restored")
check(reads(p)[-1] == t0["dart"][0] + 0x60, "fault: nothing is read after the faulting register")
check(trail and trail[-1].startswith("[read] 0x3_82f0_0060 DART0 CONFIG"), "trail: the last announced register is the faulting one")
check(rep["exit"] == 3, "JSON records exit 3")

# ---- 9. M7 / M8
p, adt = machine(memmap=[("carveout", 0x100000000 - 0x4000000, 0x4000000)])
code, rep, txt = go(p, adt)
m7 = txt.split("== M7")[1].split("== M8")[0]
check("/arm-io/dart-usb0" in m7 and "/arm-io/usb-drd0" in m7 and "/arm-io/atc-phy0" in m7, "M7 lists the three nodes")
check("clock-gates" in m7 and "compatible" in m7 and "/child" in m7, "M7 lists properties and children")
check("<redacted" in m7 and "SECRET" not in m7, "M7 redacts identifying properties")
check("memory-map region below 4 GB: carveout" in txt, "M8 lists a region below 4 GB")
p, adt = machine(dram_base=0x80000000)
check("M8 RAM below 4 GB: YES" in go(p, adt)[2], "M8: dram-base below 4 GB -> YES")
p, adt = machine()
del adt.nodes["/chosen"]
check("M8 RAM below 4 GB: UNKNOWN" in go(p, adt)[2], "M8: no dram-base -> UNKNOWN, not NO")

# ---- 10. dry run: golden files, no proxy, no m1n1
for ctl in (0, 1):
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        rc = e3.main(["--ctl", str(ctl), "--dry-run"])
    gold = os.path.join(HERE, "testdata", "ehw3-dry-run-ctl%d.txt" % ctl)
    if os.environ.get("EHW3_UPDATE_GOLDEN"):
        open(gold, "w").write(buf.getvalue())
    check(rc == 0 and buf.getvalue() == open(gold).read(), "--dry-run ctl %d equals the golden file" % ctl)
check("m1n1" not in sys.modules, "m1n1 not imported in dry run")
check("0x5_02f0_0060" in buf.getvalue() and "0x3_82f0_0060" not in buf.getvalue(), "dry-run ctl1 plan uses the twin addresses only")
buf = io.StringIO()
with contextlib.redirect_stdout(buf):
    e3.main(["--dry-run", "--step", "M5"])
check("M5 DWC3 GSNPSID" in buf.getvalue() and "M1 DART" not in buf.getvalue() and "M0 power" in buf.getvalue(), "dry-run honours --step (M0 always present)")
try:
    with contextlib.redirect_stderr(io.StringIO()):
        e3.main(["--ctl", "2", "--dry-run"])
    check(False, "bad --ctl is a usage error")
except SystemExit as e:
    check(e.code == 2, "bad --ctl: usage error, exit 2")

# ---- 12. main() with a fake m1n1 package: JSON only after exit 0 or 2, never after a fault
import tempfile
import types


def run_main(proxy, adt, out):
    class G:
        SKIP, SILENT, OFF = 1, 2, 0
    m, pr, pu = types.ModuleType("m1n1"), types.ModuleType("m1n1.proxy"), types.ModuleType("m1n1.proxyutils")
    pr.GUARD, pr.UartInterface, pr.M1N1Proxy = G, (lambda: object()), (lambda i, debug=False: proxy)
    pu.bootstrap_port = lambda i, p: None
    pu.ProxyUtils = lambda p: types.SimpleNamespace(adt=adt)
    saved = {k: sys.modules.get(k) for k in ("m1n1", "m1n1.proxy", "m1n1.proxyutils")}
    sys.modules.update({"m1n1": m, "m1n1.proxy": pr, "m1n1.proxyutils": pu})
    try:
        with contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            return e3.main(["--ctl", "0", "--out", out])
    finally:
        for k, v in saved.items():
            if v is None:
                sys.modules.pop(k, None)
            else:
                sys.modules[k] = v


with tempfile.TemporaryDirectory() as td:
    for label, kw, want in (("ok", {}, 0), ("refused", dict(dart=False), 2), ("fault", dict(fault=[t0["dart"][0] + 0x60]), 3)):
        out = os.path.join(td, label + ".json")
        p, adt = machine(**kw)
        rc = run_main(p, adt, out)
        check(rc == want, "main exit code %d (%s)" % (want, label))
        check(os.path.exists(out) == (want in (0, 2)), "JSON %s after exit %d" % ("written" if want in (0, 2) else "NOT written", want))
        if want in (0, 2):
            check(json.load(open(out))["exit"] == want, "JSON of the %s run records exit %d" % (label, want))
        check(p.log[0][0] == "guard", "main: guard first (%s)" % label)

# ---- 11. source scan
tree = ast.parse(open(os.path.join(HERE, "ehw3.py")).read())
bad = []
for n in ast.walk(tree):
    if isinstance(n, ast.Call) and isinstance(n.func, ast.Attribute):
        a = n.func.attr
        if a.startswith(("write", "set32", "clear32", "mask32", "memcpy", "memset", "nvram", "kboot", "reboot", "smp", "iface", "writemem")):
            bad.append(a)
    if isinstance(n, (ast.Import, ast.ImportFrom)):
        mod = getattr(n, "module", None) or ""
        names = [x.name for x in n.names]
        if "setup" in mod.split(".") or "m1n1.setup" in names:
            bad.append("import " + mod)
check(not bad, "source: no write/NVRAM/setup calls %s" % bad)
check(open(os.path.join(HERE, "ehw3.py")).read().startswith("#!/usr/bin/env python3\n# SPDX-License-Identifier: MIT"), "SPDX MIT header")

# ---- the USB2 PHY blocks are never read by ehw3 (they sit behind usbport.py and ehw2.py --phy)
for c in (0, 1):
    p, adt = machine(ctl=c)
    go(p, adt, ctl=c)
    check(not any(b <= a < b + 0x4000 for a in reads(p) for b in (0x382a90000, 0x502a90000)), "ctl %d full run: zero reads in the USB2 PHY blocks" % c)

print("\n%s: %d failure(s)" % ("FAIL" if FAILED else "PASS", len(FAILED)))
sys.exit(1 if FAILED else 0)
