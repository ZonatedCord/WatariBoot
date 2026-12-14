#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static checker for the USB xHCI SSDT of docs/design/watari-usb/ (task U-4, P-5a).

    python3 -I tools/check-dsdt-usb.py <ssdt.asl> [--filled] [--base N] [--len N] [--gsiv N] [--uid N]

Reads the ASL template (default mode: the @@CTL@@ @@BASE@@ @@END@@ @@LEN@@ @@GSIV@@ tokens and the
two open decisions @@CID_Q3@@ (Q-3) and @@CCA_Q4@@ (Q-4) may stay) or a filled copy (--filled: no @@token@@
may remain, so Q-3 and Q-4 must have been decided). One line per finding, `FAIL: ...` or `ok`.
Exit codes: 0 ok, 1 a check failed, 2 usage error or unreadable file.

Rules and their source [verified: docs/adr/draft-usb-acpi-xhci-node.md, docs/design/watari-usb/ARCHITECTURE.md 4,
TEST-STRATEGY 4.5; the 16 KB / window facts]:
  - exactly one controller device (XHC<n>) and at most one RHUB child; no other Device
  - _HID: "WTRI0001" (ADR) or PNP0D10/PNP0D15 (the DESIGN-STATUS Q-3 wording) or @@HID_Q3@@; _CID: PNP0D10/PNP0D15 or @@CID_Q3@@
  - _UID present (integer or @@CTL@@); _CCA present as 0, 1 or @@CCA_Q4@@
  - _CRS: exactly one memory window (QWordMemory or Memory32Fixed) and exactly one Interrupt
  - window: base exactly a controller window start (ATC0 0x3_8228_0000 or ATC1 0x5_0228_0000), 16 KB aligned,
    length <= 0x8000 (Windows must not see the globals at +0xc100), End = Base + Len - 1, base above 4 GB => QWord
  - Interrupt: Level, ActiveHigh, Exclusive, exactly one number
  - controller map (no --base/--gsiv needed): ATC0 -> GSIV 809, _UID 0; ATC1 -> GSIV 889, _UID 1
  - exactly one _CRS (Name or Method)
  - forbidden: _DMA, _PRW, _PS0.._PS3, _PSC, _PR0.._PR3, _DSM
"""
import argparse
import re
import sys

KNOWN_TOKENS = {"CTL", "BASE", "END", "LEN", "GSIV", "CID_Q3", "CCA_Q4", "HID_Q3"}
OPEN_DECISIONS = {"CID_Q3", "CCA_Q4", "HID_Q3"}   # Q-3, Q-4: allowed in template mode only
DWC3_WINDOWS = [(0x382280000, 0x10000), (0x502280000, 0x10000)]   # ATC0, ATC1 [verified: ARCHITECTURE 4]
# Controller map: window start -> (GSIV, _UID). GSIV = AIC hwirq + 32: ATC0 777 -> 809, ATC1 857 -> 889
# [verified: el2/vgic/intr_map.c rows dwc3_0/dwc3_1; ARCHITECTURE 4 for 809; 889 = 857 + 32, same rule].
CONTROLLERS = {0x382280000: (809, 0), 0x502280000: (889, 1)}
MAX_LEN = 0x8000
FORBIDDEN = ["_DMA", "_PRW", "_PS0", "_PS1", "_PS2", "_PS3", "_PSC", "_PR0", "_PR1", "_PR2", "_PR3", "_DSM"]
# "WTRI0001": ADR draft-usb-acpi-xhci-node decision 2, status proposed (not a registered vendor ID).
HID_OK = {"WTRI0001", "PNP0D10", "PNP0D15"}
CID_OK = {"PNP0D10", "PNP0D15"}
TOKEN_RE = re.compile(r"@@([A-Za-z0-9_]*)@@")


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def to_int(s):
    s = s.strip()
    try:
        return int(s, 0)
    except ValueError:
        return None


def split_args(s):
    """Split on top-level commas (resource descriptors have empty trailing arguments)."""
    return [a.strip() for a in s.split(",")]


def find_balanced(text, start):
    """text[start] is '('; returns the index of the matching ')'."""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                return i
    return -1


def name_value(body, name):
    m = re.search(r"\bName\s*\(\s*" + name + r"\s*,\s*([^)]*?)\s*\)", body)
    return m.group(1) if m else None


def unq(v):
    return v.strip().strip('"')


def pnp(v):
    """'EISAID ("PNP0D10")' or '"PNP0D10"' -> 'PNP0D10'."""
    m = re.fullmatch(r'(?:EISAID\s*\(\s*)?"([^"]*)"\s*\)?', v.strip())
    return m.group(1) if m else v.strip()


def check(text, filled, base, length, gsiv, uid):
    f = []
    src = strip_comments(text)

    # tokens
    for m in TOKEN_RE.finditer(src):
        t = m.group(1)
        if filled:
            f.append("leftover placeholder @@%s@@ in a filled SSDT%s" %
                     (t, " (open decision " + ("Q-3" if t in ("CID_Q3", "HID_Q3") else "Q-4") + ")" if t in OPEN_DECISIONS else ""))
        elif t not in KNOWN_TOKENS:
            f.append("unknown placeholder @@%s@@" % t)

    # devices
    devs = re.findall(r"\bDevice\s*\(\s*([\w@]+)\s*\)", src)
    ctrl = [d for d in devs if re.fullmatch(r"XHC[\w@]*", d)]
    other = [d for d in devs if d not in ctrl and d != "RHUB"]
    if len(ctrl) != 1:
        f.append("expected exactly one controller device XHC<n>, found %d (%s)" % (len(ctrl), ", ".join(ctrl) or "none"))
    if devs.count("RHUB") > 1:
        f.append("more than one RHUB child")
    for d in other:
        f.append("unexpected Device (%s): only the controller and its RHUB are allowed" % d)

    # forbidden objects
    for name in FORBIDDEN:
        if re.search(r"(?<![A-Za-z0-9_])" + name + r"(?![A-Za-z0-9_])", src):
            f.append("forbidden object %s (ADR xhci-node decisions 2 and 4)" % name)

    # the controller body (from its Device keyword to the matching brace)
    m = re.search(r"\bDevice\s*\(\s*XHC[\w@]*\s*\)\s*\{", src)
    body = src
    if m:
        depth, i = 0, m.end() - 1
        for j in range(i, len(src)):
            if src[j] == "{":
                depth += 1
            elif src[j] == "}":
                depth -= 1
                if depth == 0:
                    body = src[i:j + 1]
                    break

    # _HID / _CID
    hid = name_value(body, "_HID")
    cid = name_value(body, "_CID")
    if hid is None:
        f.append("_HID missing")
    else:
        h = pnp(hid)
        if h not in HID_OK and not (not filled and h == "@@HID_Q3@@"):
            f.append("_HID %s is not one of %s (or the Q-3 placeholder in template mode)" % (hid, sorted(HID_OK)))
    if cid is None:
        if not (hid is not None and pnp(hid) in CID_OK):
            f.append("_CID missing (needed unless _HID is itself PNP0D10/PNP0D15)")
    else:
        c = pnp(cid)
        if c not in CID_OK and not (not filled and c == "@@CID_Q3@@"):
            f.append("_CID %s is not PNP0D10 or PNP0D15 (or the Q-3 placeholder in template mode)" % cid)

    # _UID, _CCA
    u = name_value(body, "_UID")
    if u is None:
        f.append("_UID missing")
    elif to_int(u) is None and not (not filled and u == "@@CTL@@"):
        f.append("_UID %s is not an integer" % u)
    elif uid is not None and to_int(u) is not None and to_int(u) != uid:
        f.append("_UID %s differs from --uid %d" % (u, uid))
    uid_i = to_int(u) if u is not None else None
    cca = name_value(body, "_CCA")
    if cca is None:
        f.append("_CCA missing (Q-4: 0, 1 or the placeholder)")
    elif to_int(cca) not in (0, 1) and not (not filled and cca == "@@CCA_Q4@@"):
        f.append("_CCA %s is not 0 or 1 (or the Q-4 placeholder in template mode)" % cca)

    # _CRS
    n_crs = len(re.findall(r"(?<![A-Za-z0-9_])_CRS(?![A-Za-z0-9_])", body))
    if n_crs > 1:
        f.append("_CRS declared %d times (Name or Method): exactly one allowed" % n_crs)
    mc = re.search(r"\bName\s*\(\s*_CRS\s*,\s*ResourceTemplate\s*\(\s*\)\s*\{(.*?)\}\s*\)", body, flags=re.S)
    if not mc:
        f.append("_CRS missing or not a ResourceTemplate")
        return f
    crs = mc.group(1)
    mems = []
    for kind in ("QWordMemory", "Memory32Fixed", "DWordMemory", "WordMemory"):
        for mm in re.finditer(r"\b" + kind + r"\s*\(", crs):
            e = find_balanced(crs, mm.end() - 1)
            mems.append((kind, split_args(crs[mm.end():e])))
    ints = []
    for mm in re.finditer(r"\bInterrupt\s*\(", crs):
        e = find_balanced(crs, mm.end() - 1)
        rest = crs[e + 1:]
        mv = re.match(r"\s*\{([^}]*)\}", rest)
        ints.append((split_args(crs[mm.end():e]), mv.group(1) if mv else None))
    if len(mems) != 1:
        f.append("_CRS must hold exactly one memory window, found %d" % len(mems))
    if len(ints) != 1:
        f.append("_CRS must hold exactly one Interrupt, found %d" % len(ints))

    win_base = None
    if len(mems) == 1:
        kind, a = mems[0]
        if kind == "QWordMemory":
            mn, mx, ln, cache = a[7:8], a[8:9], a[10:11], a[4:5]
        elif kind == "Memory32Fixed":
            mn, ln, mx, cache = a[1:2], a[2:3], [], []
        else:
            f.append("memory descriptor %s not allowed (QWordMemory, or Memory32Fixed below 4 GB)" % kind)
            mn = ln = mx = cache = []
        mn = mn[0] if mn else None
        mx = mx[0] if mx else None
        ln = ln[0] if ln else None
        if cache and cache[0] != "NonCacheable":
            f.append("window must be NonCacheable (device memory), found %s" % cache[0])
        bi, li, ei = (to_int(mn) if mn else None), (to_int(ln) if ln else None), (to_int(mx) if mx else None)
        win_base = bi
        for label, val, tok in (("base", mn, "@@BASE@@"), ("length", ln, "@@LEN@@"), ("end", mx, "@@END@@")):
            if val is None:
                f.append("window %s missing" % label)
            elif to_int(val) is None and not (not filled and val == tok):
                f.append("window %s %s is not an integer (or %s in template mode)" % (label, val, tok))
        if bi is not None:
            if bi % 0x4000:
                f.append("window base 0x%x is not 16 KB aligned" % bi)
            if bi not in CONTROLLERS:
                f.append("window base 0x%x is not a controller window start %s (the window must start exactly there, never at +0xc100)"
                         % (bi, ["0x%x" % w for w in CONTROLLERS]))
            elif uid_i is not None and uid_i != CONTROLLERS[bi][1]:
                f.append("_UID %d does not match base 0x%x (controller map says _UID %d)" % (uid_i, bi, CONTROLLERS[bi][1]))
            if kind == "Memory32Fixed" and bi >= 1 << 32:
                f.append("Memory32Fixed cannot hold base 0x%x above 4 GB: use QWordMemory" % bi)
            if base is not None and bi != base:
                f.append("window base 0x%x differs from --base 0x%x" % (bi, base))
        if li is not None:
            if li > MAX_LEN or li <= 0:
                f.append("window length 0x%x must be in 1..0x%x (Windows must not see the DWC3 globals)" % (li, MAX_LEN))
            if length is not None and li != length:
                f.append("window length 0x%x differs from --len 0x%x" % (li, length))
        if bi is not None and li is not None and ei is not None and ei != bi + li - 1:
            f.append("window end 0x%x != base + length - 1 (0x%x)" % (ei, bi + li - 1))

    if len(ints) == 1:
        a, vals = ints[0]
        mode, pol = (a[1] if len(a) > 1 else ""), (a[2] if len(a) > 2 else "")
        if mode != "Level":
            f.append("Interrupt must be Level, found %r" % mode)
        sharing = a[3] if len(a) > 3 else ""
        if sharing != "Exclusive":
            f.append("Interrupt must be Exclusive, found %r" % sharing)
        if pol != "ActiveHigh":
            f.append("Interrupt must be ActiveHigh, found %r" % pol)
        if vals is None:
            f.append("Interrupt has no number list")
        else:
            nums = [x.strip() for x in vals.split(",") if x.strip()]
            if len(nums) != 1:
                f.append("Interrupt must list exactly one number, found %d" % len(nums))
            elif to_int(nums[0]) is None:
                if not (not filled and nums[0] == "@@GSIV@@"):
                    f.append("Interrupt number %s is not an integer (or @@GSIV@@ in template mode)" % nums[0])
            else:
                g = to_int(nums[0])
                if gsiv is not None and g != gsiv:
                    f.append("Interrupt %s differs from --gsiv %d" % (nums[0], gsiv))
                if win_base in CONTROLLERS and g != CONTROLLERS[win_base][0]:
                    f.append("Interrupt %d does not match base 0x%x (controller map says GSIV %d)" % (g, win_base, CONTROLLERS[win_base][0]))
    return f


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("file")
    p.add_argument("--filled", action="store_true", help="no @@token@@ may remain (Q-3 and Q-4 decided)")
    p.add_argument("--base", type=lambda s: int(s, 0))
    p.add_argument("--len", dest="length", type=lambda s: int(s, 0))
    p.add_argument("--gsiv", type=lambda s: int(s, 0))
    p.add_argument("--uid", type=lambda s: int(s, 0))
    a = p.parse_args(argv)
    try:
        with open(a.file, encoding="utf-8") as fh:
            text = fh.read()
    except OSError as e:
        print("usage: cannot read %s: %s" % (a.file, e), file=sys.stderr)
        return 2
    findings = check(text, a.filled, a.base, a.length, a.gsiv, a.uid)
    for x in findings:
        print("FAIL: " + x)
    if not findings:
        print("ok: %s (%s)" % (a.file, "filled" if a.filled else "template"))
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
