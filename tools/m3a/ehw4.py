#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""E-HW4 (watari-spi-kbd gate G1): READ-ONLY measurement for the internal keyboard over the m1n1 proxy.

Design: docs/design/watari-spi-kbd/ (PRD FR-1, DESIGN-IN-THE-SMALL 2.8, TEST-STRATEGY 4.5). Procedure:
docs/procedures/m3a-spikbd-g1-readonly.md. Register facts: re/m3b-inherited-state.md sections 4.1 and 5.4.

Steps (fixed order; A0 always runs):
  A0  trust guard (host side): PMGR bases, the PMGR device table of the ADT, and the agreement of the ADT with the two addresses the
      design relies on (spi3 controller, AP pin controller). Any disagreement is a HARD STOP: no hardware register is read.
  A1  PMGR power-state (PS) words of sio, sio_cpu, spi_p, spi3, gpio and of every clock-gate (virtual devices resolved to their real
      ancestors, F-45) of spi3 and of the pin-controller nodes. THE ONLY STEP THAT READS HARDWARE, and it reads PMGR words only.
  A2  ADT /arm-io/spi3 and its children: every property (host side)
  A3  ADT pin-controller nodes and the GPIO function / interrupt properties of spi3 and its children (host side)
  A4  is there a dockchannel-mtp node; /options property names and lengths (host side)
  A5  reference clock of spi3 from the ADT clock mapping (host side; a CANDIDATE, never tagged [HW] unless the node states it)

What it never does: any hardware write. The proxy is wrapped by ehw3.ReadOnlyProxy (read32, set_exc_guard, get_exc_count only). It
never reads the SPI3 controller, a pin controller or any other block: only PMGR words. No import of m1n1.setup (it writes the PMU,
F-29). The connection itself (m1n1's own UartInterface / ProxyUtils, the same code as ehw3.py) is library behaviour.

Output: a text report, ending with the G1 table (field, value, tag). Tags: HW = read from this machine (its ADT copy or a PMGR word);
hypothesis = our interpretation; MISSING = not found. Values of identifying properties are never printed (name and length only);
/options is names and lengths only. The serial device name (it contains the target's serial number) is redacted from every message,
exception text and traceback.

Exit codes: 0 done; 1 no connection to the proxy (no register was read), and only that; 2 refused (a block not confirmed ACTIVE, ADT
disagreement, PMGR table untrusted, a gate or a pin controller that cannot be derived, spi3 or its ipd child missing) or usage error;
3 a read faulted, or anything failed after the connection (timeout, lost link, bug): stop the day, registers may have been read.
Usage: python3 ehw4.py [--step A0 ...] [--out FILE] ; python3 ehw4.py --dry-run   (no proxy at all)
"""
import argparse
import importlib.util
import os
import re
import sys
import traceback

HERE = os.path.dirname(os.path.abspath(__file__))


def _load_ehw3():
    """Reuse ehw3.py (read-only proxy wrapper, fault-stopping reader, ADT clock-gate resolution) and, through it, ehw2.py."""
    spec = importlib.util.spec_from_file_location("ehw3_for_ehw4", os.path.join(HERE, "ehw3.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


DEVICE_RE = re.compile(r"/dev/(cu\.|tty\.|serial/by-id/|serial/by-path/)\S+")


def scrub(s):
    """The serial device name carries the target's serial number: never print it."""
    return DEVICE_RE.sub(r"/dev/\1<redacted>", str(s))


try:
    e3 = _load_ehw3()
except Exception as _e:                             # not a connection failure: must not look like exit 1
    print("ehw4: cannot load ehw3.py / ehw2.py from %s: %s" % (HERE, scrub(_e)), file=sys.stderr)
    sys.exit(2)
e2 = e3.e2
fmt = e3.fmt_addr

STEP_ORDER = ["A0", "A1", "A2", "A3", "A4", "A5"]

SPI3_PATH = "/arm-io/spi3"
ARMIO_PATH = "/arm-io"
# [verified: re/m3b-inherited-state.md 5.4; the spi3 one also as ADT reg in the ehw2 run of 2026-11-17 on the M1]
SPI3_ADDR = 0x23510c000
# [verified: re/m3b-inherited-state.md 5.4, from the Linux device tree; not yet read in our ADT: A0 checks it]
PINCTRL_AP_ADDR = 0x23c100000
NUB_GPIO_NAME = "nub-gpio"              # [hypothesis: the ADT name of the second pin controller]
STATIC_PS = ("sio", "sio_cpu", "spi_p", "spi3", "gpio")

# bits of the future wel2.spi.powered= mask [verified: DESIGN-IN-THE-SMALL 2.5]
BIT_SPI3, BIT_SIO, BIT_SPI_P, BIT_PINCTRL = 0, 1, 2, 3
MASK_NAMES = {BIT_SPI3: "spi3", BIT_SIO: "sio (sio and sio_cpu)", BIT_SPI_P: "spi_p", BIT_PINCTRL: "pin controllers"}

# property names whose value is never printed (name and length only)
REDACT = ("serial", "mac-address", "uuid", "ecid", "chip-id", "seed", "random", "nonce", "syscfg", "imei")
REDACT_EXACT = ("sn", "mac")
MAX_BYTES = 64                          # a longer blob (calibration, firmware) is printed as its length only
MAX_LIST = 32


def words(v):
    """The u32 words of an ADT value (raw little-endian bytes, an int, or a parsed list of ints); None if it is something else."""
    if isinstance(v, bool):
        return None
    if isinstance(v, int):
        return [v]
    if isinstance(v, (bytes, bytearray)):
        if not v or len(v) % 4:
            return None
        return [int.from_bytes(v[i:i + 4], "little") for i in range(0, len(v), 4)]
    if isinstance(v, (list, tuple)) and v and all(isinstance(x, int) for x in v):
        return [int(x) for x in v]
    return None


def redacted(key):
    k = key.lower()
    return k in REDACT_EXACT or any(w in k for w in REDACT)


def show_value(key, v):
    if redacted(key):
        return "<redacted, length %s>" % (len(v) if hasattr(v, "__len__") else "int")
    if isinstance(v, (bytes, bytearray)):
        if len(v) > MAX_BYTES:
            return "<%d bytes, not printed>" % len(v)
        s = bytes(v).rstrip(b"\0")
        text = " (text %r)" % s.decode() if len(s) > 1 and all(32 <= c < 127 for c in s) else ""
        w = words(v)
        return bytes(v).hex() + (" (u32 %s)" % ", ".join("0x%x" % x for x in w) if w else "") + text
    if isinstance(v, bool) or v is None:
        return str(v)
    if isinstance(v, int):
        return "0x%x" % v
    if isinstance(v, str):
        return "<text of %d characters, not printed>" % len(v) if len(v) > 2 * MAX_BYTES else repr(v)
    if isinstance(v, dict):
        return "{%s}" % ", ".join("%s=%s" % (k, show_value(str(k), x)) for k, x in v.items() if not str(k).startswith("_"))
    if isinstance(v, (list, tuple)):
        if len(v) > MAX_LIST:
            return "<list of %d entries, not printed>" % len(v)
        return "[%s]" % ", ".join(show_value(key, x) for x in v)
    return "<%s, not printed>" % type(v).__name__


def node_name(n):
    nm = getattr(n, "name", None)
    if isinstance(nm, str):
        return nm
    return str(getattr(n, "_path", "?")).rstrip("/").split("/")[-1]


def compat(n):
    v = n._properties.get("compatible")
    if isinstance(v, (bytes, bytearray)):
        return [s.decode("ascii", "replace") for s in bytes(v).split(b"\0") if s]
    if isinstance(v, str):
        return [v]
    return [str(x) for x in v] if v is not None else []


def children(n):
    return list(getattr(n, "_children", []) or [])


def find(adt, path):
    try:
        return adt[path]
    except Exception:
        return None


def regs(n):
    """[(address, size)] of a node's reg entries; [] when there is none or it does not translate."""
    out = []
    try:
        for i in range(len(n._properties.get("reg", []))):
            a, z = n.get_reg(i)
            out.append((a, z))
    except Exception:
        pass
    return out


def fourcc(x):
    b = x.to_bytes(4, "big")
    return b.decode() if all(32 <= c < 127 for c in b) else "0x%x" % x


def function_refs(v):
    """A function-* property as [(phandle, tag, args)], or None. Parsed objects with phandle/name/args, or raw words
    phandle, tag, args... [hypothesis: layout of an Apple ADT function property; the raw value is always printed too]."""
    items = v if isinstance(v, (list, tuple)) else [v]
    if items and all(isinstance(x, dict) and "phandle" in x for x in items):
        return [(int(x["phandle"]), str(x.get("name", "?")), list(x.get("args", []) or [])) for x in items]
    w = words(v)
    if w and len(w) >= 2:
        return [(w[0], fourcc(w[1]), w[2:])]
    return None


class Ehw4:
    """One run. The only hardware primitive is read32 (through ehw3's fault-stopping reader over the read-only proxy wrapper)."""

    def __init__(self, adt, say):
        self.adt, self.say = adt, say
        self.rd = None
        self.table = []                 # (step, field, value, tag)
        self.problems = []              # anything that makes the exit code 2
        self.hard = None                # reason why no hardware register may be read
        self.ps_base = None
        self.devs = {}
        self.cache = {}
        self.mask = None

    # -- basics
    def read32(self, addr, name):
        if addr not in self.cache:
            self.cache[addr] = self.rd.read(addr, name)
        return self.cache[addr]

    def add(self, step, field, value, tag="HW"):
        self.table.append((step, field, value, tag))

    def problem(self, step, why, hard=False):
        self.say("%s REFUSED: %s%s" % (step, why, " -> HARD STOP: no hardware register is read" if hard else ""))
        self.problems.append("%s %s" % (step, why))
        if hard:
            self.hard = self.hard or why

    # -- the node sets
    def nodes(self):
        try:
            return list(self.adt.walk_tree())
        except Exception as e:
            self.say("  (ADT walk failed: %s %s)" % (type(e).__name__, e))
            return []

    def gpio_nodes(self):
        out = []
        for n in self.nodes():
            try:
                if "gpio" in node_name(n).lower() or any("gpio" in c.lower() for c in compat(n)):
                    out.append(n)
            except Exception:
                continue
        return out

    def spi_family(self):
        """[(relative path, node)]: spi3 and its descendants (two levels)."""
        root = find(self.adt, SPI3_PATH)
        if root is None:
            return []
        out = [("spi3", root)]
        for c in children(root):
            out.append(("spi3/%s" % node_name(c), c))
            for g in children(c):
                out.append(("spi3/%s/%s" % (node_name(c), node_name(g)), g))
        return out

    def phandles(self):
        m = {}
        for n in self.nodes():
            w = words(n._properties.get("AAPL,phandle"))
            if w:
                m.setdefault(w[0], n)
        return m

    def references(self):
        """[(owner, property, [(phandle, tag, args)])] of the function-* / gpio properties of spi3 and its children."""
        out = []
        for rel, n in self.spi_family():
            for k, v in n._properties.items():
                if k.startswith("function-") or "gpio" in k.lower():
                    out.append((rel, k, function_refs(v)))
        return out

    def pin_controllers(self):
        """(nodes, reasons): the pin-controller nodes whose power matters (the AP one by address, the nub one by name, every one spi3
        or a child refers to) and why that set cannot be trusted (empty list = every reference was resolved)."""
        ph, gpios, bad, referred = self.phandles(), self.gpio_nodes(), [], []
        for rel, k, refs in self.references():
            if refs is None:
                bad.append("%s %s cannot be decoded" % (rel, k))
                continue
            for h, tag, _a in refs:
                if h not in ph:
                    bad.append("%s %s: phandle 0x%x names no node" % (rel, k, h))
                elif any(ph[h] is g for g in gpios):
                    referred.append(ph[h])
                elif tag == "GPIO" or "gpio" in k.lower():
                    bad.append("%s %s: %s is not recognised as a pin controller" % (rel, k, self.path_of(ph[h])))
        if not referred:
            bad.append("no GPIO reference of spi3 resolves to a pin controller")
        for rel, n in self.spi_family():
            w = words(n._properties.get("interrupt-parent"))
            if w and w[0] not in ph:
                bad.append("%s interrupt-parent: phandle 0x%x names no node" % (rel, w[0]))
            elif w and any(ph[w[0]] is g for g in gpios):
                referred.append(ph[w[0]])
        if not any(node_name(n) == NUB_GPIO_NAME for n in gpios):
            bad.append("no %s node in the ADT" % NUB_GPIO_NAME)
        out = []
        for n in gpios:
            r = regs(n)
            if (r and r[0][0] == PINCTRL_AP_ADDR) or node_name(n) == NUB_GPIO_NAME or any(n is x for x in referred):
                out.append(n)
        return out, bad

    def path_of(self, n):
        p = getattr(n, "_path", None)
        return str(p) if p else node_name(n)

    # -- A0
    def a0(self):
        self.say("== A0 trust guard (host side, no hardware access) ==")
        idx = e2.adt_index(self.adt)
        base = e2.resolve(self.adt, idx, "PMGR0", "/arm-io/pmgr", 0, e2.PMGR0, self.say)
        if base is None:
            self.problem("A0", "PMGR base not confirmed by the ADT", hard=True)
        else:
            self.ps_base = base
            self.add("A0", "PMGR base", fmt(base))
        self.devs = e2.pmgr_devices(self.adt, self.say)
        if not self.devs:
            self.problem("A0", "the ADT PMGR device table is not trusted", hard=True)
        else:
            self.say("  PMGR device table: %d real devices (ANS2 cross-check passed)" % len(self.devs))
        st, a = e3.adt_agree(self.adt, idx, SPI3_PATH, 0, SPI3_ADDR)
        if find(self.adt, SPI3_PATH) is None:
            st, a = "absent", None
        if st != "match":
            self.problem("A0", "%s reg[0] is %s (%s), expected %s" % (SPI3_PATH, fmt(a) if a else "not there", st, fmt(SPI3_ADDR)), hard=True)
        else:
            self.say("  spi3 @%s adt=match" % fmt(SPI3_ADDR))
        gpios = self.gpio_nodes()
        ap = [n for n in gpios if regs(n) and regs(n)[0][0] == PINCTRL_AP_ADDR]
        if not ap:
            self.problem("A0", "no ADT gpio node has reg[0] = %s (the AP pin controller); gpio nodes: %s" % (
                fmt(PINCTRL_AP_ADDR), ", ".join("%s@%s" % (self.path_of(n), fmt(regs(n)[0][0]) if regs(n) else "?") for n in gpios) or "none"), hard=True)
        else:
            self.say("  AP pin controller @%s = %s adt=match" % (fmt(PINCTRL_AP_ADDR), self.path_of(ap[0])))

    # -- A1
    def gates_of(self, n):
        """(entries, reason). entries = [] with reason None means the node has no clock-gates property."""
        cg = n._properties.get("clock-gates")
        if cg is None:
            return [], None
        path = self.path_of(n)
        if isinstance(cg, (bytes, bytearray)):      # raw property: gate_entries would take it byte by byte, give it the words
            cg = words(cg)
            if cg is None:
                return [], "%s clock-gates is not a list of words" % path

        class One:                                  # gate_entries looks a node up by path: hand it this node with the word list
            _properties = {"clock-gates": cg}

            def __getitem__(self, _p):
                return self
        ents, why = e3.gate_entries(One(), path, self.devs)
        return (ents or []), (why if ents is None else None)

    def ps_word(self, label, addr):
        v = self.read32(addr, "PS " + label)
        active = (v >> 4) & 0xf == e2.PS_ACTIVE and not (v >> 11 & 1 or v >> 10 & 1)      # as ehw3: PARENT_OFF / DEV_DISABLE count
        self.say("  A1 PS %-28s %s = 0x%08x  %s %s" % (label, fmt(addr), v, e2.decode_ps(v), "ACTIVE" if active else "NOT-ACTIVE"))
        self.add("A1", "PS %s @%s" % (label, fmt(addr)), "0x%08x %s" % (v, "ACTIVE" if active else "NOT-ACTIVE"))
        return active

    def a1(self):
        self.say("== A1 PMGR power state (the only hardware reads of this tool: 32-bit PMGR words) ==")
        if self.hard:
            self.say("A1 SKIPPED: hard stop (%s)" % self.hard)
            self.add("A1", "power state", "not read (hard stop)", "MISSING")
            return
        static, assumed = {}, []
        for nm in STATIC_PS:
            k, off = e2.PS[nm]
            assert k == 0
            static[nm] = self.ps_word("static " + nm, self.ps_base + off)

        def node_ok(n, label, required):
            ents, why = self.gates_of(n)
            if why is not None:
                self.problem("A1", "%s: %s" % (label, why))
                return False
            if not ents:
                if required:
                    self.problem("A1", "%s has no clock-gates property: its power cannot be derived" % label)
                    return False
                self.say("  A1 %s: no clock-gates property in the ADT [hypothesis: always-on domain]" % label)
                self.add("A1", "%s clock-gates" % label, "none in the ADT: assumed always on", "hypothesis")
                assumed.append(label)
                return True
            ok = True
            for gid, gname, addr in ents:
                ok = self.ps_word("ADT %s %s (id %d)" % (label, gname, gid), addr) and ok
            return ok

        spi3_ok = node_ok(find(self.adt, SPI3_PATH), "spi3", True) and static["spi3"]
        pin_ok = static["gpio"]
        nodes, unresolved = self.pin_controllers()
        for n in nodes:
            pin_ok = node_ok(n, node_name(n), False) and pin_ok
        for why in unresolved:
            self.problem("A1", "pin controllers: %s" % why)
        bits = {BIT_SPI3: spi3_ok, BIT_SIO: static["sio"] and static["sio_cpu"], BIT_SPI_P: static["spi_p"],
                BIT_PINCTRL: pin_ok and not unresolved}
        self.mask = sum(1 << b for b, ok in bits.items() if ok)
        for b, ok in bits.items():
            state = "ACTIVE" if ok else "NOT-VERIFIED" if b == BIT_PINCTRL and unresolved else "NOT-ACTIVE"
            self.add("A1", "block %s" % MASK_NAMES[b], state, "hypothesis" if b == BIT_PINCTRL and assumed else "HW")
            if not ok:
                self.problem("A1", "block %s is not confirmed ACTIVE (lines above)" % MASK_NAMES[b])
        self.add("A1", "powered mask (bit0 spi3, bit1 sio, bit2 spi_p, bit3 pinctrl)", "0x%x" % self.mask, "hypothesis" if assumed else "HW")

    # -- ADT dump
    def dump(self, step, label, n):
        self.say("  %s  (%s)" % (label, self.path_of(n)))
        for k, v in n._properties.items():
            self.say("    %-28s = %s" % (k, show_value(k, v)))
        for i, (a, z) in enumerate(regs(n)):
            self.say("    reg[%d] translated           = %s + 0x%x" % (i, fmt(a), z))

    def facts(self, step, label, n, keys):
        r = regs(n)
        if r:
            self.add(step, "%s reg" % label, ", ".join("%s+0x%x" % (fmt(a), z) for a, z in r))
        for k in keys:
            v = n._properties.get(k)
            if v is None:
                self.add(step, "%s %s" % (label, k), "not present", "MISSING")
            elif k == "compatible":
                self.add(step, "%s compatible" % label, ", ".join(compat(n)))
            elif k == "interrupts":
                w = words(v)
                self.add(step, "%s interrupts (in order)" % label, ", ".join("%d" % x for x in w) if w else show_value(k, v))
            else:
                self.add(step, "%s %s" % (label, k), show_value(k, v))

    def a2(self):
        self.say("== A2 ADT %s and children: every property (host side) ==" % SPI3_PATH)
        fam = self.spi_family()
        if not fam:
            self.problem("A2", "%s is not in the ADT" % SPI3_PATH)
            self.add("A2", "spi3 node", "not in the ADT", "MISSING")
            return
        for label, n in fam:
            self.dump("A2", label, n)
            self.facts("A2", label, n, ("compatible", "interrupts", "clock-gates") if label == "spi3" else ("compatible",))
            for k, v in n._properties.items():
                if any(w in k.lower() for w in ("layout", "country", "kblang")):
                    self.add("A2", "%s %s" % (label, k), show_value(k, v))
            if label != "spi3":
                w = words(n._properties.get("interrupts"))
                if w:
                    self.add("A2", "%s interrupts (in order)" % label, ", ".join("%d" % x for x in w))
        if not any(label.split("/")[-1] == "ipd" for label, _n in fam):
            self.problem("A2", "spi3 has no ipd child")
            self.add("A2", "spi3/ipd", "not in the ADT", "MISSING")

    def a3(self):
        self.say("== A3 pin controllers and the GPIO / interrupt references of spi3 (host side) ==")
        gpios = self.gpio_nodes()
        if not gpios:
            self.problem("A3", "no gpio node in the ADT")
            self.add("A3", "gpio nodes", "none", "MISSING")
        for n in gpios:
            label = node_name(n)
            self.dump("A3", label, n)
            self.facts("A3", label, n, ("compatible", "interrupts", "clock-gates"))
        ph = self.phandles()
        refs = self.references()
        if not refs:
            self.add("A3", "spi3 GPIO function properties", "none found", "MISSING")
        for rel, k, lst in refs:
            if lst is None:
                self.say("  %s %s: not decodable (raw value in A2)" % (rel, k))
                self.add("A3", "%s %s" % (rel, k), "not decodable, see the raw value in A2", "MISSING")
                continue
            for h, tag, args in lst:
                target = self.path_of(ph[h]) if h in ph else "unknown phandle"
                text = "controller %s (phandle 0x%x), tag %s, args [%s]" % (target, h, tag, ", ".join("0x%x" % x if isinstance(x, int) else str(x) for x in args))
                self.say("  %s %s -> %s  [hypothesis: property layout]" % (rel, k, text))
                self.add("A3", "%s %s" % (rel, k), text, "hypothesis")
        for rel, n in self.spi_family():
            w = words(n._properties.get("interrupt-parent"))
            if w:
                target = self.path_of(ph[w[0]]) if w[0] in ph else "unknown phandle 0x%x" % w[0]
                self.say("  %s interrupt-parent -> %s" % (rel, target))
                self.add("A3", "%s interrupt-parent" % rel, target)

    def a4(self):
        self.say("== A4 MTP transport and /options (host side) ==")
        mtp = [self.path_of(n) for n in self.nodes() if "dockchannel-mtp" in node_name(n)]
        if not mtp and find(self.adt, "/arm-io/dockchannel-mtp") is not None:
            mtp = ["/arm-io/dockchannel-mtp"]
        text = ", ".join(mtp) if mtp else "no dockchannel-mtp node"
        self.say("  %s" % text)
        self.add("A4", "dockchannel-mtp", text)
        opt = find(self.adt, "/options")
        if opt is None:
            self.say("  /options: not in the ADT")
            self.add("A4", "/options", "not in the ADT")
            return
        names = ", ".join("%s[%s]" % (k, len(v) if hasattr(v, "__len__") else "int") for k, v in opt._properties.items())
        self.say("  /options property names and lengths (values NOT printed): %s" % names)
        self.add("A4", "/options", "present, %d properties (values not printed)" % len(opt._properties))

    def a5(self):
        self.say("== A5 reference clock of spi3 (host side, from the ADT) ==")
        spi, armio = find(self.adt, SPI3_PATH), find(self.adt, ARMIO_PATH)
        if spi is None:
            self.add("A5", "reference clock", "spi3 not in the ADT", "MISSING")
            return
        for k, v in spi._properties.items():
            if "clock" in k.lower():
                self.say("  spi3 %-20s = %s" % (k, show_value(k, v)))
                self.add("A5", "spi3 %s" % k, show_value(k, v))
        freqs = words(armio._properties.get("clock-frequencies")) if armio is not None else None
        if freqs is None:
            self.say("  /arm-io clock-frequencies: not there or not a list of words")
            self.add("A5", "/arm-io clock-frequencies", "not available", "MISSING")
        else:
            self.say("  /arm-io clock-frequencies (%d entries, index: Hz): %s" % (len(freqs), ", ".join("%d: %d" % p for p in enumerate(freqs))))
            self.add("A5", "/arm-io clock-frequencies", "%d entries (listed in the A5 section)" % len(freqs))
        found = False
        for c in words(spi._properties.get("clock-ids")) or []:
            i = c - 0x100
            if freqs is not None and 0 <= i < len(freqs):
                found = True
                self.say("  candidate: clock id 0x%x -> entry %d = %d Hz [hypothesis: entry = id - 0x100]" % (c, i, freqs[i]))
                self.add("A5", "reference clock candidate (clock id 0x%x)" % c, "%d Hz" % freqs[i], "hypothesis")
        if not found:
            self.say("  no candidate from clock-ids: the reference clock stays unknown (not guessed)")
            self.add("A5", "reference clock candidate", "none", "MISSING")

    def print_table(self, steps):
        self.say("== G1 table (field | value | tag) ==")
        for step, field, value, tag in self.table:
            self.say("  %s | %s | %s | [%s]" % (step, field, value, tag))
        missing = [s for s in STEP_ORDER if s not in steps]
        if missing:
            self.say("  steps not run: %s" % " ".join(missing))


def run(p, adt, steps, guard_skip_silent, guard_off, out, trail=None):
    """p: an ehw3.ReadOnlyProxy (main wraps it; tests pass one too), used only by A1. Returns (exit_code, lines, Ehw4)."""
    lines = []

    def say(s=""):
        s = scrub(s)
        lines.append(s)
        if out:
            out(s)
    trail = trail or (lambda s: None)
    steps = [s for s in STEP_ORDER if s in steps or s == "A0"]
    R = Ehw4(adt, say)
    say("== ehw4: read-only; hardware reads only in step A1, PMGR words only; steps %s ==" % " ".join(steps))
    code, guard_set, step = 0, False, "A0"
    try:
        for step in steps:
            if step == "A1" and not R.hard:
                guard_set = True                            # restore even if the call below fails half way
                p.set_exc_guard(guard_skip_silent)          # BEFORE the first read
                R.rd = e3.FaultReader(p, trail)
            getattr(R, step.lower())()
        R.print_table(steps)
        code = 2 if R.problems else 0
        say("done: %d PMGR reads, %d refusal(s)%s" % (R.rd.reads if R.rd else 0, len(R.problems), "  -> exit 2" if R.problems else ""))
        for pr in R.problems:
            say("  refused: %s" % pr)
    except (Exception, KeyboardInterrupt) as e:
        code = 3
        if not isinstance(e, e3.StopDay):
            say(traceback.format_exc().rstrip())
        say("STOP in step %s: %s %s" % (step, type(e).__name__, e))
        last = R.rd.last if R.rd else None
        say("  register read last: %s" % ("%s %s" % (fmt(last[0]), last[1]) if last else "none"))
        say("  The day stops: do not retry; power-cycle the target.")
        R.print_table(steps[:steps.index(step)])
    finally:
        if guard_set:
            try:
                p.set_exc_guard(guard_off)
            except (Exception, KeyboardInterrupt) as e:
                code = 3
                say("WARNING: the exception guard was not restored (%s %s): power-cycle the target." % (type(e).__name__, e))
    return code, lines, R


def dry_run(steps, say):
    steps = [s for s in STEP_ORDER if s in steps or s == "A0"]
    say("== ehw4 DRY RUN: nothing is sent to any proxy; this is the plan (the ADT is consulted at run time) ==")
    say("proxy calls used by this tool: A1 only: set_exc_guard(SKIP|SILENT), read32 each followed by get_exc_count, set_exc_guard(OFF)")
    for s in steps:
        if s == "A0":
            say("A0 (host) PMGR base %s and PMGR device table from the ADT; %s reg[0] must be %s; a gpio node must have reg[0] = %s; else no hardware read"
                % (fmt(e2.PMGR0), SPI3_PATH, fmt(SPI3_ADDR), fmt(PINCTRL_AP_ADDR)))
        elif s == "A1":
            for nm in STATIC_PS:
                say("A1 read32 PS %-8s @%s" % (nm, fmt(e2.PMGR0 + e2.PS[nm][1])))
            say("A1 read32 the PS word of every clock-gate (real ancestors included) of %s and of the pin-controller nodes (addresses from the ADT)" % SPI3_PATH)
        elif s == "A2":
            say("A2 (host) every property of %s and its children" % SPI3_PATH)
        elif s == "A3":
            say("A3 (host) every gpio node; function-*/gpio and interrupt properties of spi3 and its children")
        elif s == "A4":
            say("A4 (host) dockchannel-mtp presence; /options names and lengths")
        elif s == "A5":
            say("A5 (host) spi3 clock properties and /arm-io clock-frequencies")
    say("never read: the SPI3 controller, any pin controller, the SIO DART or DMA blocks, NVRAM")


def main(argv=None):
    ap = argparse.ArgumentParser(description="E-HW4 read-only internal-keyboard measurement over the m1n1 proxy (gate G1)")
    ap.add_argument("--step", action="append", choices=STEP_ORDER, help="step(s) to run (repeatable; default all; A0 always runs)")
    ap.add_argument("--dry-run", action="store_true", help="print the plan, make no proxy call")
    ap.add_argument("--out", help="also write the text report to this file")
    a = ap.parse_args(argv)
    steps = a.step or list(STEP_ORDER)
    f, connected = None, False

    def out(s):
        s = scrub(s)
        print(s, flush=True)
        if f:
            print(s, file=f, flush=True)        # host-side report file

    def trail(s):
        print(scrub(s), file=sys.stderr, flush=True)
    try:
        f = open(a.out, "w") if a.out else None
        if a.dry_run:
            dry_run(steps, out)
            return 0
        try:
            from m1n1.proxy import UartInterface, M1N1Proxy, GUARD            # never m1n1.setup
            from m1n1.proxyutils import ProxyUtils, bootstrap_port
            iface = UartInterface()
            raw = M1N1Proxy(iface, debug=False)
            bootstrap_port(iface, raw)
            adt = ProxyUtils(raw).adt
        except (Exception, KeyboardInterrupt) as e:
            trail("ehw4: cannot open the m1n1 proxy: %s %s" % (type(e).__name__, e))
            return 1
        connected = True
        code, _lines, _r = run(e3.ReadOnlyProxy(raw), adt, steps, GUARD.SKIP | GUARD.SILENT, GUARD.OFF, out, trail)
        return code
    except (Exception, KeyboardInterrupt):          # never let Python print an unredacted traceback or exit 1
        trail(traceback.format_exc().rstrip())
        return 3 if connected else 2
    finally:
        if f:
            f.close()


if __name__ == "__main__":
    sys.exit(main())
