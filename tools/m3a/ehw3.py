#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""E-HW3 (gate G1, task U-13): READ-ONLY USB / DART measurement of ONE M1 USB controller over the m1n1 proxy.

Design: docs/design/watari-usb/ (PRD FR-1, DESIGN-IN-THE-SMALL section 4, TEST-STRATEGY 4.4); register facts: re/usb-route.md
sections 2.1 and 6.1, re/m3b-usb-display-windows.md. No register sequence is taken from Linux/Asahi/m1n1>=2/KVM/NTASP: only the
public facts named there (offsets and bit positions) are used; each carries a source tag in the comments below.

What it does (steps, fixed order M0 M1 M2 M3 M5 M4 M6 M7 M8):
  M0  power: one gate per block from the ADT clock-gates of usb-drd<N>, dart-usb<N>, atc-phy<N> (PMGR device table of /arm-io/pmgr,
      the same method as ehw2.py gate_from_adt/gate_ok: every gate must read ACTIVE); the named domains atc<N>_usb, _usb_aon, _common
      are read as a CROSS-CHECK only (M6 additionally requires atc<N>_common ACTIVE).
  M1  DART x2: PARAMS1, PARAMS2, CONFIG (lock bit 15), STREAMS_ENABLE, ERROR, ERROR_ADDR      (guard: dart-usb)
  M2  DART x2: TCR(sid) sid 0..15                                                              (guard: dart-usb)
  M3  DART x2: TTBR(sid, i) sid 0..1, i 0..3                                                   (guard: dart-usb)
  M5  DWC3: GSNPSID, GCTL (PRTCAPDIR), GSTS, GHWPARAMS0..8                                     (guard: usb-drd)
  M4  xHCI capability/operational/ext-caps, ONLY if PRTCAPDIR says host, else "not valid in device mode"   (guard: usb-drd)
  M6  pipehandler MUX_CTRL, AON_GEN, NONSELECTED_OVERRIDE                                      (guard: atc-phy AND atc<N>_common)
  M7  ADT dump of dart-usb<N>, usb-drd<N>, atc-phy<N> (host side, no hardware access)
  M8  is there RAM below 4 GB? (ADT /chosen dram-base, memory-map regions; host side)
  and the DART verdict AlreadyBypass / CanSetBypass / LockedTranslating / ErrorPending / NoBypassSupport / NoEnabledStream (pure function of M1+M2).

Every value row is tagged "state-independent" (valid whatever m1n1 did) or "pre-shutdown" (valid only before m1n1's USB shutdown at
hand-over; the post-hand-over values come from G1b). Only the DART lock bit and PARAMS are state-independent [verified: PRD gate G1].

What it never does: any write. The proxy object is wrapped by ReadOnlyProxy, which forwards only read32, set_exc_guard and
get_exc_count; every other attribute (write8..64, set32, clear32, mask32, memcpy, ...) raises WriteForbidden. No import of m1n1.setup
(it writes the PMU, F-29). No I2C/tipd, no PHY power-up registers, no STREAM_COMMAND / STREAM_SELECT (TLB commands), no Apple vendor
block. A block is read only if ITS OWN gate is ACTIVE; otherwise the step prints REFUSED and nothing of that block is read.
Refusal policy (hybrid): a block merely not ACTIVE (or with PARENT_OFF/DEV_DISABLE set) is skipped, the other powered blocks are still
read, exit 2 at the end; a gate that cannot be derived, an untrusted PMGR table or an ADT address that disagrees with the table is a HARD
STOP: no further hardware read (only M0, M7, M8 run), exit 2. GHWPARAMS0..7 are 0xc140..0xc15c, GHWPARAMS8 is 0xc600 [hypothesis]; rows
whose offset is a [hypothesis] say so in the report (all xHCI rows, GHWPARAMS).
A faulting read (get_exc_count > 0 or the marker value) STOPS the run at once (exit 3); every read is announced on stderr BEFORE it
is issued, so after a hang the last stderr line is the register that was read last.

Exit codes: 0 done, all selected blocks read; 1 error (no proxy, import failure); 2 REFUSED (a block was not ACTIVE: soft; gate not
derivable / PMGR table untrusted / ADT mismatch: hard stop) or usage error; 3 a read faulted (the day stops). Text report on stdout (the primary
record); JSON with --out FILE only after exit 0 or 2.
Usage: python3 ehw3.py --ctl 0|1 [--step M0 ...] [--out FILE.json] ; python3 ehw3.py --ctl 0 --dry-run   (no proxy at all)
"""
import argparse
import importlib.util
import json
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _load_ehw2():
    """Reuse the audited pieces of ehw2.py (Reader, pmgr_devices, decode_ps, adt_index) from the same folder (works with python -I too)."""
    spec = importlib.util.spec_from_file_location("ehw2", os.path.join(HERE, "ehw2.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


e2 = _load_ehw2()

PS_ACTIVE = e2.PS_ACTIVE
GB4 = 1 << 32

# ---- absolute addresses, table data [verified: re/usb-route.md 1.1 and 6.1; ctl1 = ctl0 + 0x1_8000_0000] ----
CTL = {
    0: {"dwc3": 0x382280000, "dart": (0x382f00000, 0x382f80000), "pipe": 0x382a84000},
    1: {"dwc3": 0x502280000, "dart": (0x502f00000, 0x502f80000), "pipe": 0x502a84000},   # = ctl0 + 0x1_8000_0000 [hypothesis: twin of ctl0]; the ADT usb-drd1 reg[3] must say the same
}
ADT_NODES = {"dart": "/arm-io/dart-usb%d", "drd": "/arm-io/usb-drd%d", "phy": "/arm-io/atc-phy%d"}

STEP_ORDER = ["M0", "M1", "M2", "M3", "M5", "M4", "M6", "M7", "M8"]
SI, PRE = "state-independent", "pre-shutdown"

# DART register offsets [verified: re/usb-route.md 2.1 / DESIGN-IN-THE-SMALL 3.2]
DART_M1 = [(0x00, "PARAMS1", SI), (0x04, "PARAMS2", SI), (0x40, "ERROR", PRE), (0x50, "ERROR_ADDR_LO", PRE), (0x54, "ERROR_ADDR_HI", PRE),
           (0x60, "CONFIG", SI), (0xfc, "STREAMS_ENABLE", PRE)]
DART_M2 = [(0x100 + 4 * s, "TCR%d" % s, PRE) for s in range(16)]
DART_M3 = [(0x200 + 16 * s + 4 * i, "TTBR%d.%d" % (s, i), PRE) for s in range(2) for i in range(4)]
# DWC3 global registers [verified: re/m3b-usb-display-windows.md 2.4 for GSNPSID 0xc120 and GCTL 0xc110; GHWPARAMS from 0xc140 is [hypothesis: from memory]]
DWC3_M5 = [(0xc120, "GSNPSID", SI), (0xc110, "GCTL", PRE), (0xc118, "GSTS", PRE)] + [(0xc140 + 4 * i, "GHWPARAMS%d" % i, SI) for i in range(8)] + [(0xc600, "GHWPARAMS8", SI)]
# xHCI capability registers (xHCI spec, public) [hypothesis: positions from the spec, not re-read today]
XHCI_CAP = [(0x00, "CAPLENGTH/HCIVERSION", SI), (0x04, "HCSPARAMS1", SI), (0x08, "HCSPARAMS2", SI), (0x0c, "HCSPARAMS3", SI),
            (0x10, "HCCPARAMS1", SI), (0x14, "DBOFF", SI), (0x18, "RTSOFF", SI), (0x1c, "HCCPARAMS2", SI)]
XHCI_DEBUG_CAP_ID = 0x0a        # [hypothesis: xHCI spec table of extended capability ids]
PORTS_MAX = 4
XECP_WALK_MAX = 16
XHCI_WINDOW = 0x8000            # the xHCI register file stays inside the first 32 KB of the DWC3 window [verified: usb-route 7 item 5]
# pipehandler [verified: tools/m3a/ehw2.py PIPE rows, re/m3b-usb-display-windows.md 2.2]
PIPE_REGS = [(0x0c, "MUX_CTRL", PRE), (0x1c, "AON_GEN", PRE), (0x20, "NONSELECTED_OVERRIDE", PRE)]

PIPE_MIN_SIZE = 0x24            # the three pipehandler words end at +0x24
CAPLENGTH_RANGE = (0x20, 0x100)


def is_hyp(block, name):
    """Rows whose OFFSET is [hypothesis] (not verified against a public source today): GHWPARAMS0..8 (0xc140..0xc15c = 0..7; 0xc600 = 8)
    and every xHCI register (positions from the xHCI spec, not re-read)."""
    return block == "xHCI" or name.startswith("GHWPARAMS")


PRTCAPDIR_NAME = {1: "host", 2: "device", 3: "otg"}      # DWC3 GCTL[13:12]; 0 reserved [hypothesis: public DWC3 documentation]

# properties of the dumped ADT nodes whose VALUE is never printed (identifying data); name and length only
REDACT = ("serial", "mac", "uuid", "ecid", "chip-id", "seed", "random", "nonce", "key")

VERDICTS = ("AlreadyBypass", "CanSetBypass", "LockedTranslating", "ErrorPending", "NoBypassSupport")


class WriteForbidden(AttributeError):
    """Raised by ReadOnlyProxy for any proxy method other than the three read-side ones."""


class ReadOnlyProxy:
    """The only way this module touches the proxy. Forwards read32, set_exc_guard, get_exc_count; anything else raises."""
    _ALLOWED = ("read32", "set_exc_guard", "get_exc_count")

    def __init__(self, proxy):
        self.__p = proxy

    def read32(self, addr):
        return self.__p.read32(addr)

    def set_exc_guard(self, mode):
        return self.__p.set_exc_guard(mode)

    def get_exc_count(self):
        return self.__p.get_exc_count()

    def __getattr__(self, name):                    # only called for names that do not exist on this class
        raise WriteForbidden("ehw3 is read-only: proxy method %r is not available" % name)


class StopDay(Exception):
    """A read faulted: the day stops (exit 3)."""


class FaultReader(e2.Reader):
    """ehw2.Reader plus: announce each read on stderr BEFORE issuing it, and stop the run on the first fault."""

    def __init__(self, p, trail):
        super().__init__(p)
        self.trail = trail
        self.last = None

    def read(self, addr, name):
        self.last = (addr, name)
        self.trail("[read] %s %s" % (fmt_addr(addr), name))
        v = self.r32(addr)
        if v is None:
            raise StopDay("read of %s (%s) faulted" % (fmt_addr(addr), name))
        return v


def fmt_addr(a):
    """0x3_82f0_0060 style (the form of the design document)."""
    return "0x%x_%04x_%04x" % (a >> 32, (a >> 16) & 0xffff, a & 0xffff)


# ---------------------------------------------------------------- pure decision core
def dart_verdict(insts):
    """insts: list of two dicts {params2, config, streams_enable, error, tcr:{sid:value}} (None = not measured).
    Returns (verdict, detail). Precedence follows DESIGN-IN-THE-SMALL 3.2: already-bypass first (nothing to write), then the three
    refusals in rule order (locked, error pending, no bypass support), then NoEnabledStream (no stream 0/1 enabled), else CanSetBypass. 'Unmeasured' (tool-only) when data is missing."""
    need = ("params2", "config", "streams_enable", "error")
    for i in insts:
        if i is None or any(i.get(k) is None for k in need):
            return "Unmeasured", "a DART instance was not read"
    relevant = []
    for n, i in enumerate(insts):
        for sid in (0, 1):
            if i["streams_enable"] >> sid & 1:
                relevant.append((n, sid))
    det = {"enabled_streams": ["dart%d.s%d" % r for r in relevant],
           "other_enabled_streams": ["dart%d.s%d" % (n, sid) for n, i in enumerate(insts) for sid in range(2, 32) if i["streams_enable"] >> sid & 1]}
    if relevant and all(insts[n]["tcr"].get(sid) is not None and (insts[n]["tcr"][sid] >> 8 & 1) and (insts[n]["tcr"][sid] >> 12 & 1)
                        and not (insts[n]["tcr"][sid] >> 7 & 1) for n, sid in relevant):
        return "AlreadyBypass", det
    if any(i["config"] >> 15 & 1 for i in insts):
        return "LockedTranslating", det
    if any(i["error"] >> 31 & 1 for i in insts):
        return "ErrorPending", det
    if any(not (i["params2"] & 1) for i in insts):
        return "NoBypassSupport", det
    if not relevant:
        return "NoEnabledStream", det           # unlocked and able, but streams 0/1 are not enabled: a write limited to enabled streams changes nothing
    return "CanSetBypass", det


# ---------------------------------------------------------------- power gates from the ADT
def gate_entries(adt, path, devs, skipped=None):
    """[(device id, name, PS register address)] of the die-0 clock-gates of an ADT node, or (None, reason). Unresolvable = refuse.
    With a `skipped` list, ehw2.resolve_node_gates may leave out an all-virtual gate next to real ones (F-54) and describes it there."""
    try:
        node = adt[path]
    except Exception:
        return None, "ADT node %s missing" % path
    cg = node._properties.get("clock-gates")
    if cg is None:
        return None, "%s has no clock-gates property" % path
    cg = list(cg) if hasattr(cg, "__len__") else [cg]
    if not cg:
        return None, "%s clock-gates empty" % path
    # a virtual PMGR device has no PS register: it resolves to its real ancestors, ALL of which must be ACTIVE (see ehw2.resolve_gate)
    out, why = e2.resolve_node_gates(devs, cg, skipped)
    if out is None:
        return None, "%s %s" % (path, why)
    return out, ""


class Power:
    """Result of M0: per-block gate state. ok(block) -> (bool, reason)."""

    def __init__(self):
        self.warnings = []
        self.blocks = {}            # key -> {"ok": bool, "why": str, "gates": [{id,name,addr,value,state}]}

    def ok(self, key):
        b = self.blocks.get(key)
        return (b["ok"], b["why"]) if b else (False, "M0 did not evaluate %s" % key)


def read_ps(rd, addr, name):
    return rd.read(addr, "PS " + name)


def step_m0(rd, adt, devs, ctl, ps_base, say, rows, pw=None):
    pw = pw if pw is not None else Power()
    say("== M0 power (each block has its own gate; ACTIVE required; M0 reads only PMGR PS words) ==")
    for key, kind in (("dart-usb", "dart"), ("usb-drd", "drd"), ("atc-phy", "phy")):
        path = ADT_NODES[kind] % ctl
        skipped = []
        ents, why = gate_entries(adt, path, devs, skipped)
        for w in skipped:
            w = "%s %s" % (path, w)
            say("  M0 WARNING: " + w)
            pw.warnings.append(w)
        blk = {"ok": False, "why": why, "gates": [], "path": path}
        if ents:
            allok, reasons = True, []
            for i, nm, addr in ents:
                v = read_ps(rd, addr, nm)
                st = (v >> 4) & 0xf
                flagged = bool(v >> 11 & 1 or v >> 10 & 1)          # PARENT_OFF / DEV_DISABLE
                active = st == PS_ACTIVE and not flagged
                blk["gates"].append({"id": i, "name": nm, "addr": addr, "value": v, "active": active})
                say("  M0 %-8s %-14s PS %s = 0x%08x  %s %s" % (key, nm, fmt_addr(addr), v, e2.decode_ps(v), "ACTIVE" if active else "NOT-ACTIVE"))
                rows.append({"step": "M0", "block": key, "name": "PS " + nm, "addr": addr, "value": v, "tag": "HW", "life": SI})
                if not active:
                    allok = False
                    reasons.append("gate %s %s (0x%08x)" % (nm, "has PARENT_OFF/DEV_DISABLE set" if st == PS_ACTIVE else "not ACTIVE", v))
            blk["ok"], blk["why"] = allok, "; ".join(reasons)
        else:
            blk["hard"] = True                              # gate not derivable: hard stop (reported by run())
        pw.blocks[key] = blk
    # cross-check: the named domains of the Linux PMGR dtsi (atc<N>_usb, _usb_aon, _common); informational, plus the extra M6 guard
    say("  M0 cross-check (named domains, not the guard except atc-common for M6):")
    named = {}
    for nm in ("atc%d_usb" % ctl, "atc%d_usb_aon" % ctl, "atc%d_common" % ctl):
        k, off = e2.PS[nm]
        base = ps_base[k]
        if base is None:
            say("    XCHECK %-14s PMGR%d base not in the ADT: not read" % (nm, k))
            if nm.endswith("common"):
                pw.blocks["atc-common"] = {"ok": False, "why": "PMGR base for %s unknown" % nm, "gates": [], "path": nm, "hard": True}
            continue
        v = read_ps(rd, base + off, nm)
        active = (v >> 4) & 0xf == PS_ACTIVE and not (v >> 11 & 1 or v >> 10 & 1)
        named[nm] = active
        say("    XCHECK %-14s PS %s = 0x%08x  %s" % (nm, fmt_addr(base + off), v, e2.decode_ps(v)))
        rows.append({"step": "M0", "block": "xcheck", "name": "PS " + nm, "addr": base + off, "value": v, "tag": "HW", "life": SI})
        if nm.endswith("common"):
            pw.blocks["atc-common"] = {"ok": active, "why": "" if active else "gate %s not ACTIVE (0x%08x)" % (nm, v),
                                       "gates": [{"name": nm, "addr": base + off, "value": v, "active": active}], "path": nm}
    adt_up = [pw.blocks[k] for k in ("usb-drd", "dart-usb") if pw.blocks[k]["gates"]]
    if len(adt_up) == 2 and len(named) >= 2:
        adt_ok = all(b["ok"] for b in adt_up)
        nm_ok = named.get("atc%d_usb" % ctl) and named.get("atc%d_usb_aon" % ctl)
        if bool(adt_ok) != bool(nm_ok):
            w = "named domains atc%d_usb/_usb_aon say %s but the ADT gates of usb-drd%d/dart-usb%d say %s" % (
                ctl, "ACTIVE" if nm_ok else "not ACTIVE", ctl, ctl, "ACTIVE" if adt_ok else "not ACTIVE")
            say("  M0 WARNING: " + w)
            pw.warnings.append(w)
    return pw


# ---------------------------------------------------------------- address agreement with the ADT
def adt_agree(adt, idx, path, reg, const):
    """('match'|'absent'|'mismatch', adt_addr_or_None). Mismatch = the ADT names another address for that slot: refuse."""
    a = None
    if path is not None:
        try:
            a = adt[path].get_reg(reg)[0]
        except Exception:
            a = None
    if a is not None:
        if const is not None and a != const:
            return "mismatch", a
        return "match", a
    if const is not None and const in idx:
        return "match", const
    return "absent", None


def adt_regs(adt, path):
    """[(addr, size)] of every reg entry of an ADT node, [] if the node is missing."""
    try:
        node = adt[path]
        return [node.get_reg(i) for i in range(len(node._properties.get("reg", [])))]
    except Exception:
        return []


class Run:
    def __init__(self, rd, adt, ctl, say, trail):
        self.rd, self.adt, self.ctl, self.say, self.trail = rd, adt, ctl, say, trail
        self.rows, self.refused, self.power, self.hard = [], [], None, None
        self.idx = e2.adt_index(adt)
        self.tbl = CTL[ctl]
        self.dart = [dict(params2=None, config=None, streams_enable=None, error=None, tcr={}) for _ in range(2)]
        self.dart_read = [False, False]
        self.prtcapdir = None
        self.verdict_result = None
        self.xhci = {}
        self.adt_dump = {}
        self.ram = {}

    # -- one row
    def row(self, step, block, name, addr, life):
        v = self.rd.read(addr, "%s %s" % (block, name))
        self.rows.append({"step": step, "block": block, "name": name, "addr": addr, "value": v, "tag": "HW", "life": life,
                          "hypothesis": is_hyp(block, name)})
        return v

    def line(self, step, block, name, addr, v, life, dec=""):
        self.say("%s %s %s @%s = 0x%08x [HW|%s]%s%s" % (step, block, name, fmt_addr(addr), v, life,
                                                       " [offset: hypothesis]" if is_hyp(block, name) else "", (" " + dec) if dec else ""))

    def refuse(self, step, block, why, hard=False):
        """Soft (block not ACTIVE): skip this block only. Hard (gate not derivable, PMGR table untrusted, ADT address disagreement):
        every later hardware step is skipped; only M0, M7, M8 still run."""
        if hard:
            self.say("%s %s REFUSED: %s -> HARD STOP: no further hardware read (M7 and M8 still run)" % (step, block, why))
            self.hard = self.hard or "%s %s: %s" % (step, block, why)
        else:
            self.say("%s %s REFUSED: %s (nothing of this block was read)" % (step, block, why))
        self.refused.append({"step": step, "block": block, "why": why, "hard": hard})
        self.rows.append({"step": step, "block": block, "name": "-", "addr": None, "value": None, "tag": "REFUSED", "life": None, "note": why})

    def guard(self, step, block, keys):
        for k in keys:
            ok, why = self.power.ok(k)
            if not ok:
                self.refuse(step, block, "%s gate: %s" % (k, why or "not derivable"), hard=self.power.blocks.get(k) is None or bool(self.power.blocks[k].get("hard", False)))
                return False
        return True

    def skipped(self, step):
        if self.hard:
            self.say("%s SKIPPED: hard stop (%s)" % (step, self.hard))
            return True
        return False

    # -- DART M1..M3
    def dart_steps(self, steps):
        names = ("DART0", "DART1")
        for step, regs in (("M1", DART_M1), ("M2", DART_M2), ("M3", DART_M3)):
            if step not in steps or self.skipped(step):
                continue
            self.say("== %s DART %s ==" % (step, ", ".join("%s @%s" % (n, fmt_addr(a)) for n, a in zip(names, self.tbl["dart"]))))
            for n, base in enumerate(self.tbl["dart"]):
                if self.hard or not self.guard(step, names[n], ["dart-usb"]):
                    continue
                regs_adt = [a for a, _z in adt_regs(self.adt, ADT_NODES["dart"] % self.ctl)]
                st = "match" if base in regs_adt else ("mismatch" if regs_adt else "absent")
                if st != "match":
                    self.refuse(step, names[n], "%s reg entries %s do not contain %s (%s)" % (
                        ADT_NODES["dart"] % self.ctl, [fmt_addr(a) for a in regs_adt] or "none", fmt_addr(base), st), hard=True)
                    continue
                self.say("  %s %s adt=%s" % (step, names[n], st))
                for off, nm, life in regs:
                    v = self.row(step, names[n], nm, base + off, life)
                    self.dart_read[n] = True
                    self._dart_store(n, nm, v)
                    self.line(step, names[n], nm, base + off, v, life, self._dart_dec(nm, v))

    def _dart_store(self, n, nm, v):
        d = self.dart[n]
        key = {"PARAMS2": "params2", "CONFIG": "config", "STREAMS_ENABLE": "streams_enable", "ERROR": "error"}.get(nm)
        if key:
            d[key] = v
        elif nm.startswith("TCR"):
            d["tcr"][int(nm[3:])] = v

    @staticmethod
    def _dart_dec(nm, v):
        if nm == "CONFIG":
            return "lock=%d" % (v >> 15 & 1)
        if nm == "PARAMS1":
            return "page_shift=%d" % (v >> 24 & 0xf)
        if nm == "PARAMS2":
            return "bypass_supported=%d" % (v & 1)
        if nm == "ERROR":
            return "error_flag=%d" % (v >> 31 & 1)
        if nm.startswith("TCR"):
            return "translate=%d bypass_dart=%d bypass_dapf=%d" % (v >> 7 & 1, v >> 8 & 1, v >> 12 & 1)
        if nm.startswith("TTBR"):
            return "valid=%d addr=0x%x" % (v >> 31, (v & 0x7fffffff) << 12)
        return ""

    def verdict(self):
        insts = []
        for n in range(2):
            d = self.dart[n]
            ok = self.dart_read[n] and all(d[k] is not None for k in ("params2", "config", "streams_enable", "error")) and d["tcr"]
            insts.append(d if ok else None)
        v, det = dart_verdict(insts)
        tcr = ",".join("%08x" % (self.dart[n]["tcr"].get(0) or 0) if self.dart[n]["tcr"] else "-" for n in range(2))
        cfg = ",".join("%08x" % self.dart[n]["config"] if self.dart[n]["config"] is not None else "-" for n in range(2))
        self.say("VERDICT DART ctl%d = %s  cfg=%s tcr0=%s  (inputs: lock bit and PARAMS state-independent; TCR/STREAMS_ENABLE/ERROR pre-shutdown, "
                 "so this is the pre-shutdown verdict; the post-hand-over verdict comes from G1b)" % (self.ctl, v, cfg, tcr))
        if isinstance(det, dict):
            self.say("  enabled streams of 0/1: %s" % (", ".join(det["enabled_streams"]) or "none"))
            if det["other_enabled_streams"]:
                self.say("  note: streams above 1 are enabled too: %s (the design writes only streams 0/1)" % ", ".join(det["other_enabled_streams"]))
            if v == "NoEnabledStream":
                self.say("  note: no stream 0/1 is enabled in STREAMS_ENABLE: a write limited to enabled streams would change nothing")
        self.verdict_result = {"verdict": v, "detail": det, "config": cfg, "tcr0": tcr, "basis": PRE}
        return v

    # -- DWC3 M5 then M4
    def dwc3_guard(self, step):
        if self.skipped(step):
            return False
        ok, why = self.power.ok("usb-drd")
        if not ok:
            self.refuse(step, "DWC3", "usb-drd gate: %s" % (why or "not derivable"))
            return False
        base = self.tbl["dwc3"]
        st, a = adt_agree(self.adt, self.idx, ADT_NODES["drd"] % self.ctl, 0, base)
        if st == "mismatch":
            self.refuse(step, "DWC3", "ADT reg[0] of %s is %s, table says %s" % (ADT_NODES["drd"] % self.ctl, fmt_addr(a), fmt_addr(base)), hard=True)
            return False
        self.say("  %s DWC3 @%s adt=%s" % (step, fmt_addr(base), st))
        return True

    def m5(self):
        self.say("== M5 DWC3 global registers @%s (guard: usb-drd) ==" % fmt_addr(self.tbl["dwc3"]))
        if not self.dwc3_guard("M5"):
            return
        base = self.tbl["dwc3"]
        for off, nm, life in DWC3_M5:
            v = self.row("M5", "DWC3", nm, base + off, life)
            dec = ""
            if nm == "GCTL":
                self.prtcapdir = v >> 12 & 3
                dec = "PRTCAPDIR=%d(%s)" % (self.prtcapdir, PRTCAPDIR_NAME.get(self.prtcapdir, "reserved"))
            elif nm == "GSNPSID":
                dec = "family=0x%04x" % (v >> 16)
            elif nm == "GSTS":
                dec = "CURMOD=%d" % (v & 3)
            elif nm == "GHWPARAMS0":
                dec = "[hypothesis] bus address width is in this word: decode against the DWC3 databook before use"
            self.line("M5", "DWC3", nm, base + off, v, life, dec)

    def m4(self):
        self.say("== M4 xHCI @%s (guard: usb-drd; only if PRTCAPDIR = host) ==" % fmt_addr(self.tbl["dwc3"]))
        if not self.dwc3_guard("M4"):
            return
        base = self.tbl["dwc3"]
        if self.prtcapdir is None:                       # M4 selected without M5: read GCTL here, once
            v = self.row("M4", "DWC3", "GCTL", base + 0xc110, PRE)
            self.prtcapdir = v >> 12 & 3
            self.line("M4", "DWC3", "GCTL", base + 0xc110, v, PRE, "PRTCAPDIR=%d(%s)" % (self.prtcapdir, PRTCAPDIR_NAME.get(self.prtcapdir, "reserved")))
        if self.prtcapdir != 1:
            mode = PRTCAPDIR_NAME.get(self.prtcapdir, "reserved")
            self.say("M4 xHCI not valid in device mode (PRTCAPDIR=%d %s): capability, operational and extended-capability registers not read" % (self.prtcapdir, mode))
            self.rows.append({"step": "M4", "block": "xHCI", "name": "-", "addr": None, "value": None, "tag": "NOT-VALID", "life": None,
                              "note": "not valid in device mode (PRTCAPDIR=%d %s)" % (self.prtcapdir, mode)})
            self.xhci = {"valid": False, "reason": "not valid in device mode", "prtcapdir": self.prtcapdir}
            return
        cap = {}
        for off, nm, life in XHCI_CAP:
            v = self.row("M4", "xHCI", nm, base + off, life)
            cap[nm] = v
            dec = ""
            if off == 0x00:
                dec = "caplength=0x%x hciversion=0x%04x" % (v & 0xff, v >> 16)
            elif nm == "HCSPARAMS1":
                dec = "maxslots=%d maxports=%d" % (v & 0xff, v >> 24)
            elif nm == "HCCPARAMS1":
                dec = "ac64=%d xecp=0x%x" % (v & 1, (v >> 16) << 2)
            self.line("M4", "xHCI", nm, base + off, v, life, dec)
        caplen = cap["CAPLENGTH/HCIVERSION"] & 0xff
        if not (CAPLENGTH_RANGE[0] <= caplen <= CAPLENGTH_RANGE[1]) or caplen % 4:
            self.say("M4 CAPLENGTH 0x%x implausible (range 0x20..0x100, multiple of 4): operational registers not read" % caplen)
            self.xhci = {"valid": False, "reason": "implausible CAPLENGTH 0x%x" % caplen}
            return
        op = base + caplen
        for off, nm in ((0x00, "USBCMD"), (0x04, "USBSTS")):
            v = self.row("M4", "xHCI", nm, op + off, PRE)
            self.line("M4", "xHCI", nm, op + off, v, PRE, "HCH=%d" % (v >> 0 & 1) if nm == "USBSTS" else "R/S=%d" % (v & 1))
        ports = min(cap["HCSPARAMS1"] >> 24, PORTS_MAX)
        for n in range(ports):
            a = op + 0x400 + 0x10 * n
            v = self.row("M4", "xHCI", "PORTSC%d" % (n + 1), a, PRE)
            self.line("M4", "xHCI", "PORTSC%d" % (n + 1), a, v, PRE, "CCS=%d PED=%d speed=%d" % (v & 1, v >> 1 & 1, v >> 10 & 0xf))
        caps_found, off = [], (cap["HCCPARAMS1"] >> 16) << 2
        seen = 0
        while off and seen < XECP_WALK_MAX and off + 4 <= XHCI_WINDOW:
            v = self.row("M4", "xHCI", "XECP@0x%x" % off, base + off, SI)
            cid, nxt = v & 0xff, v >> 8 & 0xff
            caps_found.append({"offset": off, "id": cid})
            self.line("M4", "xHCI", "XECP@0x%x" % off, base + off, v, SI, "id=0x%02x%s next=%d dwords" % (cid, "(debug)" if cid == XHCI_DEBUG_CAP_ID else "", nxt))
            seen += 1
            off = off + (nxt << 2) if nxt else 0
        self.xhci = {"valid": True, "ac64": cap["HCCPARAMS1"] & 1, "hciversion": cap["CAPLENGTH/HCIVERSION"] >> 16, "maxports": cap["HCSPARAMS1"] >> 24,
                     "extended_caps": caps_found, "debug_cap": any(c["id"] == XHCI_DEBUG_CAP_ID for c in caps_found)}

    # -- M6
    def m6(self):
        self.say("== M6 pipehandler (guard: atc-phy AND atc%d_common) ==" % self.ctl)
        if self.skipped("M6") or not self.guard("M6", "PIPE", ["atc-phy", "atc-common"]):
            return
        want = self.tbl["pipe"]
        regs = adt_regs(self.adt, ADT_NODES["drd"] % self.ctl)
        a, size = regs[3] if len(regs) > 3 else (None, 0)
        st = "match" if a == want and size >= PIPE_MIN_SIZE else "mismatch"
        if st != "match":
            self.refuse("M6", "PIPE", "usb-drd%d reg[3] is %s (size 0x%x), need %s with size >= 0x%x" % (
                self.ctl, fmt_addr(a) if a is not None else "absent", size, fmt_addr(want), PIPE_MIN_SIZE), hard=True)
            return
        a = want
        self.say("  M6 PIPE @%s adt=%s" % (fmt_addr(a), st))
        for off, nm, life in PIPE_REGS:
            v = self.row("M6", "PIPE", nm, a + off, life)
            self.line("M6", "PIPE", nm, a + off, v, life)

    # -- M7 / M8 (host side)
    def m7(self):
        self.say("== M7 ADT dump (host side, no hardware access; sensitive-looking properties: name and length only) ==")
        for kind in ("dart", "drd", "phy"):
            path = ADT_NODES[kind] % self.ctl
            try:
                node = self.adt[path]
            except Exception:
                self.say("  %s: not in the ADT" % path)
                self.adt_dump[path] = None
                continue
            self.adt_dump[path] = self._dump(node, path, 0)

    def _dump(self, node, path, depth):
        props = {}
        self.say("  %s%s" % ("  " * depth, path))
        for k, v in node._properties.items():
            if any(w in k.lower() for w in REDACT):
                s = "<redacted, %s>" % (len(v) if hasattr(v, "__len__") else "int")
            elif k == "reg":
                try:
                    s = ["%s+0x%x" % (fmt_addr(a), z) for a, z in (node.get_reg(i) for i in range(len(v)))]
                except Exception:
                    s = repr(v)
            else:
                s = self._val(v)
            props[k] = s
            self.say("  %s  %s = %s" % ("  " * depth, k, s))
        kids = {}
        if depth < 2:
            for c in list(getattr(node, "_children", []) or []):
                nm = getattr(c, "name", None) or getattr(c, "_path", "?")
                kids[str(nm)] = self._dump(c, "%s/%s" % (path, nm), depth + 1)
        return {"properties": props, "children": kids}

    @staticmethod
    def _val(v):
        if isinstance(v, (bytes, bytearray)):
            return v[:64].hex() + ("..(%d bytes)" % len(v) if len(v) > 64 else "")
        if isinstance(v, int):
            return "0x%x" % v
        if isinstance(v, (list, tuple)):
            return ["0x%x" % x if isinstance(x, int) else str(x) for x in v][:32]
        return str(v)

    def m8(self):
        self.say("== M8 memory map: RAM below 4 GB? (host side, from the ADT) ==")

        def num(x):
            if isinstance(x, int):
                return x
            if isinstance(x, (bytes, bytearray)) and len(x) == 8:
                return int.from_bytes(x, "little")
            return None
        base = size = None
        try:
            ch = self.adt["/chosen"]._properties
            base, size = num(ch.get("dram-base")), num(ch.get("dram-size"))
        except Exception:
            pass
        below = []
        try:
            for k, v in self.adt["/chosen/memory-map"]._properties.items():
                if isinstance(v, (bytes, bytearray)) and len(v) == 16:
                    a, s = int.from_bytes(v[:8], "little"), int.from_bytes(v[8:], "little")
                elif isinstance(v, (list, tuple)) and len(v) == 2 and all(isinstance(x, int) for x in v):
                    a, s = v
                else:
                    continue
                if s and a < GB4:
                    below.append({"name": k, "start": a, "size": s})
        except Exception:
            pass
        if base is None:
            ans = "UNKNOWN"
            self.say("  /chosen dram-base not available: cannot tell")
        else:
            ans = "YES" if base < GB4 else "NO"
            self.say("  dram-base=%s dram-size=%s" % (fmt_addr(base), "0x%x" % size if size is not None else "?"))
        for b in below:
            self.say("  memory-map region below 4 GB: %s %s +0x%x" % (b["name"], fmt_addr(b["start"]), b["size"]))
        self.say("M8 RAM below 4 GB: %s%s" % (ans, " (expected: NO)" if ans != "NO" else " (as expected)"))
        self.ram = {"below_4gb": ans, "dram_base": base, "dram_size": size, "regions_below_4gb": below}


def run(p, adt, ctl, steps, guard_skip_silent, guard_off, out, trail=None):
    """p must already be a ReadOnlyProxy (main wraps it; tests pass one too). Returns (exit_code, report_dict, lines)."""
    lines = []

    def say(s=""):
        lines.append(s)
        if out:
            out(s)
    trail = trail or (lambda s: None)
    steps = [s for s in STEP_ORDER if s in steps or s == "M0"]
    code, guard_set, R = 0, False, None
    try:
        p.set_exc_guard(guard_skip_silent)
        guard_set = True
        rd = FaultReader(p, trail)
        say("== ehw3: read-only, controller %d; guard SKIP|SILENT set before the first read; a fault stops the run ==" % ctl)
        say("tags: [HW|state-independent] valid whatever m1n1 did; [HW|pre-shutdown] valid only before m1n1's USB shutdown at hand-over")
        R = Run(rd, adt, ctl, say, trail)
        ps_base = {}
        for k, (const, path) in {0: (e2.PMGR0, "/arm-io/pmgr"), 1: (e2.PMGR1, None)}.items():
            ps_base[k] = e2.resolve(adt, R.idx, "PMGR%d" % k, path, 0, const, say)
        devs = e2.pmgr_devices(adt, say)
        R.power = Power()                  # set before the step: a stop inside it keeps the warnings for the JSON
        step_m0(rd, adt, devs, ctl, ps_base, say, R.rows, R.power)
        for key, blk in R.power.blocks.items():
            if blk.get("hard"):
                R.refuse("M0", key, "gate not derivable: %s" % (blk["why"] or "PMGR base unknown") + ("" if devs else " (PMGR device table untrusted)"), hard=True)
        if "M1" in steps or "M2" in steps or "M3" in steps:
            R.dart_steps(steps)
            if all(R.dart_read) and all(s in steps for s in ("M1", "M2")):
                R.verdict()
            else:
                R.verdict_result = {"verdict": "Unmeasured", "detail": "M1 and M2 not both read for both instances", "basis": PRE}
                say("VERDICT DART ctl%d = Unmeasured (M1+M2 not read for both instances)" % ctl)
        if "M5" in steps:
            R.m5()
        if "M4" in steps:
            R.m4()
        if "M6" in steps:
            R.m6()
        if "M7" in steps:
            R.m7()
        if "M8" in steps:
            R.m8()
        code = 2 if R.refused else 0
        say("done: %d reads, %d faulted, %d block(s) refused%s" % (rd.reads, rd.faults, len(R.refused), "  -> exit 2" if R.refused else "") + ("  [HARD STOP: %s]" % R.hard if R.hard else ""))
    except StopDay as e:
        code = 3
        say("STOP: %s. The day stops: do not retry; reboot the target; record the register read last (stderr trail)." % e)
    finally:
        if guard_set:
            p.set_exc_guard(guard_off)
    rep = {"tool": "ehw3", "version": 1, "ctl": ctl, "steps": steps, "exit": code,
           "read_only": True, "hard_stop": R.hard if R else None, "warnings": R.power.warnings if R and R.power else [], "rows": R.rows if R else [], "refused": R.refused if R else [],
           "power": {k: {"ok": b["ok"], "why": b["why"], "path": b.get("path"), "gates": b["gates"]} for k, b in (R.power.blocks.items() if R and R.power else [])},
           "dart_verdict": R.verdict_result if R else None,
           "prtcapdir": R.prtcapdir if R else None, "xhci": R.xhci if R else {}, "adt": R.adt_dump if R else {}, "ram": R.ram if R else {}}
    return code, rep, lines


# ---------------------------------------------------------------- dry run
def dry_run(ctl, steps, say):
    t = CTL[ctl]
    steps = [s for s in STEP_ORDER if s in steps or s == "M0"]
    say("== ehw3 DRY RUN ctl%d: nothing is sent to any proxy; this is the read plan (the ADT is consulted at run time for gates and agreement) ==" % ctl)
    say("proxy calls used: set_exc_guard(SKIP|SILENT) once, then read32 each followed by get_exc_count, set_exc_guard(OFF) at exit; no write method exists")
    names = ("DART0", "DART1")
    for s in steps:
        if s == "M0":
            say("M0 power: PS word of every clock-gate of %s, %s, %s (die 0, PMGR device table); cross-check atc%d_usb, atc%d_usb_aon, atc%d_common"
                % (ADT_NODES["drd"] % ctl, ADT_NODES["dart"] % ctl, ADT_NODES["phy"] % ctl, ctl, ctl, ctl))
        elif s in ("M1", "M2", "M3"):
            regs = {"M1": DART_M1, "M2": DART_M2, "M3": DART_M3}[s]
            for n, base in enumerate(t["dart"]):
                for off, nm, life in regs:
                    say("%s %s %s @%s [%s] guard=dart-usb" % (s, names[n], nm, fmt_addr(base + off), life))
        elif s == "M5":
            for off, nm, life in DWC3_M5:
                say("M5 DWC3 %s @%s [%s]%s guard=usb-drd" % (nm, fmt_addr(t["dwc3"] + off), life, " [offset: hypothesis]" if is_hyp("DWC3", nm) else ""))
        elif s == "M4":
            for off, nm, life in XHCI_CAP:
                say("M4 xHCI %s @%s [%s] [offset: hypothesis] guard=usb-drd, only if PRTCAPDIR=host" % (nm, fmt_addr(t["dwc3"] + off), life))
            say("M4 xHCI USBCMD, USBSTS @CAPLENGTH+0/+4, PORTSC1..%d @CAPLENGTH+0x400+0x10*n, extended capabilities from HCCPARAMS1.xECP (max %d) "
                "[%s] [offset: hypothesis] guard=usb-drd, only if PRTCAPDIR=host" % (PORTS_MAX, XECP_WALK_MAX, PRE))
        elif s == "M6":
            for off, nm, life in PIPE_REGS:
                say("M6 PIPE %s @%s+0x%x [%s] guard=atc-phy+atc%d_common"
                    % (nm, fmt_addr(t["pipe"]), off, life, ctl))
        elif s == "M7":
            say("M7 ADT dump of %s, %s, %s (host side)" % (ADT_NODES["dart"] % ctl, ADT_NODES["drd"] % ctl, ADT_NODES["phy"] % ctl))
        elif s == "M8":
            say("M8 RAM below 4 GB? from ADT /chosen dram-base and /chosen/memory-map (host side)")
    say("never read: I2C0/tipd, PHY power-up registers, Apple vendor block, STREAM_COMMAND/STREAM_SELECT, anything of an unpowered block")


def main(argv=None):
    ap = argparse.ArgumentParser(description="E-HW3 read-only USB/DART measurement over the m1n1 proxy (gate G1)")
    ap.add_argument("--ctl", type=int, choices=(0, 1), default=0, help="USB controller (default 0)")
    ap.add_argument("--step", action="append", choices=STEP_ORDER, help="step(s) to run (repeatable; default all; M0 always runs)")
    ap.add_argument("--dry-run", action="store_true", help="print the read plan, make no proxy call")
    ap.add_argument("--out", help="also write the report as JSON to this file")
    a = ap.parse_args(argv)
    steps = a.step or list(STEP_ORDER)

    def out(s):
        print(s, flush=True)

    def trail(s):
        print(s, file=sys.stderr, flush=True)
    if a.dry_run:
        dry_run(a.ctl, steps, out)
        return 0
    try:
        from m1n1.proxy import UartInterface, M1N1Proxy, GUARD            # never m1n1.setup
        from m1n1.proxyutils import ProxyUtils, bootstrap_port
        iface = UartInterface()
        raw = M1N1Proxy(iface, debug=False)
        bootstrap_port(iface, raw)
        adt = ProxyUtils(raw).adt
    except Exception as e:
        print("ehw3: cannot open the m1n1 proxy: %s %s" % (type(e).__name__, e2.scrub(e)), file=sys.stderr)
        return 1
    code, rep, _ = run(ReadOnlyProxy(raw), adt, a.ctl, steps, GUARD.SKIP | GUARD.SILENT, GUARD.OFF, out, trail)
    if a.out and code in (0, 2):                        # no JSON after exit 3 (fault) or an exception: the text report is the record
        with open(a.out, "w") as f:                     # host-side report file, not a proxy write
            json.dump(rep, f, indent=1, sort_keys=True, default=str)
            print(file=f)
    return code


if __name__ == "__main__":
    sys.exit(main())
