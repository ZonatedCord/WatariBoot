#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of ehw4.py (watari-spi-kbd gate G1): fake proxy + SYNTHETIC ADT, no device, no m1n1 checkout.
Run: python3 -I tools/m3a/test_ehw4.py

The fixture is invented, except four non-identifying facts: spi3 at 0x23510c000+0x4000, its compatible "spi-1,spimc", its single
clock-gate 52 [verified: ehw2 run on the M1, 2026-11-17] and the AP pin-controller address of re/m3b-inherited-state.md 5.4. Every
phandle, pin number, interrupt number, clock id, frequency, nub address and the "serial number" are made up."""
import ast
import contextlib
import importlib.util
import io
import os
import struct
import sys
import tempfile
import types

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("ehw4", os.path.join(HERE, "ehw4.py"))
e4 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(e4)
e2, e3 = e4.e2, e4.e3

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
        return self.mem.get(a, 0x000000ff)          # ACTIVE, as the M1's spi3 word read on 2026-11-17

    def reads(self):
        return [x[1] for x in self.log if x[0] == "r"]


class Cont(dict):
    __getattr__ = dict.__getitem__


class DevType:
    def build(self, v):
        b = bytearray()
        for c in v:
            d = bytearray(0x30)
            d[0], d[3], d[0x0a], d[0x0b] = c.flags, 5, 0, c.psidx
            struct.pack_into("<HH", d, 4, *c.parents)
            struct.pack_into("<H", d, 0x1a, c.id2)
            d[0x20:0x20 + len(c.name)] = c.name
            b += d
        return bytes(b)


class PsType:
    def build(self, v):
        return b"".join(struct.pack("<III", c.ridx, c.roff, 0) for c in v)


class Node:
    def __init__(self, path, regs=(), props=None, kids=()):
        self._path, self.name = path, path.rstrip("/").split("/")[-1]
        self._regs, self._children = list(regs), list(kids)
        self._properties = dict(props or {})
        if self._regs:
            self._properties.setdefault("reg", [0] * len(self._regs))

    def get_reg(self, i):
        return self._regs[i]


class Adt:
    def __init__(self, nodes):
        self.nodes = {n._path: n for n in nodes}

    def __getitem__(self, p):
        return self.nodes[p]

    def walk_tree(self):
        return iter(self.nodes.values())


def u32(*w):
    return b"".join(struct.pack("<I", x) for x in w)


def four(s):
    return int.from_bytes(s.encode(), "big")


PH_AP, PH_NUB, PH_AIC = 0x11, 0x12, 0x13
# PMGR devices: id, name, flags, parents, ps-register offset. 52 = spi3 (id from the M1), its parent 40 = spi_p; the offsets of the real
# devices are those of ehw2.PS. 60 = a virtual device standing for two real parents, 61 = a gate for the nub controller.
PSDEV = [(1, b"ANS2", 0, (), 0x3f0), (40, b"SPI_P", 0, (), 0x218), (52, b"SPI3", 0, (40,), 0x258), (30, b"GPIO", 0, (), 0x130),
         (60, b"SPI_V", 0x10, (52, 41), 0), (41, b"SIO_EXTRA", 0, (), 0x300), (61, b"NUB_GPIO", 0, (), 0x308)]
A = {n: e2.PMGR0 + e2.PS[n][1] for n in ("sio", "sio_cpu", "spi_p", "spi3", "gpio")}
EXTRA, NUBPS = e2.PMGR0 + 0x300, e2.PMGR0 + 0x308
SERIAL = "SYNTHETIC-NOT-A-SERIAL-0000"
NUB_ADDR = 0x23d1f0000                              # invented


def adt(parsed=True, spi_gates=(52,), spi_addr=e4.SPI3_ADDR, ap_addr=e4.PINCTRL_AP_ADDR, ipd=True, spi=True, bad_table=False,
        function_parsed=False, clock_ids=True,
        nub=True, nub_gated=True, kid_extra=None):
    devs = [Cont(flags=f, psidx=i, id2=did, name=nm, parents=tuple(list(par) + [0] * (2 - len(par))))
            for i, (did, nm, f, par, _off) in enumerate(PSDEV)]
    ent = [Cont(ridx=0, roff=off) for _d, _n, _f, _p, off in PSDEV]
    if bad_table:
        ent[0] = Cont(ridx=0, roff=0x3f8)                   # ANS2 cross-check fails
    pm = Node("/arm-io/pmgr", [(e2.PMGR0, 0x8c000), (e2.PMGR1, 0x74000)])
    if parsed:
        pm._properties.update({"devices": devs, "ps-regs": ent})
        pm._types = {"devices": (DevType(),), "ps-regs": (PsType(),)}
    else:
        pm._properties.update({"devices": DevType().build(devs), "ps-regs": PsType().build(ent)})

    if function_parsed:
        en = Cont(phandle=PH_AP, name="GPIO", args=[195, 1])
    else:
        en = u32(PH_AP, four("GPIO"), 195, 1)
    kid_props = {"compatible": ["ipd-synthetic"], "function-enable": en, "function-ready": u32(PH_NUB, four("GPIO"), 13, 0),
                 "interrupts": [13], "interrupt-parent": u32(PH_NUB), "AAPL,phandle": 0x40, "serial-number": SERIAL.encode(),
                 "kblang-calibration": b"\x01\x00\x00\x00", "trackpad-calibration": bytes(range(256))}
    kid_props.update(kid_extra or {})
    kid_props = {k: v for k, v in kid_props.items() if v is not None}
    kids = [Node("/arm-io/spi3/ipd", [], kid_props)] if ipd else []
    sp = {"compatible": ["spi-1,spimc"], "interrupts": [617], "clock-gates": list(spi_gates) if parsed else u32(*spi_gates), "AAPL,phandle": 0x41}
    if clock_ids:
        sp["clock-ids"] = u32(0x102)
    nodes = [Node("/arm-io", [], {"clock-frequencies": u32(24000000, 100000000, 120000000, 48000000)}), pm,
             Node("/arm-io/gpio", [(ap_addr, 0x100000)], {"compatible": ["gpio,synthetic"], "clock-gates": [30], "interrupts": [190, 191], "AAPL,phandle": PH_AP}),
             Node("/arm-io/nub-gpio", [(NUB_ADDR, 0x4000)], {"compatible": ["gpio,synthetic"], "clock-gates": [61], "interrupts": [330, 331], "AAPL,phandle": PH_NUB}),
             Node("/arm-io/aop-gpio", [(0x24a820000, 0x4000)], {"compatible": ["gpio,synthetic"], "clock-gates": [99], "AAPL,phandle": PH_AIC}),
             Node("/options", [], {"boot-args": b"secretvalue\0", "other": 1})]
    if spi:
        nodes += [Node("/arm-io/spi3", [(spi_addr, 0x4000)], sp, kids)] + kids
    if not nub:
        nodes = [n for n in nodes if n.name != "nub-gpio"]
    for n in nodes:
        if n.name == "nub-gpio" and not nub_gated:
            del n._properties["clock-gates"]
    return Adt(nodes)


def go(a=None, mem=None, steps=None, fault=()):
    p = FakeProxy(mem or {}, fault)
    code, lines, R = e4.run(e3.ReadOnlyProxy(p), a or adt(), steps or list(e4.STEP_ORDER), "SKIP", "OFF", None)
    return code, "\n".join(lines), p, R


def in_pmgr(addrs):
    return all(e2.PMGR0 <= a < e2.PMGR0 + 0x8c000 for a in addrs)


def table(R, field):
    return [(v, t) for _s, f, v, t in R.table if f == field]


# ---- a good run, both property shapes
for parsed in (True, False):
    code, text, p, R = go(adt(parsed=parsed))
    shape = "parsed" if parsed else "raw"
    check(code == 0, "%s ADT, all ACTIVE: exit 0" % shape)
    check(sorted(p.reads()) == sorted(list(A.values()) + [NUBPS]), "%s: reads are exactly the PMGR words of the plan, each once (%d)" % (shape, len(p.reads())))
    check(in_pmgr(p.reads()), "%s: no read outside the main PMGR window (no spi3 or pin register)" % shape)
    check(p.log[0] == ("guard", "SKIP") and p.log[-1] == ("guard", "OFF"), "%s: guard set before the first read, OFF at exit" % shape)
    check(R.mask == 0xf, "%s: powered mask 0xf" % shape)
code, text, p, R = go()
check(table(R, "spi3 reg") == [("0x2_3510_c000+0x4000", "HW")], "spi3 reg in the table with [HW]")
check(table(R, "spi3 interrupts (in order)") == [("617", "HW")] and table(R, "gpio interrupts (in order)") == [("190, 191", "HW")], "interrupts listed in order")
check(table(R, "spi3 compatible") == [("spi-1,spimc", "HW")], "spi3 compatible")
en = table(R, "spi3/ipd function-enable")
check(en and "controller /arm-io/gpio" in en[0][0] and "tag GPIO" in en[0][0] and "0xc3" in en[0][0] and en[0][1] == "hypothesis",
      "GPIO function property resolved to its controller and pin, tagged hypothesis")
check("controller /arm-io/nub-gpio" in table(R, "spi3/ipd function-ready")[0][0], "second reference resolved to the nub controller")
check(table(R, "spi3/ipd interrupt-parent") == [("/arm-io/nub-gpio", "HW")], "interrupt-parent resolved")
check(table(R, "spi3/ipd kblang-calibration") and "01000000" in table(R, "spi3/ipd kblang-calibration")[0][0], "layout property reported")
check(table(R, "reference clock candidate (clock id 0x102)") == [("120000000 Hz", "hypothesis")], "A5 candidate from clock-ids, tagged hypothesis")
check(table(R, "dockchannel-mtp") == [("no dockchannel-mtp node", "HW")], "A4 dockchannel-mtp absent")
check("== G1 table" in text and "[HW]" in text, "the G1 table is printed")
check(SERIAL not in text and SERIAL.encode().hex() not in text and "secretvalue" not in text and b"secretvalue".hex() not in text,
      "no serial number and no /options value in the report")
check("<256 bytes, not printed>" in text, "long blob printed as its length only")
check(all("aop-gpio" not in f for _s, f, _v, _t in R.table if _s == "A1"), "a gpio node spi3 does not use is not gate-checked")
code, text, p, R = go(adt(function_parsed=True))
check("controller /arm-io/gpio" in table(R, "spi3/ipd function-enable")[0][0], "parsed (Container) function property also decoded")
code, text, p, R = go(adt(clock_ids=False))
check(code == 0 and table(R, "reference clock candidate") == [("none", "MISSING")], "no clock-ids: clock MISSING, not guessed")

# ---- power guard
for name, addr in A.items():
    code, text, p, R = go(mem={addr: 0x00000044})
    check(code == 2 and "NOT-ACTIVE" in text and "0x00000044" in text and in_pmgr(p.reads()), "%s not ACTIVE: exit 2, PS word printed, only PMGR read" % name)
code, text, p, R = go(mem={A["spi3"]: 0x44})
check(R.mask == 0xe, "spi3 off: mask 0xe")
code, text, p, R = go(mem={A["spi3"]: 0xff | (1 << 11)})
check(code == 2, "PARENT_OFF set counts as not ACTIVE")
code, text, p, R = go(mem={NUBPS: 0x44})
check(code == 2 and R.mask == 0x7, "nub pin controller gate off: pinctrl bit cleared, exit 2")
# a virtual gate resolves to ALL its real ancestors
code, text, p, R = go(adt(spi_gates=(60,)))
check(code == 0 and EXTRA in p.reads() and A["spi_p"] in p.reads(), "virtual clock-gate: every real ancestor read")
code, text, p, R = go(adt(spi_gates=(60,)), mem={EXTRA: 0x44})
check(code == 2 and R.mask == 0xe, "virtual clock-gate with one ancestor off: spi3 refused")
code, text, p, R = go(adt(spi_gates=(77,)))
check(code == 2 and "not in the table" in text, "gate that cannot be resolved: exit 2")

# ---- hard stops: not a single hardware read, ADT steps still run
for label, kw in (("spi3 ADT address differs", dict(spi_addr=0x23511c000)), ("AP pin controller address differs", dict(ap_addr=0x23c200000)),
                  ("spi3 missing", dict(spi=False)), ("PMGR table untrusted", dict(bad_table=True))):
    code, text, p, R = go(adt(**kw))
    check(code == 2 and p.log == [] and "HARD STOP" in text and "== A4" in text, "%s: exit 2, no proxy call at all, ADT steps still run" % label)
code, text, p, R = go(adt(ipd=False))
check(code == 2 and "no ipd child" in text, "ipd missing: exit 2 (incomplete table)")

# ---- ADT-only selection touches nothing
code, text, p, R = go(steps=["A2", "A3", "A4", "A5"])
check(code == 0 and p.log == [] and "steps not run: A1" in text, "A2..A5 only: zero proxy calls, A0 still runs")
code, text, p, R = go(steps=["A1"])
check(code == 0 and len(p.reads()) == 6 and "== A2" not in text, "A1 only: the same PMGR reads")

# ---- a fault stops the day
code, text, p, R = go(fault=(A["spi_p"],))
check(code == 3 and p.reads()[-1] == A["spi_p"] and p.log[-1] == ("guard", "OFF") and "STOP in step A1" in text and "== A2" not in text and "== G1 table" in text,
      "faulting read: exit 3, nothing after it, guard restored")

# ---- pin controllers that cannot be resolved are never silently skipped
for label, kw, needle in (
        ("nub node missing", dict(nub=False), "no nub-gpio node"),
        ("unknown phandle", dict(kid_extra={"function-ready": u32(0x99, four("GPIO"), 13, 0)}), "phandle 0x99 names no node"),
        ("undecodable reference", dict(kid_extra={"function-ready": b"\x01\x02\x03"}), "function-ready cannot be decoded"),
        ("GPIO reference to a node that is no pin controller", dict(kid_extra={"function-ready": u32(0x41, four("GPIO"), 1)}), "not recognised"),
        ("no reference at all", dict(kid_extra={"function-enable": None, "function-ready": None, "interrupt-parent": None}), "no GPIO reference"),
        ("unknown interrupt-parent", dict(kid_extra={"interrupt-parent": u32(0x98)}), "phandle 0x98 names no node")):
    code, text, p, R = go(adt(**kw), steps=["A1"])
    check(code == 2 and R.mask == 0x7 and needle in text and table(R, "block pin controllers") == [("NOT-VERIFIED", "HW")],
          "%s: exit 2, pinctrl bit cleared" % label)
code, text, p, R = go(adt(nub_gated=False))
mrow = [t for _s, f, _v, t in R.table if f.startswith("powered mask")]
check(code == 0 and R.mask == 0xf and mrow == ["hypothesis"] and table(R, "block pin controllers") == [("ACTIVE", "hypothesis")],
      "a gate assumed always-on: mask and pin block tagged hypothesis")
code, text, p, R = go()
check([t for _s, f, _v, t in R.table if f.startswith("powered mask")] == ["HW"], "nothing assumed: mask tagged HW")

# ---- golden output (TEST-STRATEGY 4.5); regenerate with EHW4_UPDATE_GOLDEN=1
gold = os.path.join(HERE, "testdata", "ehw4-golden.txt")
text = go()[1] + "\n"
if os.environ.get("EHW4_UPDATE_GOLDEN"):
    with open(gold, "w") as f:
        f.write(text)
check(text == open(gold).read(), "full report on the synthetic ADT equals testdata/ehw4-golden.txt")

# ---- main() with a fake m1n1: device name redacted, failures after the connection are exit 3, exit 1 is connection only
DEV = "/dev/cu.usbmodemTESTSERIAL0001"


def fake_m1n1(open_error=None, read_error=None, off_error=None):
    class Proxy(FakeProxy):
        def __init__(self, _iface, debug=False):
            super().__init__({})

        def set_exc_guard(self, mode):
            if mode == 0 and off_error:
                raise off_error

        def read32(self, a):
            if read_error and a == A["spi_p"]:
                raise read_error
            return super().read32(a)

    def uart():
        if open_error:
            raise open_error
    mods = {"m1n1": types.ModuleType("m1n1"), "m1n1.proxy": types.ModuleType("m1n1.proxy"), "m1n1.proxyutils": types.ModuleType("m1n1.proxyutils")}
    mods["m1n1.proxy"].__dict__.update(UartInterface=uart, M1N1Proxy=Proxy, GUARD=types.SimpleNamespace(OFF=0, SKIP=1, SILENT=2))
    mods["m1n1.proxyutils"].__dict__.update(bootstrap_port=lambda i, p: None, ProxyUtils=lambda p: types.SimpleNamespace(adt=adt()))
    return mods


def run_main(mods, argv=()):
    o, e = io.StringIO(), io.StringIO()
    sys.modules.update(mods)
    try:
        with contextlib.redirect_stdout(o), contextlib.redirect_stderr(e):
            rc = e4.main(list(argv))
    finally:
        for k in mods:
            del sys.modules[k]
    return rc, o.getvalue() + e.getvalue()


rc, t = run_main(fake_m1n1(open_error=OSError("could not open port %s: busy" % DEV)))
check(rc == 1 and "TESTSERIAL" not in t and "/dev/cu.<redacted>" in t, "connection error: exit 1, device name redacted")
rc, t = run_main(fake_m1n1(read_error=TimeoutError("timeout on %s" % DEV), off_error=TimeoutError("still dead %s" % DEV)))
check(rc == 3 and "TESTSERIAL" not in t, "read timeout then dead link: exit 3, device name redacted (traceback included)")
check("== G1 table" in t and "register read last: %s PS static spi_p" % e3.fmt_addr(A["spi_p"]) in t and "guard was not restored" in t
      and "PMGR base" in t, "read timeout: table so far and last read printed, failed guard restore reported")
rc, t = run_main(fake_m1n1(off_error=TimeoutError(DEV)))
check(rc == 3 and "TESTSERIAL" not in t, "guard restore fails after a good run: exit 3")
rc, t = run_main(fake_m1n1())
check(rc == 0, "fake m1n1, all well: exit 0")
real_run = e4.run


def boom(*_a, **_k):
    raise RuntimeError("bug near /dev/tty.usbmodemTESTSERIAL0001")


e4.run = boom
rc, t = run_main(fake_m1n1())
e4.run = real_run
check(rc == 3 and "Traceback" in t and "TESTSERIAL" not in t and "/dev/tty.<redacted>" in t, "unexpected exception: exit 3, redacted traceback")
rc, t = run_main({}, ["--dry-run", "--out", "/nonexistent-dir/x"])
check(rc == 2, "--out that cannot be opened: exit 2, not 1")

# ---- the wrapper and the source
w = e3.ReadOnlyProxy(FakeProxy({}))
for m in ("write32", "write64", "set32", "clear32", "mask32", "memcpy32"):
    try:
        getattr(w, m)
        check(False, "proxy wrapper lets %s through" % m)
    except e3.WriteForbidden:
        pass
check(True, "the proxy wrapper refuses every write method")
src = open(os.path.join(HERE, "ehw4.py")).read()
check(not any(x in src for x in (".write", "write8", "write16", "write32", "write64", "writemem", "set32", "set64", "clear32", "clear64",
                                 "mask32", "mask64", "memcpy", "memset", ".msr(")), "ehw4.py source has no write call")
calls = {n.func.attr if isinstance(n.func, ast.Attribute) else getattr(n.func, "id", "") for n in ast.walk(ast.parse(src)) if isinstance(n, ast.Call)}
check(not [c for c in calls if any(c.startswith(x) for x in ("write", "set32", "set64", "clear", "mask32", "mask64", "memcpy", "memset"))],
      "no write-like call in the syntax tree")
imports = [n for n in ast.walk(ast.parse(src)) if isinstance(n, (ast.Import, ast.ImportFrom))]
check(not any("m1n1.setup" in (getattr(n, "module", "") or "") or any("m1n1.setup" in al.name for al in n.names) for n in imports), "m1n1.setup is never imported")

# ---- command line
buf = io.StringIO()
with contextlib.redirect_stdout(buf):
    rc = e4.main(["--dry-run"])
d = buf.getvalue()
check(rc == 0 and all(s in d for s in ("A0", "A1", "A2", "A3", "A4", "A5")) and "m1n1" not in sys.modules, "--dry-run prints the plan and imports no m1n1")
buf = io.StringIO()
with tempfile.TemporaryDirectory() as td, contextlib.redirect_stdout(buf):
    f = os.path.join(td, "out.txt")
    rc = e4.main(["--dry-run", "--step", "A2", "--out", f])
    saved = open(f).read()
check(rc == 0 and saved == buf.getvalue() and "A1 read32" not in saved, "--out saves the report; --step A2 plans no hardware read")
with contextlib.redirect_stderr(io.StringIO()):
    try:
        e4.main(["--step", "A9"])
        check(False, "unknown step accepted")
    except SystemExit as e:
        check(e.code == 2, "unknown step: exit 2")
    rc = e4.main(["--step", "A0"])
check(rc == 1, "no m1n1 available: exit 1")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
