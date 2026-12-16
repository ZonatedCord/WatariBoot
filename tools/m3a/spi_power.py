# SPDX-License-Identifier: MIT
"""watari-spi-kbd K-6: the READ-ONLY power check the loader runs before it sends `wel2.spi=probe|poll`, and the keyboard layout.

It reads the PMGR power-state (PS) registers of the domains behind the SPI3 and pin-controller windows and returns the mask for
`wel2.spi.powered=`: bit 0 spi3, bit 1 sio AND sio_cpu (both), bit 2 spi_p, bit 3 pinctrl. A block counts as powered only if
EVERY gate it has reads ACTUAL == 0xf (ACTIVE). The gates come from tools/m3a/ehw2.py's static table (offsets
[verified: re/m3b-inherited-state.md 5.3, from the Linux PMGR dtsi]) and, for spi3, also from the ADT clock-gates of /arm-io/spi3
(resolved by usb_power.adt_gates); the ADT `reg` of spi3 must equal the address of the layer's window table, else bit 0 is refused.
Bit 3 reads `gpio` only [hypothesis: it gates pinctrl_ap]; the nub pin controller is in the always-on mini block (nub_gpio,
re/m3b-inherited-state.md 117) and no register offset for it is in this repository, so nothing is read for it.
The layout code: the ADT property of /arm-io/spi3/ipd that carries it is NOT known before gate G1 (LAYOUT_PROP = None: no token
is sent; the node's property names are printed so that G1 can identify it).
No write of any kind: the only target call is `ps_read(addr)`. This module never imports m1n1 itself.
"""
import importlib.util
import os

HERE = os.path.dirname(os.path.abspath(__file__))

SPI3_PA = 0x23510c000          # el2/boot/spi_windows.c window "spi3" [verified: re/m3b-inherited-state.md 5.4]
LAYOUT_PROP = None             # name of the ipd property with the layout code: filled from gate G1, never guessed

POWERED_ALL = 0xf
# (mask bit, printed name, ehw2 static PS names, ADT node whose clock-gates are added)
BLOCKS = (
    (0, "spi3", ("spi3",), "/arm-io/spi3"),
    (1, "sio + sio_cpu", ("sio", "sio_cpu"), None),
    (2, "spi_p", ("spi_p",), None),
    (3, "pinctrl (gpio)", ("gpio",), None),
)


def _sibling(name):
    spec = importlib.util.spec_from_file_location("%s_for_spi_power" % name, os.path.join(HERE, "%s.py" % name))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


_usb_power = _sibling("usb_power")


def load_ehw2():
    return _usb_power.load_ehw2()


def ps_addr(ehw2, name):
    return _usb_power.ps_addr(ehw2, name)


class PowerError(Exception):
    pass


def check(target, say, ehw2=None):
    """Read the gates and return (mask, rows); rows: one (bit, name, ok, text) per block.
    `target` provides ps_read(addr) -> int or None, and `adt` (an m1n1 ADT object or None)."""
    ehw2 = ehw2 or load_ehw2()
    adt = getattr(target, "adt", None)
    devs = {}
    if adt is not None:
        try:
            devs = ehw2.pmgr_devices(adt, say)
        except Exception as e:                      # a malformed ADT is not a reason to guess: static table only
            say("  (ADT PMGR table not used: %s %s)" % (type(e).__name__, e))
            devs = {}
    mask, rows = 0, []
    for bit, name, static, node in BLOCKS:
        gates = [("static %s" % s, ps_addr(ehw2, s)) for s in static]
        why, ok = [], True
        if adt is not None and node is not None:
            if devs:
                found, unresolved = _usb_power.adt_gates(ehw2, adt, node, devs)
                gates += [("ADT %s %s" % (node, gname), a) for _, gname, a in found if all(a != g[1] for g in gates)]
                if unresolved:                      # a gate that does not resolve: refuse, never guess
                    ok = False
                    why.append("ADT gates unresolved (%s): block refused" % unresolved)
            try:
                reg0 = adt[node].get_reg(0)[0]
            except Exception:
                reg0 = None
            if reg0 is None:                        # an ADT is present but gives no address: fail closed, never skip the match
                ok = False
                why.append("ADT %s reg[0] unreadable: cannot confirm the layer's window 0x%x, block refused" % (node, SPI3_PA))
            elif reg0 != SPI3_PA:
                ok = False
                why.append("ADT %s reg[0] = 0x%x but the layer's window is 0x%x" % (node, reg0, SPI3_PA))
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
        if ok:
            mask |= 1 << bit
        rows.append((bit, name, ok, "; ".join(why)))
    return mask, rows


def require_all(target, say, ehw2=None):
    """The loader's gate: returns the mask (always POWERED_ALL) or raises PowerError naming every block that is not ACTIVE."""
    mask, rows = check(target, say, ehw2)
    for _, name, ok, text in rows:
        say("  %-16s %s  (%s)" % (name, "ACTIVE" if ok else "NOT ACTIVE", text))
    if mask != POWERED_ALL:
        bad = [name for _, name, ok, _ in rows if not ok]
        raise PowerError("internal keyboard: %s not ACTIVE: refusing to send wel2.spi (a read of an unpowered block can hang the "
                         "SoC). Powering these domains is a separate gate (design Q-4)" % ", ".join(bad))
    return mask


def read_layout(target, say):
    """The layout code of /arm-io/spi3/ipd as an int, or None. Property names are printed, values of other properties never."""
    adt = getattr(target, "adt", None)
    if adt is None:
        say("  layout: no ADT: no wel2.spi.layout token")
        return None
    try:
        props = adt["/arm-io/spi3/ipd"]._properties
    except Exception:
        say("  layout: no /arm-io/spi3/ipd node: no wel2.spi.layout token")
        return None
    say("  /arm-io/spi3/ipd properties: %s" % ", ".join(sorted(str(k) for k in props)))
    if LAYOUT_PROP is None:
        say("  layout: the property name is not known before gate G1: no wel2.spi.layout token")
        return None
    v = props.get(LAYOUT_PROP)
    if isinstance(v, (bytes, bytearray)) and 1 <= len(v) <= 4:
        v = int.from_bytes(v, "little")
    if isinstance(v, int) and 0 <= v <= 0xffffffff:
        return int(v)
    say("  layout: property %r is missing or not a 32-bit number: no wel2.spi.layout token" % LAYOUT_PROP)
    return None
