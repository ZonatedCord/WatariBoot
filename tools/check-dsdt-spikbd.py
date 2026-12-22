#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Static checker for the internal-keyboard SSDT of docs/design/watari-spi-kbd/ (task K-7).

    python3 -I tools/check-dsdt-spikbd.py <table.asl|.dsl|.aml> [--win BASE:LEN]... [--gsiv N]... [--pins ENABLE:READY]
                                          [--regmap NAME] [--layout N|none]

Input is ASL text in either of two shapes, or a compiled table:
  - the filled template (edk2-apple/WatariM1Pkg/AcpiTables/WatariSpiKbdSsdt.asl.template), whose _CRS is a ResourceTemplate;
  - the output of `iasl -d` on the AML that WatariSpiKbdSsdtDxe builds, whose _CRS is a Buffer of bytes (this iasl version does not turn
    it back into a ResourceTemplate), decoded here descriptor by descriptor;
  - a file ending in .aml: decompiled with `iasl -d` first (exit 2 if iasl is not installed).
With --win/--gsiv/--pins/--regmap/--layout the table is also compared with the values of the layer's FDT node
(`watari,gsiv` etc.): any resource that is not in the node is a failure. Without them only the structural rules run.
One line per finding, `FAIL: ...` or `ok`. Exit codes: 0 ok, 1 a check failed, 2 usage error or unreadable file.

Rules [verified: docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md 2.7 and ARCHITECTURE.md 6; the descriptor layouts are the ACPI
specification's 6.4.3.5.x (QWord Address Space 0x8A, Memory32Fixed 0x86) and 6.4.3.6 (Extended Interrupt 0x89)]:
  - exactly one Device in the table; its _HID is WBHI0001 (the Q-6 placeholder); _UID 0; _STA returns 0x0F; exactly one _CRS;
    no object other than _HID, _UID, _STA, _CRS, _DSD; none of _DMA _CCA _PRW _PS0-3 _PSC _PR0-3 _DSM _CID _ADR
  - _CRS memory: exactly three windows, all QWordMemory (a Memory32Fixed can not hold a base above 4 GB and is rejected whatever its
    address), ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, granularity 0, translation offset 0,
    length 0x4000, 16 KB aligned, end = base + length - 1, no overlap, no wrap
  - _CRS interrupts: zero to two, each Extended Interrupt / Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) with one number
    in the GIC SPI range 32..1019, no duplicate; nothing else in the template (no other descriptor)
  - _DSD: the Device Properties UUID daffd814-6eba-4d8c-8a91-bc9bbf4aa301; properties only those WatariSpiHid.sys reads: wsh,regmap
    (string "v1"), wsh,enable-pin, wsh,ready-pin (integers below 512, different), wsh,mode (string "poll": irq is refused), wsh,ref-clk-hz,
    wsh,bus-hz (integers 1..2^32-1), wsh,enable-res, wsh,ready-res (1 or 2, different), wsh,layout (optional integer); no duplicate, all but
    wsh,layout present
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile

HID = "WBHI0001"
UUID = "daffd814-6eba-4d8c-8a91-bc9bbf4aa301"
WINDOW_LEN = 0x4000
N_WINDOWS = 3
MAX_IRQ = 2
GSIV_MIN, GSIV_MAX = 32, 1019
PIN_LIMIT = 512
KNOWN_REGMAPS = {"v1"}
ALLOWED_OBJECTS = {"_HID", "_UID", "_STA", "_CRS", "_DSD"}
FORBIDDEN = ["_DMA", "_CCA", "_PRW", "_PS0", "_PS1", "_PS2", "_PS3", "_PSC", "_PR0", "_PR1", "_PR2", "_PR3", "_DSM", "_CID", "_ADR"]
PROPS_REQUIRED = ["wsh,regmap", "wsh,enable-pin", "wsh,ready-pin", "wsh,mode", "wsh,ref-clk-hz", "wsh,bus-hz", "wsh,enable-res",
                  "wsh,ready-res"]
PROPS_ALLOWED = PROPS_REQUIRED + ["wsh,layout"]
TOKEN_RE = re.compile(r"@@([A-Za-z0-9_]*)@@")


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    return re.sub(r"//[^\n]*", " ", text)


def to_int(s):
    s = s.strip()
    if s == "Zero":
        return 0
    if s == "One":
        return 1
    try:
        return int(s, 0)
    except ValueError:
        return None


def split_args(s):
    return [a.strip() for a in s.split(",")]


def find_balanced(text, start, open_c="(", close_c=")"):
    """text[start] is open_c; returns the index of the matching close_c, or -1."""
    depth = 0
    for i in range(start, len(text)):
        if text[i] == open_c:
            depth += 1
        elif text[i] == close_c:
            depth -= 1
            if depth == 0:
                return i
    return -1


def brace_body(src, m_end):
    """src[m_end - 1] is '{': the text between it and its match."""
    e = find_balanced(src, m_end - 1, "{", "}")
    return src[m_end:e] if e >= 0 else None


# ---- the _CRS in its two shapes -> a list of descriptors ----------------------------------------------------------------------

def decode_buffer(data, f):
    """Decode a resource-template byte string into descriptor dicts; appends findings to f."""
    out = []
    i = 0
    ended = False
    while i < len(data):
        tag = data[i]
        if tag & 0x80:
            if i + 3 > len(data):
                f.append("_CRS: truncated large descriptor at byte %d" % i)
                return out
            ln = data[i + 1] | (data[i + 2] << 8)
            body = data[i + 3:i + 3 + ln]
            if len(body) != ln:
                f.append("_CRS: descriptor 0x%02X at byte %d runs past the end of the buffer" % (tag, i))
                return out
            if tag == 0x8A and ln == 43:
                le = lambda o: int.from_bytes(body[o:o + 8], "little")
                out.append({"kind": "QWordMemory", "type": body[0], "gen": body[1], "tflags": body[2], "gran": le(3), "min": le(11),
                            "max": le(19), "trans": le(27), "len": le(35)})
            elif tag == 0x86 and ln == 9:
                out.append({"kind": "Memory32Fixed", "base": int.from_bytes(body[1:5], "little"), "len": int.from_bytes(body[5:9], "little")})
            elif tag == 0x89 and ln >= 2:
                n = body[1]
                if ln != 2 + 4 * n:
                    f.append("_CRS: Extended Interrupt at byte %d has length %d for %d numbers" % (i, ln, n))
                out.append({"kind": "Interrupt", "flags": body[0],
                            "nums": [int.from_bytes(body[2 + 4 * k:6 + 4 * k], "little") for k in range(n) if 6 + 4 * k <= len(body)]})
            else:
                out.append({"kind": "other", "tag": tag})
            i += 3 + ln
        else:
            ty, ln = (tag >> 3) & 0xF, tag & 7
            if ty == 0xF:
                ended = (i + 1 + ln == len(data))
                if not ended:
                    f.append("_CRS: bytes after the end tag")
                i += 1 + ln
                break
            out.append({"kind": "other", "tag": tag})
            i += 1 + ln
    if not ended:
        f.append("_CRS: no end tag at the end of the buffer")
    return out


def crs_from_buffer(body, f):
    """body: the text inside `Buffer (n) { ... }` of _CRS (comments stripped); the size n is checked against the bytes."""
    m = re.match(r"\s*Buffer\s*\(\s*([^)]*?)\s*\)\s*\{", body)
    if not m:
        return None
    size = to_int(m.group(1))
    inner = brace_body(body, m.end())
    data = bytes(int(x, 16) for x in re.findall(r"0[xX][0-9A-Fa-f]{1,2}", inner or ""))
    if size is not None and size != len(data):
        f.append("_CRS: Buffer says %d bytes, holds %d" % (size, len(data)))
    return decode_buffer(data, f)


def crs_from_template(body, f):
    out = []
    for kind in ("QWordMemory", "DWordMemory", "WordMemory", "Memory32Fixed", "Memory24"):
        for mm in re.finditer(r"\b" + kind + r"\s*\(", body):
            e = find_balanced(body, mm.end() - 1)
            a = split_args(body[mm.end():e])
            if kind == "QWordMemory":
                if len(a) < 11:
                    f.append("QWordMemory has %d arguments, expected at least 11" % len(a))
                    continue
                out.append({"kind": kind, "txt": a, "pos": mm.start(),
                            "type": 0, "gen": (0x01 if a[0] == "ResourceConsumer" else 0) | (0 if a[1] == "PosDecode" else 2) |
                            (4 if a[2] == "MinFixed" else 0) | (8 if a[3] == "MaxFixed" else 0),
                            "tflags": (1 if a[5] == "ReadWrite" else 0) | {"NonCacheable": 0, "Cacheable": 2, "WriteCombining": 4, "Prefetchable": 6}.get(a[4], 0xFF),
                            "gran": to_int(a[6]), "min": to_int(a[7]), "max": to_int(a[8]), "trans": to_int(a[9]), "len": to_int(a[10])})
            elif kind == "Memory32Fixed":
                out.append({"kind": kind, "base": to_int(a[1]) if len(a) > 1 else None, "len": to_int(a[2]) if len(a) > 2 else None, "pos": mm.start()})
            else:
                out.append({"kind": "other", "tag": kind, "pos": mm.start()})
    for mm in re.finditer(r"\bInterrupt\s*\(", body):
        e = find_balanced(body, mm.end() - 1)
        a = split_args(body[mm.end():e])
        mv = re.match(r"\s*\{([^}]*)\}", body[e + 1:])
        nums = [to_int(x) for x in (mv.group(1).split(",") if mv else []) if x.strip()]
        flags = (1 if a[0] == "ResourceConsumer" else 0) | (0 if a[1] == "Level" else 2) | (0 if a[2] == "ActiveHigh" else 4) | \
                (0 if (len(a) > 3 and a[3] == "Exclusive") else 8)
        out.append({"kind": "Interrupt", "flags": flags, "nums": nums, "pos": mm.start()})
    # anything else in the template body is an unexpected descriptor: remove the known ones and look at what is left
    rest = body
    for mm in sorted(re.finditer(r"\b(QWordMemory|DWordMemory|WordMemory|Memory32Fixed|Memory24|Interrupt)\s*\(", body), key=lambda m: -m.start()):
        e = find_balanced(rest, mm.end() - 1)
        extra = re.match(r"\s*\{[^}]*\}", rest[e + 1:]) if mm.group(1) == "Interrupt" else None
        rest = rest[:mm.start()] + rest[e + 1 + (extra.end() if extra else 0):]
    if rest.strip():
        out.append({"kind": "other", "tag": rest.strip()[:30], "pos": 1 << 30})
    out.sort(key=lambda d: d.get("pos", 0))
    return out


# ---- the table -> facts ----------------------------------------------------------------------------------------------------

def facts(text):
    """Parse the table text into a dict of what it declares, plus parse findings."""
    f = []
    src = strip_comments(text)
    r = {"findings": f, "tokens": TOKEN_RE.findall(src)}
    devs = re.findall(r"\bDevice\s*\(\s*([\w@]+)\s*\)", src)
    r["devices"] = devs
    m = re.search(r"\bDevice\s*\(\s*[\w@]+\s*\)\s*\{", src)
    body = brace_body(src, m.end()) if m else None
    r["body"] = body
    if body is None:
        return r
    # objects declared directly in the device
    r["objects"] = re.findall(r"\b(?:Name|Method)\s*\(\s*(\w+)\s*[,)]", body)
    r["forbidden"] = [n for n in FORBIDDEN if re.search(r"(?<![A-Za-z0-9_])" + n + r"(?![A-Za-z0-9_])", body)]
    mh = re.search(r"\bName\s*\(\s*_HID\s*,\s*\"([^\"]*)\"\s*\)", body)
    r["hid"] = mh.group(1) if mh else None
    mu = re.search(r"\bName\s*\(\s*_UID\s*,\s*([^)]*?)\s*\)", body)
    r["uid"] = to_int(mu.group(1)) if mu else None
    ms = re.search(r"\bMethod\s*\(\s*_STA\s*,[^)]*\)\s*\{\s*Return\s*\(\s*([^)]*?)\s*\)", body)
    r["sta"] = to_int(ms.group(1)) if ms else None
    r["n_crs"] = len(re.findall(r"\b(?:Name|Method)\s*\(\s*_CRS\b", body))
    mc = re.search(r"\bName\s*\(\s*_CRS\s*,\s*", body)
    r["crs"] = None
    if mc:
        rest = body[mc.end():]
        mt = re.match(r"ResourceTemplate\s*\(\s*\)\s*\{", rest)
        if mt:
            r["crs"] = crs_from_template(brace_body(rest, mt.end()) or "", f)
        else:
            r["crs"] = crs_from_buffer(rest, f)
            if r["crs"] is None:
                f.append("_CRS is neither a ResourceTemplate nor a Buffer")
    # _DSD
    md = re.search(r"\bName\s*\(\s*_DSD\s*,", body)
    r["dsd"] = None
    if md:
        rest = body[md.end():]
        e = find_balanced(body, body.index("(", md.start()))
        d = body[md.end():e]
        mu = re.search(r"ToUUID\s*\(\s*\"([^\"]*)\"\s*\)", d)
        props = []
        for mp in re.finditer(r"Package\s*\([^)]*\)\s*\{\s*\"([^\"]*)\"\s*,\s*(\"[^\"]*\"|[\w]+)\s*\}", d):
            v = mp.group(2)
            props.append((mp.group(1), v[1:-1] if v.startswith('"') else to_int(v)))
        r["dsd"] = {"uuid": mu.group(1).lower() if mu else None, "props": props}
    return r


def check(text, wins=None, gsivs=None, pins=None, regmap=None, layout="unset"):
    """Findings (strings) of one table. wins: list of (base, len); gsivs: list; pins: (enable, ready); layout: int, None (= must be absent) or 'unset'."""
    r = facts(text)
    f = list(r["findings"])
    for t in r["tokens"]:
        f.append("leftover placeholder @@%s@@: the table is not filled" % t)
    if len(r["devices"]) != 1:
        f.append("expected exactly one Device, found %d (%s)" % (len(r["devices"]), ", ".join(r["devices"]) or "none"))
    if r["body"] is None:
        return f + ["no device body"]
    for o in r["objects"]:
        if o not in ALLOWED_OBJECTS:
            f.append("unexpected object %s in the device (allowed: %s)" % (o, ", ".join(sorted(ALLOWED_OBJECTS))))
    for n in r["forbidden"]:
        f.append("forbidden object %s (no DMA, no power management, no compatible ID in this design)" % n)
    if r["hid"] is None:
        f.append("_HID missing")
    elif r["hid"] != HID:
        f.append("_HID %r is not %r" % (r["hid"], HID))
    if r["uid"] != 0:
        f.append("_UID must be 0, found %r" % r["uid"])
    if r["sta"] != 0x0F:
        f.append("_STA must return 0x0F, found %r" % r["sta"])
    if r["n_crs"] != 1:
        f.append("exactly one _CRS expected, found %d" % r["n_crs"])
    crs = r["crs"] or []
    # memory windows
    mem = [d for d in crs if d["kind"] in ("QWordMemory", "Memory32Fixed", "DWordMemory", "WordMemory", "Memory24")]
    seen = []
    for d in mem:
        if d["kind"] == "Memory32Fixed":
            b = d.get("base")
            if b is None or b >= 1 << 32 or d["len"] is None:
                f.append("Memory32Fixed cannot hold a base above 4 GB (base %s)" % ("0x%x" % b if b is not None else "?"))
            f.append("Memory32Fixed is not allowed: the windows are above 4 GB and must be QWordMemory")
        elif d["kind"] != "QWordMemory":
            f.append("memory descriptor %s not allowed (QWordMemory only)" % d["kind"])
        else:
            if d["type"] != 0:
                f.append("QWord descriptor is not a memory range (type %d)" % d["type"])
            if d["gen"] != 0x0D:
                f.append("window flags 0x%02x: need ResourceConsumer, PosDecode, MinFixed, MaxFixed (0x0D)" % d["gen"])
            if d["tflags"] != 0x01:
                f.append("window type flags 0x%02x: need NonCacheable, ReadWrite, AddressRangeMemory, TypeStatic (0x01)" % d["tflags"])
            if d["gran"] != 0 or d["trans"] != 0:
                f.append("window granularity and translation offset must be 0")
            if None in (d["min"], d["max"], d["len"]):
                f.append("window has a non-numeric field")
                continue
            if d["len"] != WINDOW_LEN:
                f.append("window length 0x%x is not 0x%x" % (d["len"], WINDOW_LEN))
            if d["min"] % WINDOW_LEN:
                f.append("window base 0x%x is not 16 KB aligned" % d["min"])
            if d["min"] + d["len"] > 1 << 64:
                f.append("window 0x%x wraps" % d["min"])
            if d["max"] != d["min"] + d["len"] - 1:
                f.append("window end 0x%x != base + length - 1 (0x%x)" % (d["max"], d["min"] + d["len"] - 1))
            if d["min"] < 1 << 32:
                f.append("window base 0x%x is below 4 GB: not an SPI3 or pin-controller window" % d["min"])
            for (b, l) in seen:
                if d["min"] < b + l and b < d["min"] + d["len"]:
                    f.append("window 0x%x overlaps window 0x%x" % (d["min"], b))
            seen.append((d["min"], d["len"]))
    if len(mem) != N_WINDOWS:
        f.append("_CRS must hold exactly %d memory windows, found %d" % (N_WINDOWS, len(mem)))
    if wins is not None:
        got = sorted(seen)
        want = sorted(wins)
        for w in got:
            if w not in want:
                f.append("window 0x%x+0x%x is not in the FDT node" % w)
        for w in want:
            if w not in got:
                f.append("FDT window 0x%x+0x%x is missing from the table" % w)
    # interrupts
    irqs = [d for d in crs if d["kind"] == "Interrupt"]
    nums = []
    for d in irqs:
        if d["flags"] != 0x01:
            f.append("Interrupt flags 0x%02x: need ResourceConsumer, Level, ActiveHigh, Exclusive (0x01)" % d["flags"])
        if len(d["nums"]) != 1:
            f.append("each Interrupt must list exactly one number, found %d" % len(d["nums"]))
        for n in d["nums"]:
            if n is None or not (GSIV_MIN <= n <= GSIV_MAX):
                f.append("Interrupt number %s is outside the GIC SPI range %d..%d" % (n, GSIV_MIN, GSIV_MAX))
            elif n in nums:
                f.append("Interrupt %d listed twice" % n)
            nums.append(n)
    if len(irqs) > MAX_IRQ:
        f.append("at most %d Interrupt descriptors, found %d" % (MAX_IRQ, len(irqs)))
    if gsivs is not None and nums != list(gsivs):
        f.append("Interrupts %s differ from the FDT node's watari,gsiv %s" % (nums, list(gsivs)))
    for d in crs:
        if d["kind"] == "other":
            f.append("unexpected resource descriptor %s in _CRS" % (d.get("tag"),))
    # _DSD
    ds = r["dsd"]
    if ds is None:
        f.append("_DSD missing")
    else:
        if ds["uuid"] != UUID:
            f.append("_DSD UUID %r is not the Device Properties UUID" % ds["uuid"])
        names = [p[0] for p in ds["props"]]
        for n in names:
            if n not in PROPS_ALLOWED:
                f.append("unknown _DSD property %r" % n)
        for n in sorted(set(x for x in names if names.count(x) > 1)):
            f.append("_DSD property %r listed twice" % n)
        for n in PROPS_REQUIRED:
            if n not in names:
                f.append("_DSD property %r missing" % n)
        p = dict(ds["props"])
        if "wsh,regmap" in p:
            if not isinstance(p["wsh,regmap"], str) or p["wsh,regmap"] not in KNOWN_REGMAPS:
                f.append("wsh,regmap %r is not one of %s" % (p["wsh,regmap"], sorted(KNOWN_REGMAPS)))
            if regmap is not None and p["wsh,regmap"] != regmap:
                f.append("wsh,regmap %r differs from the FDT node's %r" % (p["wsh,regmap"], regmap))
        pv = []
        for n in ("wsh,enable-pin", "wsh,ready-pin"):
            if n in p:
                if not isinstance(p[n], int) or not (0 <= p[n] < PIN_LIMIT):
                    f.append("%s %r is not an integer below %d" % (n, p[n], PIN_LIMIT))
                pv.append(p[n])
        if len(pv) == 2 and pv[0] == pv[1]:
            f.append("enable pin and ready pin are the same")
        if pins is not None and len(pv) == 2 and tuple(pv) != tuple(pins):
            f.append("pins %s differ from the FDT node's %s" % (tuple(pv), tuple(pins)))
        if "wsh,mode" in p and p["wsh,mode"] != "poll":
            f.append("wsh,mode %r is not \"poll\"" % (p["wsh,mode"],))
        for n in ("wsh,ref-clk-hz", "wsh,bus-hz"):
            if n in p and not (isinstance(p[n], int) and 0 < p[n] < 1 << 32):
                f.append("%s %r is not a non-zero 32-bit integer" % (n, p[n]))
        res = []
        for n in ("wsh,enable-res", "wsh,ready-res"):
            if n in p:
                if p[n] not in (1, 2):
                    f.append("%s %r is not 1 or 2 (the pin controller windows)" % (n, p[n]))
                res.append(p[n])
        if len(res) == 2 and res[0] == res[1]:
            f.append("enable and ready pin name the same memory resource")
        if "wsh,layout" in p and not isinstance(p["wsh,layout"], int):
            f.append("wsh,layout %r is not an integer" % (p["wsh,layout"],))
        if layout != "unset":
            if layout is None and "wsh,layout" in p:
                f.append("wsh,layout present but the FDT node has no layout")
            elif layout is not None and p.get("wsh,layout") != layout:
                f.append("wsh,layout %r differs from the FDT node's %d" % (p.get("wsh,layout"), layout))
    return f


def load(path):
    """Text of the table; an .aml is decompiled with iasl first. Raises OSError / RuntimeError for exit code 2."""
    if path.endswith(".aml"):
        iasl = shutil.which("iasl")
        if not iasl:
            raise RuntimeError("iasl is not installed: cannot decompile %s" % path)
        with tempfile.TemporaryDirectory() as d:
            tmp = os.path.join(d, "t.aml")
            shutil.copy(path, tmp)
            r = subprocess.run([iasl, "-d", tmp], capture_output=True, text=True)
            dsl = os.path.join(d, "t.dsl")
            if r.returncode != 0 or not os.path.exists(dsl):
                raise RuntimeError("iasl -d failed on %s: %s" % (path, (r.stderr or r.stdout)[-300:]))
            with open(dsl, encoding="utf-8") as fh:
                return fh.read()
    with open(path, encoding="utf-8") as fh:
        return fh.read()


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("file")
    p.add_argument("--win", action="append", default=None, help="BASE:LEN of a window of the FDT node (repeat)")
    p.add_argument("--gsiv", action="append", type=lambda s: int(s, 0), default=None, help="a number of watari,gsiv (repeat; --gsiv none = empty)")
    p.add_argument("--pins", help="ENABLE:READY (watari,pins)")
    p.add_argument("--regmap")
    p.add_argument("--layout", help="N, or none when the node has no watari,layout")
    a = p.parse_args(argv)
    try:
        wins = [tuple(int(x, 0) for x in w.split(":")) for w in a.win] if a.win else None
        pins = tuple(int(x, 0) for x in a.pins.split(":")) if a.pins else None
        layout = "unset" if a.layout is None else (None if a.layout == "none" else int(a.layout, 0))
    except ValueError as e:
        print("usage: bad argument: %s" % e, file=sys.stderr)
        return 2
    try:
        text = load(a.file)
    except (OSError, RuntimeError) as e:
        print("usage: %s" % e, file=sys.stderr)
        return 2
    findings = check(text, wins, a.gsiv, pins, a.regmap, layout)
    for x in findings:
        print("FAIL: " + x)
    if not findings:
        print("ok: %s" % a.file)
    return 1 if findings else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
