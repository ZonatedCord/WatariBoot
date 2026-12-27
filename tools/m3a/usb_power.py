# SPDX-License-Identifier: MIT
"""watari-usb gate G1b: the READ-ONLY power check the loader runs before it sends `wel2.usb=probe`.

What it does: for one USB controller (0 or 1) it reads the PMGR power-state (PS) register of the domain that gates each block the
layer will map (the DWC3 core, the two DART streams) and returns the mask for `wel2.usb.powered=`: bit 0 usb-drd, bit 1 dart-usb
stream 0, bit 2 dart-usb stream 1. A block counts as powered only if EVERY gate it has reads ACTUAL == 0xf (ACTIVE).
The gates come from the same two sources as tools/m3a/ehw2.py and that module's own constants and helpers are used, not copies:
  1. the ADT: every die-0 clock-gate of the node, virtual PMGR devices resolved to their real ancestors (ehw2.resolve_node_gates over ehw2.pmgr_devices; an all-virtual
     gate next to real ones is skipped with a WARNING, F-54), `usb-drd<N>` and `dart-usb<N>` [verified:
     docs/design/watari-usb/DESIGN-IN-THE-SMALL.md section 4];
  2. the static table of ehw2 (PS name -> PMGR window and offset, e.g. atc0_usb = PMGR1 + 0x98), used as the cross-check and as the
     fallback when the ADT has no usable gate [verified: usb-route 1.1, from the Linux PMGR dtsi, as ehw2.py cites].
If both are known and differ, both must be ACTIVE (stricter, never one of the two guessed). The ADT `reg` of usb-drd<N> must equal
the constant the layer's window table uses, otherwise the layer would map the wrong address: refused.
No write of any kind: the only target call is `ps_read(addr)` (a 32-bit read inside the always-on PMGR windows). This module never
imports m1n1 itself.
"""
import importlib.util
import os

HERE = os.path.dirname(os.path.abspath(__file__))

BIT_DWC3, BIT_DART0, BIT_DART1 = 0, 1, 2
POWERED_ALL = 0x7
BLOCK_NAMES = {BIT_DWC3: "usb-drd (DWC3)", BIT_DART0: "dart-usb stream 0", BIT_DART1: "dart-usb stream 1"}


def load_ehw2():
    """The sibling ehw2.py, imported by path (it only imports argparse, struct, sys at module level; m1n1 only inside its main)."""
    spec = importlib.util.spec_from_file_location("ehw2_for_usb_power", os.path.join(HERE, "ehw2.py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def ps_addr(ehw2, name):
    """Absolute address of a PS register of the static table (PMGR window + offset)."""
    which, off = ehw2.PS[name]
    return (ehw2.PMGR1 if which else ehw2.PMGR0) + off


def static_gate_name(ehw2, ctl, bit):
    """The PS name the static table of ehw2 gives to a block of controller `ctl` (DWC3 entry, DART entries 'a' / 'b')."""
    if bit == BIT_DWC3:
        return ehw2.DWC3[ctl][4]
    want = "dart-usb%d %s" % (ctl, "a" if bit == BIT_DART0 else "b")
    for spec in ehw2.DARTS:
        if spec[0] == want:
            return spec[4]
    raise KeyError(want)


def window_const(ehw2, ctl, bit):
    """The address the ehw2 table (and the layer's window table) have for the block."""
    if bit == BIT_DWC3:
        return ehw2.DWC3[ctl][3]
    want = "dart-usb%d %s" % (ctl, "a" if bit == BIT_DART0 else "b")
    for spec in ehw2.DARTS:
        if spec[0] == want:
            return spec[3]
    raise KeyError(want)


class PowerError(Exception):
    pass


def adt_gates(ehw2, adt, node, devs, say=None, skipped=None):
    """([(device id, name, PS register address)], reason): every real PMGR device behind the die-0 clock-gates of an ADT node, virtual
    devices resolved to their real ancestors (ehw2.resolve_node_gates, the same code ehw3.py uses). ([], reason) if any gate cannot be
    resolved: the caller then relies on the static table alone, which is always read. `skipped` as in ehw2.resolve_node_gates (F-54);
    without it an all-virtual gate is a refusal."""
    try:
        cg = adt[node]._properties.get("clock-gates")
        if cg is None:
            return [], "no clock-gates property"
        cg = list(cg) if hasattr(cg, "__len__") else [cg]
        if not cg:
            return [], "clock-gates empty"
        out, why = ehw2.resolve_node_gates(devs, cg, skipped)
        return (out, "") if out is not None else ([], why)
    except Exception as e:
        return [], "%s %s" % (type(e).__name__, e)


def check(target, ctl, say, ehw2=None):
    """Read the gates and return (mask, rows). rows: one (bit, name, ok, text) per block, for the printed table.
    `target` provides ps_read(addr) -> int or None, and `adt` (an m1n1 ADT object or None)."""
    if ctl not in (0, 1):
        raise PowerError("controller must be 0 or 1")
    ehw2 = ehw2 or load_ehw2()
    adt = getattr(target, "adt", None)
    devs = {}
    if adt is not None:
        try:
            devs = ehw2.pmgr_devices(adt, say)
        except Exception as e:                      # a malformed ADT is not a reason to guess: fall back to the static table only
            say("  (ADT PMGR table not used: %s %s)" % (type(e).__name__, e))
            devs = {}
    mask, rows, warned = 0, [], set()
    for bit in (BIT_DWC3, BIT_DART0, BIT_DART1):
        name = BLOCK_NAMES[bit]
        gates = []                                   # (label, address)
        adt_note = ""
        sname = static_gate_name(ehw2, ctl, bit)
        gates.append(("static %s" % sname, ps_addr(ehw2, sname)))
        node = "/arm-io/usb-drd%d" % ctl if bit == BIT_DWC3 else "/arm-io/dart-usb%d" % ctl
        if adt is not None and devs:
            skipped = []
            found, wwhy = adt_gates(ehw2, adt, node, devs, skipped=skipped)
            for w in skipped:
                if (node, w) not in warned:          # both DART bits visit the same node
                    warned.add((node, w))
                    say("  WARNING: %s %s" % (node, w))
            for gid, gname, a in found:
                if a == gates[0][1]:
                    if " = ADT " not in gates[0][0]:
                        gates[0] = (gates[0][0] + " = ADT %s (%s)" % (node, gname), a)
                elif all(a != g[1] for g in gates):
                    gates.append(("ADT %s %s" % (node, gname), a))
            adt_note = wwhy
        why = []
        ok = True
        if adt is not None and bit == BIT_DWC3:
            try:
                reg0 = adt[node].get_reg(0)[0]
            except Exception:
                reg0 = None
            want = window_const(ehw2, ctl, bit)
            if reg0 is not None and reg0 != want:
                ok = False
                why.append("ADT %s reg[0] = 0x%x but the layer's window is 0x%x" % (node, reg0, want))
        for label, addr in gates:
            v = target.ps_read(addr)
            if v is None:
                ok = False
                why.append("%s PS @0x%x unreadable" % (label, addr))
            elif (v >> 4) & 0xf != ehw2.PS_ACTIVE:
                ok = False
                why.append("%s PS @0x%x = 0x%08x %s" % (label, addr, v, ehw2.decode_ps(v)))
            else:
                why.append("%s PS @0x%x = 0x%08x ACTIVE" % (label, addr, v))
        if adt_note:                                 # trusted table but a gate does not resolve: refuse, never guess (F-45 review)
            ok = False
            why.append("ADT gates unresolved (%s): block refused" % adt_note)
        if ok:
            mask |= 1 << bit
        rows.append((bit, name, ok, "; ".join(why)))
    return mask, rows


def require_all(target, ctl, say, ehw2=None):
    """The loader's gate: returns the mask (always POWERED_ALL) or raises PowerError naming every block that is not ACTIVE."""
    mask, rows = check(target, ctl, say, ehw2)
    for bit, name, ok, text in rows:
        say("  usb%d %-18s %s  (%s)" % (ctl, name, "ACTIVE" if ok else "NOT ACTIVE", text))
    if mask != POWERED_ALL:
        bad = [name for bit, name, ok, _ in rows if not ok]
        raise PowerError("USB controller %d: %s not ACTIVE: refusing to send wel2.usb=probe (a read of an unpowered block can hang "
                         "the SoC). Try the other controller (--usb-ctl) or power the port" % (ctl, ", ".join(bad)))
    return mask


# ---- G3 ladder rung C: the USB2 PHY and pipehandler of controller 1 (docs/adr/draft-usb-host-ladder.md) --------------------
PHY_CTL = 1
PHY_PIPE, PHY_USB2 = 0x502a84000, 0x502a90000           # as usbport.py CTL[1] and the layer's two windows (el2/boot/usb_windows.c)
PHY_PIPE_MIN_SIZE = 0x24                                # MUX_CTRL, AON_GEN, NONSELECTED_OVERRIDE (ehw3.PIPE_MIN_SIZE)
PHY_USB2_SIZE = 0x20                                    # USBCTL .. MISCTUNE
PHY_NODES = ("/arm-io/atc-phy1", "/arm-io/usb-drd1")
PHY_STATIC = ("atc1_common", "atc1_usb", "atc1_usb_aon")


def require_phy(target, say, ehw2=None):
    """Before wel2.usb.phy=host is sent: every gate of atc-phy1 and usb-drd1 (ADT) and atc1_common/usb/usb_aon (static) ACTIVE, and
    the ADT covers both windows at the layer's addresses. Reads only. PowerError names what failed. Without an ADT it refuses,
    except on a dry run."""
    ehw2 = ehw2 or load_ehw2()
    adt = getattr(target, "adt", None)
    bad, gates = [], [("static %s" % n, ps_addr(ehw2, n)) for n in PHY_STATIC]
    if adt is None:
        if not getattr(target, "dry_run", False):
            raise PowerError("USB PHY: no ADT: the two windows and their gates cannot be checked: refusing wel2.usb.phy=host")
        say("  (dry run, no ADT: static PMGR gates only, the windows are not checked)")
    else:
        try:
            devs = ehw2.pmgr_devices(adt, say)
        except Exception as e:
            raise PowerError("USB PHY: ADT PMGR table not usable (%s %s)" % (type(e).__name__, e))
        for node in PHY_NODES:
            skipped = []
            found, why = adt_gates(ehw2, adt, node, devs, say, skipped)
            for w in skipped:
                say("  WARNING: %s %s" % (node, w))
            if why:
                bad.append("%s gates unresolved (%s)" % (node, why))
            gates += [("ADT %s %s" % (node, gname), a) for _i, gname, a in found]

        def regs(node):
            try:
                n = adt[node]
                return [n.get_reg(i) for i in range(len(n._properties.get("reg", [])))]
            except Exception:
                return []

        drd = regs("/arm-io/usb-drd1")
        a, size = drd[3] if len(drd) > 3 else (None, 0)
        if a != PHY_PIPE or size < PHY_PIPE_MIN_SIZE:
            bad.append("usb-drd1 reg[3] is %s (size 0x%x), need 0x%x" % ("0x%x" % a if a is not None else "absent", size, PHY_PIPE))
        if not any(b <= PHY_USB2 and PHY_USB2 + PHY_USB2_SIZE <= b + s for node in PHY_NODES for b, s in regs(node)):
            bad.append("USB2 PHY 0x%x is not covered by a reg entry of atc-phy1 or usb-drd1" % PHY_USB2)
    seen = set()
    for label, addr in gates:
        if addr in seen:
            continue
        seen.add(addr)
        v = target.ps_read(addr)
        if v is None:
            bad.append("%s PS @0x%x unreadable" % (label, addr))
            continue
        active = (v >> 4) & 0xf == ehw2.PS_ACTIVE and not v & 0xc00
        say("  usb1 PHY gate %-40s PS @0x%x = 0x%08x %s" % (label, addr, v, "ACTIVE" if active else "NOT ACTIVE"))
        if not active:
            bad.append("%s PS @0x%x = 0x%08x not ACTIVE" % (label, addr, v))
    if bad:
        raise PowerError("USB PHY of controller 1: " + "; ".join(bad) + ": refusing wel2.usb.phy=host")
