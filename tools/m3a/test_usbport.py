#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of usbport.py: fake proxy (with a model of the I2C controller) and fake ADT; no device, no m1n1 checkout.
Run: python3 -I tools/m3a/test_usbport.py   (USBPORT_UPDATE_GOLDEN=1 rewrites testdata/usbport-*.txt)
The I2C model reflects the same [hypothesis] register layout as the tool: it cannot show that the layout is right on an M1."""
import importlib.util
import io
import contextlib
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("usbport", os.path.join(HERE, "usbport.py"))
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)
e2 = u.e2

FAILED = []


def check(c, m):
    print(("ok   " if c else "FAIL ") + m)
    if not c:
        FAILED.append(m)


BASE = u.I2C0_BASE
CTL_FOUND = 0x00000873
CD_DATA = {0x03: b"APP ", 0x20: b"\x00", 0x1a: bytes([0x61, 0, 0x10, 0, 0, 0, 0, 0]), 0x3f: b"\x01\x00", 0x5f: b"\x01\x00\x00\x00"}


class FakeProxy:
    """read32, write32, set_exc_guard, get_exc_count and nothing else. mode: ok | nack | timeout | short."""

    def __init__(self, mem, mode="ok", smsta=u.ST_MTE, fault_at=(), fail_reg=None):
        self.mem, self.mode, self.st, self.fault_at, self.fail_reg = mem, mode, smsta, set(fault_at), fail_reg
        self.log, self.exc, self.tx, self.rx, self.ctl = [], 0, [], [], CTL_FOUND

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
        if a == BASE + u.I2C_SMSTA:
            return self.st | (u.ST_MRNE if self.rx else 0)
        if a == BASE + u.I2C_CTL:
            return self.ctl
        if a == BASE + u.I2C_MRXFIFO:
            return self.rx.pop(0) if self.rx else u.RX_EMPTY
        return self.mem.get(a, 0)

    def write32(self, a, v):
        self.log.append(("w", a, v))
        if a == BASE + u.I2C_SMSTA:
            self.st &= ~v
        elif a == BASE + u.I2C_CTL:
            self.ctl = v
            if v & (u.CTL_MTR | u.CTL_MRR):
                self.tx, self.rx = [], []
        elif a == BASE + u.I2C_MTXFIFO:
            self.tx.append(v)
            if v & u.TX_STOP:
                reg, n = self.tx[1], v & 0xff
                self.tx = []
                mode = self.mode if self.fail_reg in (None, reg) else "ok"
                if mode == "nack":
                    self.st |= u.ST_MTN | u.ST_XEN
                elif mode != "timeout":
                    d = CD_DATA[reg]
                    self.rx = ([len(d)] + list(d) + [0] * n)[:n]
                    if mode == "short":
                        self.rx = self.rx[:1]
                    self.st |= u.ST_XEN
        else:
            raise AssertionError("write outside the I2C controller: 0x%x" % a)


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


IDS = [(100, b"USB_DRD", 0x600), (102, b"ATC_PHY", 0x610), (103, b"I2C0_X", 0x620)]


def pmgr_node():
    devs = [(1, b"ANS2", 2, 0)] + [(i, nm, 0, k + 1) for k, (i, nm, _o) in enumerate(IDS)]
    dev = bytearray(0x30 * len(devs))
    for i, (id2, nm, addr_off, psidx) in enumerate(devs):
        b = i * 0x30
        dev[b + 3], dev[b + 0x0a], dev[b + 0x0b] = 5, addr_off, psidx
        dev[b + 0x1a:b + 0x1c] = id2.to_bytes(2, "little")
        dev[b + 0x20:b + 0x20 + len(nm)] = nm
    ps = b"".join(r.to_bytes(4, "little") + o.to_bytes(4, "little") + bytes(4) for r, o in [(0, 0x3e0)] + [(0, o) for _i, _n, o in IDS])
    return Node("/arm-io/pmgr", [(e2.PMGR0, 0x14000), (e2.PMGR1, 0x4000), (0x23b740000, 0x4000)], {"devices": bytes(dev), "ps-regs": ps})


def ps_of(name):
    k, off = e2.PS[name]
    return (e2.PMGR1 if k else e2.PMGR0) + off


def machine(ctl=1, off=(), i2c_reg=BASE, pipe=None, hpm=None, no_gate=(), **kw):
    """`off` = names of PMGR domains that read power-gated: a static PS name, or usb-drd / atc-phy / i2c-adt."""
    t = u.CTL[ctl]
    mem = {e2.PMGR0 + 0x3f0: 0xff}
    for nm in ("atc%d_common" % ctl, "atc%d_usb" % ctl, "atc%d_usb_aon" % ctl, "i2c0"):
        mem[ps_of(nm)] = 0 if nm in off else 0xff
    for key, o in (("usb-drd", 0x600), ("atc-phy", 0x610), ("i2c-adt", 0x620)):
        mem[e2.PMGR0 + o] = 0 if key in off else 0xff
    mem[t["usb2phy"] + 0x00] = 0x2
    mem[t["usb2phy"] + 0x08] = 0x008c0000
    mem[t["usb2phy"] + 0x1c] = 0x008c0813
    mem[t["pipe"] + 0x0c] = 0x22
    mem[t["pipe"] + 0x1c] = 0x1
    mem[t["pipe"] + 0x20] = 0x9332
    cg = lambda key, i: {} if key in no_gate else {"clock-gates": [i]}
    drd_regs = [(0x382280000 + ctl * 0x120000000, 0x100000), (0, 0), (0, 0), pipe or (t["pipe"], 0x4000)]
    nodes = [pmgr_node(),
             Node("/arm-io/usb-drd%d" % ctl, drd_regs, cg("usb-drd", 100)),
             Node("/arm-io/atc-phy%d" % ctl, [(0x383000000 + ctl * 0x180000000, 0x4000)], cg("atc-phy", 102)),
             Node("/arm-io/i2c0", [(i2c_reg, 0x4000)], cg("i2c0", 103))]
    if hpm is not None:
        nodes.append(Node("/arm-io/i2c0/hpm%d" % ctl, [], {"hpm-iic-addr": hpm}))
    return FakeProxy(mem, **kw), FakeAdt(nodes)


class Clock:
    def __init__(self, step=0.001):
        self.t, self.step = 0.0, step

    def __call__(self):
        self.t += self.step
        return self.t


def go(p, adt, ctl=1, cd=True, clock=None, trail=None):
    code, rep, lines = u.run(p, adt, ctl, cd, "SKIPSILENT", "OFF", None, trail, clock or Clock())
    return code, rep, "\n".join(lines) + "\n"


def writes(p):
    return [(x[1], x[2]) for x in p.log if x[0] == "w"]


def reads(p):
    return [x[1] for x in p.log if x[0] == "r"]


def writes_stay_in_i2c(p, label):
    check(all(a - BASE in (u.I2C_MTXFIFO, u.I2C_SMSTA, u.I2C_CTL) for a, _v in writes(p)), "%s: every write is MTXFIFO, SMSTA or CTL of I2C0" % label)


def i2c_reads(p):
    return [a for a in reads(p) if BASE <= a < BASE + 0x1000]


def golden(name, txt):
    path = os.path.join(HERE, "testdata", name)
    if os.environ.get("USBPORT_UPDATE_GOLDEN"):
        with open(path, "w") as f:
            f.write(txt)
    try:
        with open(path) as f:
            check(f.read() == txt, "golden " + name)
    except OSError as e:
        check(False, "golden %s: %s" % (name, e))


T = u.CTL[1]
PHY_ADDRS = [T["usb2phy"] + o for o, _ in u.USB2PHY_REGS] + [T["pipe"] + o for o, _ in u.PIPE_REGS]

# ---- I2C off by default
p, adt = machine()
code, rep, txt = go(p, adt, cd=False)
check(code == 0, "default: exit 0 (got %d)" % code)
check(not writes(p) and not i2c_reads(p), "default: no write at all and the I2C controller is not even read")
check(all(a in reads(p) for a in PHY_ADDRS), "default: the four PHY and three pipehandler words are read")
check(p.log[0] == ("guard", "SKIPSILENT") and p.log[-1] == ("guard", "OFF"), "guard set first, restored last")
check("sig_host" in txt and "data=2 clk=4" in txt and rep["cd3217"] == {}, "default: decode printed, no CD3217 data")
with contextlib.redirect_stdout(io.StringIO()) as buf:
    check(u.main(["--ctl", "1", "--dry-run"]) == 0, "main --dry-run exits 0")
check("CD3217: off" in buf.getvalue() and "MTXFIFO" not in buf.getvalue(), "main without --cd3217 plans no I2C")

# ---- the full run
p, adt = machine()
code, rep, txt = go(p, adt)
check(code == 0, "--cd3217: exit 0 (got %d)" % code)
writes_stay_in_i2c(p, "full run")
check(not [w for w in writes(p) if w[0] == BASE + u.I2C_CTL], "full run: CTL is never written when nothing fails")
tx = [v for a, v in writes(p) if a == BASE + u.I2C_MTXFIFO]
want = []
for reg, _n, n in u.CD_REGS:
    want += [0x17e, reg, 0x17f, 0x600 | (n + 1)]
check(tx == want, "full run: exactly address, register, address+read, read-count-stop for each listed register")
check(all(v == u.ST_XEN for a, v in writes(p) if a == BASE + u.I2C_SMSTA), "full run: only XEN is cleared")
check(p.ctl == CTL_FOUND and p.st == u.ST_MTE and not p.tx and not p.rx, "full run: controller left as found")
check("data=41505020" in txt and "ascii='APP '" in txt and "power=source data=host(DFP) vbus=1" in txt, "raw bytes and hypothesis decode printed")
golden("usbport-fake-ctl1.txt", txt)
p0, adt0 = machine(ctl=0)
code, _r, _t = go(p0, adt0, ctl=0)
check(code == 0 and [v for a, v in writes(p0) if a == BASE][0] == 0x170, "ctl 0 addresses hpm0 (0x38)")
for ctl in (0, 1):
    with contextlib.redirect_stdout(io.StringIO()) as buf:
        u.main(["--ctl", str(ctl), "--cd3217", "--dry-run"])
    golden("usbport-dry-run-ctl%d.txt" % ctl, buf.getvalue())

# a status register that already has XEN set: cleared before the read, left set afterwards
p, adt = machine(smsta=u.ST_MTE | u.ST_XEN)
code, _r, _t = go(p, adt)
check(code == 0 and p.st == u.ST_MTE | u.ST_XEN, "XEN found set: still set at exit")

# ---- refusal when a gate is off
for off in ("atc1_common", "atc1_usb", "atc1_usb_aon", "usb-drd", "atc-phy"):
    p, adt = machine(off=(off,))
    code, rep, txt = go(p, adt, cd=False)
    check(code == 2 and "PHY REFUSED" in txt and not any(a in reads(p) for a in PHY_ADDRS), "%s off: PHY and pipehandler not read" % off)
for off in ("i2c0", "i2c-adt"):
    p, adt = machine(off=(off,))
    code, rep, txt = go(p, adt)
    check(code == 2 and "CD3217 REFUSED" in txt and not i2c_reads(p) and not writes(p), "%s off: I2C0 neither read nor written" % off)
    check(all(a in reads(p) for a in PHY_ADDRS), "%s off: the PHY part still runs" % off)
p, adt = machine(no_gate=("i2c0",))
code, _r, txt = go(p, adt)
check(code == 2 and "not derivable" in txt and not i2c_reads(p), "i2c0 gate not derivable: refused")
p, adt = machine(i2c_reg=0x235014000)
code, _r, txt = go(p, adt)
check(code == 2 and not i2c_reads(p) and not writes(p), "ADT i2c0 address differs: refused")
p, adt = machine(pipe=(0x502a88000, 0x4000))
code, _r, _t = go(p, adt, cd=False)
check(code == 2 and not any(a in reads(p) for a in PHY_ADDRS), "ADT pipehandler differs: refused")
p, adt = machine(hpm=0x38)
code, _r, txt = go(p, adt)
check(code == 2 and "hpm-iic-addr" in txt and not writes(p), "ADT hpm address differs: refused")

# ---- busy bus
for label, st in (("XIP", u.ST_MTE | u.ST_XIP), ("JAM", u.ST_MTE | u.ST_JAM), ("old NACK", u.ST_MTE | u.ST_MTN),
                  ("RX not empty", u.ST_MTE | u.ST_MRNE), ("TX not empty", 0)):
    p, adt = machine(smsta=st)
    code, _r, txt = go(p, adt)
    check(code == 2 and "not idle" in txt and not writes(p) and BASE + u.I2C_MRXFIFO not in reads(p), "busy (%s): refused, nothing written" % label)

# ---- failures: NACK, time-out, short read
for mode, word in (("nack", "NACK"), ("timeout", "time-out"), ("short", "short read")):
    p, adt = machine(mode=mode, fail_reg=0x1a)
    code, rep, txt = go(p, adt)
    check(code == 3 and word in txt and "STOP" in txt, "%s: exit 3 (got %d)" % (mode, code))
    writes_stay_in_i2c(p, mode)
    tx = [v for a, v in writes(p) if a == BASE + u.I2C_MTXFIFO]
    check(len(tx) == 12 and tx.count(0x1a) == 1, "%s: no retry and no later register" % mode)
    check([v for a, v in writes(p) if a == BASE + u.I2C_CTL] == [CTL_FOUND | u.CTL_MTR | u.CTL_MRR, CTL_FOUND], "%s: one flush, CTL restored" % mode)
    check(p.ctl == CTL_FOUND and p.st == u.ST_MTE and not p.rx, "%s: controller left as found" % mode)
    check(p.log[-1] == ("guard", "OFF"), "%s: guard restored" % mode)
for label, clk, limit in (("poll count", Clock(0.0), u.POLL_MAX), ("wall clock", Clock(0.1), 4)):
    p, adt = machine(mode="timeout")
    code, _r, _t = go(p, adt, clock=clk)
    polls = sum(1 for a in reads(p) if a == BASE + u.I2C_SMSTA)
    check(code == 3 and polls <= limit + 5, "time-out bounded by %s (%d SMSTA reads)" % (label, polls))

# ---- a faulting read stops; no recovery write after a fault
p, adt = machine(fault_at=(BASE + u.I2C_MRXFIFO,))
code, _r, txt = go(p, adt)
check(code == 3 and "faulted" in txt and not [w for w in writes(p) if w[0] == BASE + u.I2C_CTL], "fault: exit 3, no further write")


# ---- the allow-list
def forbidden(f):
    try:
        f()
    except u.Forbidden:
        return True
    return False


p, adt = machine()
a = u.Access(1, True)
g = u.GuardedProxy(p, a)
check(forbidden(lambda: g.read32(BASE + u.I2C_SMSTA)), "I2C not readable before the power check arms it")
a.i2c_armed, a.ctl_found = True, CTL_FOUND
for label, f in (("read of MTXFIFO", lambda: g.read32(BASE)), ("read of the other port's PHY", lambda: g.read32(u.CTL[0]["usb2phy"])),
                 ("read of an unlisted PHY word", lambda: g.read32(T["usb2phy"] + 0x0c)),
                 ("PHY write", lambda: g.write32(T["usb2phy"], 1)), ("PMGR write", lambda: g.write32(ps_of("i2c0"), 0xf)),
                 ("IMASK write", lambda: g.write32(BASE + 0x18, 1)), ("unplanned MTXFIFO write", lambda: g.write32(BASE, 0x17e)),
                 ("CTL of another value", lambda: g.write32(BASE + u.I2C_CTL, 0)), ("SMSTA status bit", lambda: g.write32(BASE + u.I2C_SMSTA, u.ST_MTE)),
                 ("CMD1 register", lambda: a.begin(0x3f, 0x08, 4)), ("another device", lambda: a.begin(0x38, 0x1a, 8)),
                 ("PS outside PMGR", lambda: a.allow_ps(0x235010000)), ("other proxy method", lambda: g.memcpy32),
                 ("write64", lambda: g.write64)):
    check(forbidden(f), "allow-list refuses: " + label)
a.begin(0x3f, 0x1a, 8)
g.write32(BASE, 0x17e)
check(forbidden(lambda: g.write32(BASE, 0x55)), "allow-list refuses a data byte in place of the register address")
g.write32(BASE, 0x1a)
g.write32(BASE, 0x17f)
g.write32(BASE, 0x609)
check(forbidden(lambda: g.write32(BASE, 0x00)), "allow-list refuses a fifth word (register data)")
check(len(writes(p)) == 4, "nothing refused reached the proxy")
off = u.Access(1, False)
off.i2c_armed = True
check(forbidden(lambda: off.check("r", BASE + u.I2C_SMSTA)), "without --cd3217 the I2C controller stays closed")

# ---- trail: every write is announced before it is sent
p, adt = machine()
seen = []
go(p, adt, trail=seen.append)
check(sum(s.startswith("[write]") for s in seen) == len(writes(p)), "one stderr line per write")

print("%d failed" % len(FAILED))
sys.exit(1 if FAILED else 0)
