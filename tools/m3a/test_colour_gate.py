#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of colour_gate.py with synthetic images. Run: python3 -I tools/m3a/test_colour_gate.py (no QEMU, no device).
Asserts: a correct image passes; the F-44 swapped image fails and is named; an -as8 candidate is refused; a wrong band fails;
a guest-part-only reference works; tolerance; band rows from a serial log; the PNG fallback decoder; the palette equals the
layer sources."""
import contextlib
import importlib.util
import io
import json
import os
import re
import struct
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("colour_gate", os.path.join(HERE, "colour_gate.py"))
cg = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cg)
FAILED = []


def check(c, m):
    print(("ok   " if c else "FAIL ") + m)
    if not c:
        FAILED.append(m)


def png(path, w, h, rows, ctype=2, filt=0):
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xFFFFFFFF)
    raw = b"".join(bytes([filt]) + r for r in rows)
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, ctype, 0, 0, 0))
                           + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


W, H, B = 64, 48, 12
DESK, DLG, TEXT = (24, 0, 82), (255, 255, 255), (30, 200, 60)


def windows_rows(rows):
    """Desktop with a white dialog and a green strip: the Windows area."""
    out = []
    for y in range(rows):
        r = bytearray()
        for x in range(W):
            r += bytes(DLG if (10 <= x < 30 and 5 <= y < 15) else TEXT if y == rows - 1 else DESK)
        out.append(bytes(r))
    return out


def band_rows(good=True):
    out = []
    for y in range(B):
        c = cg.BAND_BG if y < 8 else (0xFF, 0xFF, 0xFF) if y == 8 else (0, 0, 0)
        if not good:
            c = cg.as8_seen_as_10bit(*c, 0xFF) if y < 9 else c
        out.append(bytes(c) * W)
    return out


def swap_f44(rows):
    out = []
    for r in rows:
        o = bytearray()
        for i in range(0, len(r), 3):
            px = tuple(r[i:i + 3])
            o += bytes(cg.as8_seen_as_10bit(*px, 0x00 if px == (255, 255, 255) else 0xFF))
        out.append(bytes(o))
    return out


def gate(*argv):
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        rc = cg.main(["colour_gate.py"] + list(argv))
    return rc, out.getvalue(), err.getvalue()


with tempfile.TemporaryDirectory() as d:
    def p(n):
        return os.path.join(d, n)
    win = windows_rows(H - B)
    png(p("ref-full.png"), W, H, [b"\x00" * (W * 3)] * B + win)
    png(p("ref-guest.png"), W, H - B, win)
    png(p("shot-0001.png"), W, H, band_rows() + win)
    bands = ("--band-rows", str(B))

    rc, o, e = gate(p("shot-0001.png"), p("ref-full.png"), *bands)
    js = json.loads(o.splitlines()[1])
    check(rc == 0 and o.startswith("PASS colour-gate") and js["pass"], "correct image passes")
    check(js["windows"]["mismatched"] == 0 and js["windows"]["max_channel_diff"] == 0, "no mismatch, max diff 0")
    check(len(o.strip().splitlines()) == 2, "output is one line plus one JSON line")
    rc, o, e = gate(p("shot-0001.png"), p("ref-guest.png"), *bands)
    check(rc == 0, "reference holding only the guest part passes")

    png(p("shot-0002.png"), W, H, band_rows() + swap_f44(win))
    rc, o, e = gate(p("shot-0002.png"), p("ref-guest.png"), *bands)
    js = json.loads(o.splitlines()[1])
    check(rc == 1 and o.startswith("FAIL") and "F-44" in o and js["f44_signature"], "F-44 swapped image fails and is named")
    check(js["windows"]["orange_252_128_20"] > 0 and js["windows"]["cyan_3_255_255"] > 0, "orange desktop and cyan dialog counted")
    check(cg.as8_seen_as_10bit(24, 0, 82, 0xFF) == (252, 128, 20) and cg.as8_seen_as_10bit(255, 255, 255, 0) == (3, 255, 255),
          "model reproduces the two F-44 values")

    png(p("shot-0003-as8.png"), W, H, band_rows() + win)
    rc, o, e = gate(p("shot-0003-as8.png"), p("ref-guest.png"), *bands)
    check(rc == 2 and "as8" in e and o == "", "-as8 candidate refused (exit 2)")

    png(p("shot-0004.png"), W, H, band_rows(False) + win)
    rc, o, e = gate(p("shot-0004.png"), p("ref-guest.png"), *bands)
    js = json.loads(o.splitlines()[1])
    check(rc == 1 and not js["band"]["ok"] and js["windows"]["ok"] and not js["f44_signature"], "wrong band fails, Windows still ok")

    other = list(win)
    other[3] = bytes([min(255, v + 2) for v in other[3]])
    png(p("shot-0005.png"), W, H, band_rows() + other)
    rc, o, e = gate(p("shot-0005.png"), p("ref-guest.png"), *bands)
    check(rc == 1 and not json.loads(o.splitlines()[1])["f44_signature"], "small difference fails at tolerance 0, not named F-44")
    rc, o, e = gate(p("shot-0005.png"), p("ref-guest.png"), *bands, "--tol", "2")
    check(rc == 0, "same difference passes with --tol 2")

    png(p("shot-0006.png"), W, H, [b"\x00" * (W * 3)] * B + win)
    rc, o, e = gate(p("shot-0006.png"), p("ref-guest.png"), *bands)
    check(rc == 1 and "band" in o, "all black band fails")
    rc, o, e = gate(p("shot-0006.png"), p("ref-full.png"), "--band-rows", "0")
    check(rc == 0, "--band-rows 0 skips the band")

    open(p("serial.log"), "wb").write(b"Watari EL2:   band rows = %d (the layer's)\r\n" % B)
    rc, o, e = gate(p("shot-0001.png"), p("ref-guest.png"), "--serial-log", p("serial.log"))
    check(rc == 0, "band rows read from the serial log")
    rc, o, e = gate(p("shot-0001.png"), p("ref-guest.png"))
    check(rc == 2 and "--band-rows" in e, "unknown band height on a small panel is an error")
    png(p("small.png"), 32, H - B, [b"\x00" * 96] * (H - B))
    rc, o, e = gate(p("shot-0001.png"), p("small.png"), *bands)
    check(rc == 2, "reference of another width is an error")

    # the built-in decoder (used when Pillow is missing): filters None, Sub, Up
    rows = [bytes((x * 7 + y * 3) & 255 for x in range(W * 3)) for y in range(4)]
    for f in (0, 1, 2):
        enc, prev = [], bytes(W * 3)
        for r in rows:
            if f == 0:
                e1 = r
            elif f == 1:
                e1 = bytes((r[i] - (r[i - 3] if i >= 3 else 0)) & 255 for i in range(len(r)))
            else:
                e1 = bytes((r[i] - prev[i]) & 255 for i in range(len(r)))
            enc.append(e1)
            prev = r
        png(p("f%d.png" % f), W, 4, enc, filt=f)
        w2, h2, got = cg._decode_builtin(open(p("f%d.png" % f), "rb").read())
        check(got == rows, "built-in PNG decoder, filter %d" % f)

# the palette is the layer's: every COL_* / WEL2_RGB_* colour of the sources is in it, and nothing else
root = os.path.abspath(os.path.join(HERE, "..", ".."))
found = {}
for rel in ("el2/vgic/fb.c", "el2/include/wel2_fb.h"):
    try:
        text = open(os.path.join(root, rel)).read()
    except OSError:
        continue
    for m in re.finditer(r"#define\s+((?:COL_|WEL2_RGB_)\w+)\s+0x([0-9a-fA-F]{6})u", text):
        found[m.group(1)] = int(m.group(2), 16)
if found:
    check(found == cg.PALETTE_RGB, "palette equals the colours defined in the el2 sources (%d colours)" % len(found))
else:
    print("skip palette-vs-source (sources not found)")

print("%d failed" % len(FAILED) if FAILED else "ALL TESTS PASSED")
sys.exit(1 if FAILED else 0)
