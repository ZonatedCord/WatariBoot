#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""USB port state of ONE M1 USB-C port over the m1n1 proxy, before the jump (F-56, docs/adr/draft-usb-port-reads.md).

Default: read-only MMIO of the USB2 PHY (4 words) and the pipehandler (3 words), after the PMGR power check.
With --cd3217 (OFF by default): also reads a closed list of CD3217 status registers over I2C0. An I2C read is not passive: it writes
the I2C controller and puts the device address and the register address on the bus. The only writes are to MTXFIFO and SMSTA, plus
CTL (FIFO flush and restore) after a failed transaction. No CD3217 register data, no 4CC command, no PHY, PMGR or power write.
Every proxy access goes through Access.check (the one closed allow-list). The m1n1 proxyclient's own I2C class is not used (ADR).
Running it on the M1 needs Marco's yes that day; this file approves nothing.

Gate reuse: ehw3.gate_entries (ehw2.resolve_node_gates) as usb_power.py does; every gate must read ACTIVE or the block is refused.
Exit codes (as ehw3.py): 0 done; 1 no proxy; 2 refused (gate, address, busy bus) or usage; 3 faulted read, NACK or time-out: stop,
do not retry. Text on stdout is the primary record; --out writes JSON after exit 0 or 2 only.
Usage: python3 usbport.py --ctl 0|1 [--cd3217] [--out FILE] ; python3 usbport.py --ctl 1 --cd3217 --dry-run   (no proxy at all)
"""
import argparse
import importlib.util
import json
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


e3 = _load("ehw3")
e2 = e3.e2
fmt = e3.fmt_addr

# ---- closed address tables. Bases [verified: re/m3b-usb-display-windows.md 2.2 (asahi t8103.dtsi), 2.3] ----
CTL = {0: {"usb2phy": 0x382a90000, "pipe": 0x382a84000, "i2c": 0x38},
       1: {"usb2phy": 0x502a90000, "pipe": 0x502a84000, "i2c": 0x3f}}      # port <-> hpm0/hpm1 pairing: [hypothesis]
# offsets [verified: re/m3b-inherited-state.md 4.2, the words m1n1 usb_init writes]; names [hypothesis: Linux atc.c, from memory]
USB2PHY_REGS = [(0x00, "USB2PHY_USBCTL"), (0x04, "USB2PHY_CTL"), (0x08, "USB2PHY_SIG"), (0x1c, "USB2PHY_MISCTUNE")]
PIPE_REGS = [(o, n) for o, n, _l in e3.PIPE_REGS]
# I2C0 controller: base and layout are those of the PASemi controller as Linux i2c-pasemi drives it [hypothesis: from memory, not
# re-read]. A wrong base is caught by the ADT agreement check.
I2C0_BASE = 0x235010000
I2C_MTXFIFO, I2C_MRXFIFO, I2C_SMSTA, I2C_CTL = 0x00, 0x04, 0x14, 0x1c
TX_START, TX_STOP, TX_READ = 1 << 8, 1 << 9, 1 << 10
RX_EMPTY = 1 << 8
ST_XIP, ST_XEN, ST_JMD, ST_JAM, ST_MTO, ST_MTA, ST_MTN = (1 << 28, 1 << 27, 1 << 25, 1 << 24, 1 << 23, 1 << 22, 1 << 21)
ST_MRNE, ST_MTE = 1 << 19, 1 << 16
ST_ERRORS = ST_JMD | ST_JAM | ST_MTO | ST_MTA | ST_MTN
ST_CLEARABLE = ST_XEN | ST_ERRORS
CTL_MTR, CTL_MRR = 1 << 9, 1 << 10
# CD3217 status registers, (address, name, data bytes): TPS6598x host interface [hypothesis: Linux tipd driver and TI TRM, from memory]
CD_REGS = [(0x03, "MODE", 4), (0x20, "SYSTEM_POWER_STATE", 1), (0x1a, "STATUS", 8), (0x3f, "POWER_STATUS", 2), (0x5f, "DATA_STATUS", 4)]

POLL_MAX = 200          # SMSTA reads per transaction
POLL_SECONDS = 0.25     # and a wall-clock bound, whichever comes first


class Forbidden(Exception):
    """An access outside the allow-list. Never caught by the tool."""


class Refused(Exception):
    """A part is refused before it touches anything (exit 2)."""


class BusError(Exception):
    """NACK, time-out or short read (exit 3)."""


class Access:
    """The closed allow-list. check() is the only place that says yes; the proxy wrapper calls it for every read and write."""

    def __init__(self, ctl, cd3217):
        t = CTL[ctl]
        self.ctl, self.cd3217 = ctl, cd3217
        self.mmio = {t["usb2phy"] + o for o, _ in USB2PHY_REGS} | {t["pipe"] + o for o, _ in PIPE_REGS}
        self.ps = set()
        self.i2c_armed = False      # set only after the I2C power gates read ACTIVE
        self.tx_expect = []         # the exact MTXFIFO words of the transaction in progress
        self.ctl_found = None       # I2C CTL as found

    def allow_ps(self, addr):
        if addr % 4 or not (e2.PMGR0 <= addr < e2.PMGR0 + 0x14000 or e2.PMGR1 <= addr < e2.PMGR1 + 0x4000):
            raise Forbidden("PS address %s is outside the PMGR windows" % fmt(addr))
        self.ps.add(addr)

    def begin(self, dev, reg, nbytes):
        """Plan one register read: write the register address, repeated start, read count byte + data, stop."""
        if dev != CTL[self.ctl]["i2c"] or (reg, nbytes) not in [(r, n) for r, _, n in CD_REGS]:
            raise Forbidden("I2C read of device 0x%02x register 0x%02x (%d bytes) is not in the list" % (dev, reg, nbytes))
        self.tx_expect = [TX_START | dev << 1, reg, TX_START | dev << 1 | 1, TX_READ | TX_STOP | (nbytes + 1)]
        return list(self.tx_expect)

    def check(self, kind, addr, value=None):
        i2c = self.cd3217 and self.i2c_armed
        if kind == "r":
            if addr in self.mmio or addr in self.ps:
                return
            if i2c and addr - I2C0_BASE in (I2C_MRXFIFO, I2C_SMSTA, I2C_CTL):
                return
        elif kind == "w" and i2c:
            off = addr - I2C0_BASE
            if off == I2C_MTXFIFO and self.tx_expect and value == self.tx_expect[0]:
                self.tx_expect.pop(0)
                return
            if off == I2C_SMSTA and value and not value & ~ST_CLEARABLE:
                return
            if off == I2C_CTL and self.ctl_found is not None and value in (self.ctl_found, self.ctl_found | CTL_MTR | CTL_MRR):
                return
        raise Forbidden("%s of %s%s is not allowed" % ("write" if kind == "w" else "read", fmt(addr),
                                                        "" if value is None else " value 0x%x" % value))


class GuardedProxy:
    """The only way this module touches the proxy."""

    def __init__(self, proxy, access):
        self.__p, self.access = proxy, access

    def read32(self, addr):
        self.access.check("r", addr)
        return self.__p.read32(addr)

    def write32(self, addr, value):
        self.access.check("w", addr, value)
        return self.__p.write32(addr, value)

    def set_exc_guard(self, mode):
        return self.__p.set_exc_guard(mode)

    def get_exc_count(self):
        return self.__p.get_exc_count()

    def __getattr__(self, name):
        raise Forbidden("proxy method %r is not available" % name)


class Run:
    def __init__(self, p, rd, adt, ctl, say, trail, clock):
        self.p, self.rd, self.adt, self.ctl, self.say, self.trail, self.clock = p, rd, adt, ctl, say, trail, clock
        self.access = p.access
        self.rows, self.refused, self.gates, self.cd = [], [], [], {}
        self.idx = e2.adt_index(adt)
        self.devs = None

    def refuse(self, block, why):
        self.say("%s REFUSED: %s" % (block, why))
        self.refused.append({"block": block, "why": why})

    # -- power
    def power(self, block, nodes, named):
        """Every clock-gate of the ADT `nodes` and every `named` PMGR domain must read ACTIVE. Raises Refused."""
        ps_base = {}
        for k, (const, path) in {0: (e2.PMGR0, "/arm-io/pmgr"), 1: (e2.PMGR1, None)}.items():
            if e2.resolve(self.adt, self.idx, "PMGR%d" % k, path, 0, const, self.say) is None:
                raise Refused("PMGR%d base does not agree with the ADT" % k)
            ps_base[k] = const
        if self.devs is None:
            self.devs = e2.pmgr_devices(self.adt, self.say)
        todo = [("static " + n, ps_base[e2.PS[n][0]] + e2.PS[n][1]) for n in named]
        for node in nodes:
            skipped = []
            ents, why = e3.gate_entries(self.adt, node, self.devs, skipped)
            for w in skipped:
                self.say("  WARNING: %s %s" % (node, w))
            if ents is None:
                raise Refused("gate not derivable: " + why)
            todo += [("ADT %s %s" % (node, nm), a) for _i, nm, a in ents]
        bad, seen = [], set()
        for label, addr in todo:
            if addr in seen:
                continue
            seen.add(addr)
            self.access.allow_ps(addr)
            v = self.rd.read(addr, "PS " + label)
            active = (v >> 4) & 0xf == e2.PS_ACTIVE and not (v >> 11 & 1 or v >> 10 & 1)
            self.gates.append({"block": block, "name": label, "addr": addr, "value": v, "active": active})
            self.say("  PS %s = 0x%08x %s  %s" % (fmt(addr), v, "ACTIVE" if active else "NOT-ACTIVE", label))
            if not active:
                bad.append(label)
        if bad:
            raise Refused("not ACTIVE: " + ", ".join(bad))

    # -- MMIO reads
    def row(self, block, name, addr, dec=""):
        v = self.rd.read(addr, "%s %s" % (block, name))
        self.rows.append({"block": block, "name": name, "addr": addr, "value": v})
        self.say("%s %s @%s = 0x%08x%s" % (block, name, fmt(addr), v, "  " + dec(v) if dec else ""))
        return v

    def covered(self, addr, size):
        for node in ("/arm-io/atc-phy%d" % self.ctl, "/arm-io/usb-drd%d" % self.ctl):
            if any(a <= addr and addr + size <= a + s for a, s in e3.adt_regs(self.adt, node)):
                return node
        return None

    def phy(self):
        c = self.ctl
        self.say("== power for PHY and pipehandler ==")
        self.power("PHY", ["/arm-io/atc-phy%d" % c, "/arm-io/usb-drd%d" % c],
                   ["atc%d_common" % c, "atc%d_usb" % c, "atc%d_usb_aon" % c])
        t = CTL[c]
        regs = e3.adt_regs(self.adt, "/arm-io/usb-drd%d" % c)
        a, size = regs[3] if len(regs) > 3 else (None, 0)
        if a != t["pipe"] or size < e3.PIPE_MIN_SIZE:
            raise Refused("usb-drd%d reg[3] is %s (size 0x%x), need %s" % (c, fmt(a) if a is not None else "absent", size, fmt(t["pipe"])))
        node = self.covered(t["usb2phy"], 0x20)
        self.say("== USB2 PHY @%s (%s) ==" % (fmt(t["usb2phy"]), "inside " + node if node else
                                              "WARNING: not covered by an ADT reg entry; address from the public DT only"))
        for off, nm in USB2PHY_REGS:
            self.row("PHY", nm, t["usb2phy"] + off,
                     (lambda v: "sig_host[14:12]=%d (7 = host) [hypothesis]" % (v >> 12 & 7)) if off == 0x08 else "")
        self.say("== pipehandler @%s (adt=match) ==" % fmt(t["pipe"]))
        for off, nm in PIPE_REGS:
            self.row("PIPE", nm, t["pipe"] + off,
                     (lambda v: "data=%d clk=%d (2/4 = DUMMY, USB2 only)" % (v & 7, v >> 3 & 7)) if off == 0x0c else "")

    # -- I2C
    def write(self, off, value, what):
        a = I2C0_BASE + off
        self.trail("[write] %s I2C %s = 0x%x" % (fmt(a), what, value))
        self.p.write32(a, value)
        if self.p.get_exc_count():
            raise e3.StopDay("write of %s (I2C %s) faulted" % (fmt(a), what))

    def smsta(self):
        return self.rd.read(I2C0_BASE + I2C_SMSTA, "I2C SMSTA")

    def require_idle(self):
        st = self.smsta()
        if st & (ST_XIP | ST_ERRORS | ST_MRNE) or not st & ST_MTE:
            raise Refused("I2C0 is not idle and clean: SMSTA=0x%08x (nothing was written for this read)" % st)
        return st

    def recover(self):
        """After a failed transaction, once: flush both FIFOs, put CTL back, clear the status bits we can have set."""
        found = self.access.ctl_found
        self.write(I2C_CTL, found | CTL_MTR | CTL_MRR, "CTL flush")
        self.write(I2C_CTL, found, "CTL restore")
        st = self.smsta() & ST_CLEARABLE
        if st:
            self.write(I2C_SMSTA, st, "SMSTA clear")
        self.say("  I2C recovery done: SMSTA=0x%08x (the state of the bus itself is not known)" % self.smsta())

    def transfer(self, reg, name, n):
        st = self.require_idle()
        if st & ST_XEN:
            self.write(I2C_SMSTA, ST_XEN, "SMSTA clear XEN")
        words = self.access.begin(CTL[self.ctl]["i2c"], reg, n)
        done = False
        try:
            for w in words:
                self.write(I2C_MTXFIFO, w, "MTXFIFO %s" % name)
            deadline, polls = self.clock() + POLL_SECONDS, 0
            while True:
                st = self.smsta()
                polls += 1
                if st & ST_ERRORS:
                    raise BusError("%s on %s: SMSTA=0x%08x" % ("NACK" if st & ST_MTN else "bus error", name, st))
                if st & ST_XEN:
                    break
                if polls >= POLL_MAX or self.clock() >= deadline:
                    raise BusError("time-out on %s after %d polls: SMSTA=0x%08x" % (name, polls, st))
            rx = []
            for _ in range(n + 1):
                v = self.rd.read(I2C0_BASE + I2C_MRXFIFO, "I2C MRXFIFO")
                if v & RX_EMPTY:
                    raise BusError("short read on %s: %d of %d bytes" % (name, len(rx), n + 1))
                rx.append(v & 0xff)
            done = True
            return rx
        except (BusError, KeyboardInterrupt):
            self.recover()
            done = True
            raise
        finally:
            self.access.tx_expect = []
            if not done:
                self.say("  I2C transaction to %s left unfinished (fault): no further access" % name)

    def cd3217(self):
        c, dev = self.ctl, CTL[self.ctl]["i2c"]
        self.say("== power for I2C0 ==")
        self.power("I2C", ["/arm-io/i2c0"], ["i2c0"])
        regs = e3.adt_regs(self.adt, "/arm-io/i2c0")
        a = regs[0][0] if regs else None
        if a != I2C0_BASE:
            raise Refused("ADT /arm-io/i2c0 reg[0] is %s, table says %s" % (fmt(a) if a is not None else "absent", fmt(I2C0_BASE)))
        self.check_hpm(dev)
        self.access.i2c_armed = True
        ctl_found = self.rd.read(I2C0_BASE + I2C_CTL, "I2C CTL")
        self.access.ctl_found = ctl_found
        first = self.require_idle()
        self.say("== CD3217 hpm%d @I2C 0x%02x (I2C0 found: CTL=0x%08x SMSTA=0x%08x) ==" % (c, dev, ctl_found, first))
        for reg, name, n in CD_REGS:
            rx = self.transfer(reg, name, n)
            count, data = rx[0], bytes(rx[1:1 + min(rx[0], n)])
            dec = decode(name, data)
            self.cd[name] = {"reg": reg, "count": count, "data": data.hex(), "decoded": dec}
            self.say("CD3217 %s (0x%02x) count=%d data=%s  %s" % (name, reg, count, data.hex() or "-", dec))
        if not first & ST_XEN and self.smsta() & ST_XEN:
            self.write(I2C_SMSTA, ST_XEN, "SMSTA clear XEN")
        self.say("I2C0 at exit: CTL=0x%08x SMSTA=0x%08x" % (self.rd.read(I2C0_BASE + I2C_CTL, "I2C CTL"), self.smsta()))

    def check_hpm(self, dev):
        path = "/arm-io/i2c0/hpm%d" % self.ctl
        try:
            v = self.adt[path]._properties.get("hpm-iic-addr")
        except Exception:
            v = None
        if isinstance(v, (bytes, bytearray)):
            v = int.from_bytes(v[:4], "little")
        if v is None:
            self.say("  note: %s hpm-iic-addr not in the ADT: address 0x%02x from re/m3b 2.3, pairing unchecked [hypothesis]" % (path, dev))
        elif v != dev:
            raise Refused("%s hpm-iic-addr is 0x%x, table says 0x%x" % (path, v, dev))


def decode(name, data):
    """Field meanings are all [hypothesis]; the raw bytes beside them are the record."""
    w = int.from_bytes(data, "little")
    if not data:
        return "[no data]"
    if name == "MODE":
        return "ascii=%r" % "".join(chr(b) if 32 <= b < 127 else "." for b in data)
    if name == "SYSTEM_POWER_STATE":
        return "S%d [hypothesis]" % w
    if name == "STATUS":
        return "word=0x%x plug=%d conn=%d flipped=%d power=%s data=%s vbus=%d [hypothesis]" % (
            w, w & 1, w >> 1 & 7, w >> 4 & 1, "source" if w >> 5 & 1 else "sink", "host(DFP)" if w >> 6 & 1 else "device(UFP)", w >> 20 & 3)
    if name == "POWER_STATUS":
        return "word=0x%x connection=%d role=%s [hypothesis]" % (w, w & 1, "sink" if w >> 1 & 1 else "source")
    return "word=0x%x data-connection=%d [hypothesis]" % (w, w & 1)


def run(p, adt, ctl, cd3217, guard_skip_silent, guard_off, out, trail=None, clock=time.monotonic):
    """p is the raw proxy; it is wrapped here. Returns (exit_code, report_dict, lines)."""
    lines = []

    def say(s=""):
        lines.append(s)
        if out:
            out(s)
    trail = trail or (lambda s: None)
    gp = GuardedProxy(p, Access(ctl, cd3217))
    code, guard_set, R = 0, False, None
    try:
        gp.set_exc_guard(guard_skip_silent)
        guard_set = True
        R = Run(gp, e3.FaultReader(gp, trail), adt, ctl, say, trail, clock)
        say("== usbport: controller %d, CD3217 %s ==" % (ctl, "ON (I2C transactions)" if cd3217 else "off (no write of any kind)"))
        for block, part in (("PHY", R.phy), ("CD3217", R.cd3217 if cd3217 else None)):
            if part is None:
                continue
            try:
                part()
            except Refused as e:
                R.refuse(block, str(e))
        code = 2 if R.refused else 0
        say("done: %d reads, %d block(s) refused%s" % (R.rd.reads, len(R.refused), "  -> exit 2" if R.refused else ""))
    except (e3.StopDay, BusError) as e:
        code = 3
        say("STOP: %s. Do not retry; keep this output and the stderr trail." % e)
    finally:
        if guard_set:
            gp.set_exc_guard(guard_off)
    rep = {"tool": "usbport", "version": 1, "ctl": ctl, "cd3217_requested": cd3217, "exit": code,
           "rows": R.rows if R else [], "gates": R.gates if R else [], "refused": R.refused if R else [], "cd3217": R.cd if R else {}}
    return code, rep, lines


def dry_run(ctl, cd3217, say):
    t = CTL[ctl]
    say("== usbport DRY RUN ctl%d: nothing is sent to any proxy; this is the plan ==" % ctl)
    say("PHY power: every clock-gate of /arm-io/atc-phy%d, /arm-io/usb-drd%d; atc%d_common, atc%d_usb, atc%d_usb_aon: all ACTIVE"
        % (ctl, ctl, ctl, ctl, ctl))
    for off, nm in USB2PHY_REGS:
        say("read PHY %s @%s" % (nm, fmt(t["usb2phy"] + off)))
    for off, nm in PIPE_REGS:
        say("read PIPE %s @%s" % (nm, fmt(t["pipe"] + off)))
    if not cd3217:
        say("CD3217: off (give --cd3217); no write of any kind")
        return
    say("I2C power: every clock-gate of /arm-io/i2c0 and the i2c0 domain: all ACTIVE; ADT i2c0 reg[0] = %s" % fmt(I2C0_BASE))
    say("I2C reads: CTL, SMSTA (must be idle: XIP, errors, MRNE clear, MTE set), MRXFIFO")
    say("I2C writes: MTXFIFO (the words below), SMSTA (clear XEN); only after a failure: CTL flush and restore, SMSTA error bits")
    dev = t["i2c"]
    for reg, name, n in CD_REGS:
        say("CD3217 %s: MTXFIFO 0x%03x 0x%03x 0x%03x 0x%03x, then %d MRXFIFO reads"
            % (name, TX_START | dev << 1, reg, TX_START | dev << 1 | 1, TX_READ | TX_STOP | (n + 1), n + 1))
    say("never: any CD3217 register data write or 4CC command, any PHY, PMGR or power write")


def main(argv=None):
    ap = argparse.ArgumentParser(description="USB port state (PHY, pipehandler, optionally CD3217) over the m1n1 proxy")
    ap.add_argument("--ctl", type=int, choices=(0, 1), required=True, help="USB controller / port")
    ap.add_argument("--cd3217", action="store_true", help="also read the CD3217 status registers (I2C transactions on the bus)")
    ap.add_argument("--dry-run", action="store_true", help="print the plan, make no proxy call")
    ap.add_argument("--out", help="also write the report as JSON to this file")
    a = ap.parse_args(argv)

    def out(s):
        print(s, flush=True)

    def trail(s):
        print(s, file=sys.stderr, flush=True)
    if a.dry_run:
        dry_run(a.ctl, a.cd3217, out)
        return 0
    try:
        from m1n1.proxy import UartInterface, M1N1Proxy, GUARD            # never m1n1.setup
        from m1n1.proxyutils import ProxyUtils, bootstrap_port
        iface = UartInterface()
        raw = M1N1Proxy(iface, debug=False)
        bootstrap_port(iface, raw)
        adt = ProxyUtils(raw).adt
    except Exception as e:
        print("usbport: cannot open the m1n1 proxy: %s %s" % (type(e).__name__, e), file=sys.stderr)
        return 1
    code, rep, _ = run(raw, adt, a.ctl, a.cd3217, GUARD.SKIP | GUARD.SILENT, GUARD.OFF, out, trail)
    if a.out and code in (0, 2):
        with open(a.out, "w") as f:
            json.dump(rep, f, indent=1, sort_keys=True, default=str)
            print(file=f)
    return code


if __name__ == "__main__":
    sys.exit(main())
