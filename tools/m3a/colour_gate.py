#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Automatic colour gate for a bench screenshot of the layer's 10-bit fake panel (F-44).

Usage: colour_gate.py CANDIDATE.png REFERENCE.png [--band-rows N | --serial-log serial.log] [--tol N]
                      [--max-bad-pixels N] [--band-tol FRACTION] [--json-out FILE]

CANDIDATE  a bench `shot-NNNN.png`: the whole panel (x2r10g10b10, written by tools/m3a/fb-png.py with each 10-bit channel
           shifted down to 8 bits). A file named `*-as8.png` is REFUSED (exit 2): it is the same memory read as 8-bit pixels,
           which is how the colours looked right on the bench and wrong on the real panel (F-44). Only `shot-NNNN.png` counts.
REFERENCE  an 8-bit image of what Windows should show (plain QEMU / stock EDK2 run, or a run that is known good). Its size is
           either the whole panel (the rows of the band are ignored) or only the guest part (panel height minus the band).
Checks
  1 Windows area (rows >= band) equals the reference: mismatched pixels, max channel difference; passes if the number of pixels
    with a channel difference above --tol (default 0) is at most --max-bad-pixels (default 0).
  2 band area (rows < band) decoded properly: every pixel is one of the layer's palette colours (el2/vgic/fb.c,
    el2/include/wel2_fb.h), which survive 8 -> 10 -> 8 bits exactly; the status background (20,40,75) is there; not black.
    --band-tol is the allowed fraction of out-of-palette pixels (default 0). `--band-rows 0` skips this check (wel2.fb=guest).
  3 F-44 signature: when the mismatches of check 1 are explained by 8-bit pixels (X byte 0x00 or 0xFF) read as x2r10g10b10,
    for example the desktop (24,0,82) shown as (252,128,20) orange and the white dialog as (3,255,255) cyan, the output says so.
Output: one line `PASS|FAIL colour-gate: ...`, then one line of JSON. Exit 0 PASS, 1 FAIL, 2 usage error or refused input.
Limits: it compares pixels, it does not know what Windows should draw; it cannot tell a right picture from a wrong picture that
the reference shares, a band with wrong text but palette colours, cache coherence, or timing.
Bench shots live in $WATARI_DATA/logs/winram/<TAG>/shot-NNNN.png (el2/boot/run-winram.sh); a reference is the shot of a run of
el2/boot/run-winram-ref.sh (same directory layout). The band height is the layer's "band rows = N" serial line (360 on the 2560x1600 j293).
Pillow is used for decoding when it is installed, else a built-in PNG decoder (standard library only).
"""
import collections
import io
import json
import os
import re
import struct
import sys
import zlib

# Layer palette: el2/vgic/fb.c (COL_*) and el2/include/wel2_fb.h (WEL2_RGB_*). The host test checks these against the sources.
PALETTE_RGB = {
    "COL_BAND": 0x14284B, "COL_ERR": 0xFF4040, "COL_NOERR": 0x909090, "COL_RULE": 0x606060, "COL_OK": 0x40FF40,
    "COL_RUN": 0xFFC020, "COL_FAILT": 0xFF6060, "COL_CATCH": 0xFFD040, "COL_CATCHBG": 0x301800, "COL_GEXC": 0xFFFFFF,
    "COL_GEXCBG": 0xA00000, "WEL2_RGB_GREEN": 0x00C800, "WEL2_RGB_RED": 0xE00000, "WEL2_RGB_AMBER": 0xE0A000,
    "WEL2_RGB_GREY": 0x808080, "WEL2_RGB_BLACK": 0x000000, "WEL2_RGB_WHITE": 0xFFFFFF,
    "COL_DIAG": 0x60E0FF,
}
BAND_BG = (0x14, 0x28, 0x4B)
DEFAULT_BAND_ROWS_2560x1600 = 360
F44_DESKTOP_SEEN = (252, 128, 20)    # orange, instead of the desktop (24, 0, 82)
F44_DIALOG_SEEN = (3, 255, 255)      # cyan, instead of the white dialog
AS8_NAME = re.compile(r"-as8(\.[^./]*)?$", re.I)


class GateError(Exception):
    """Usage error or refused input (exit 2)."""


def rgb_tuple(v):
    return ((v >> 16) & 255, (v >> 8) & 255, v & 255)


PALETTE = {rgb_tuple(v) for v in PALETTE_RGB.values()}


def as8_seen_as_10bit(r, g, b, x):
    """What shot-NNNN.png shows for an 8-bit pixel (r,g,b) stored with top byte x on a 10-bit panel (each channel >> 2)."""
    v = (x << 24) | (r << 16) | (g << 8) | b
    return ((((v >> 20) & 1023) >> 2), (((v >> 10) & 1023) >> 2), ((v & 1023) >> 2))


# ---- PNG decoding -------------------------------------------------------------------------------------------------

def _decode_builtin(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise GateError("not a PNG file")
    pos, idat, ihdr, plte = 8, [], None, None
    while pos + 8 <= len(data):
        n, t = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if t == b"IHDR":
            ihdr = struct.unpack(">IIBBBBB", body)
        elif t == b"PLTE":
            plte = body
        elif t == b"IDAT":
            idat.append(body)
        elif t == b"IEND":
            break
    if not ihdr:
        raise GateError("PNG has no IHDR")
    w, h, depth, ctype, _, _, interlace = ihdr
    if depth != 8 or interlace or ctype not in (0, 2, 3, 6):
        raise GateError("unsupported PNG (need 8 bit, not interlaced; install Pillow for others)")
    bpp = {0: 1, 2: 3, 3: 1, 6: 4}[ctype]
    raw = zlib.decompress(b"".join(idat))
    stride = w * bpp
    rows, prev = [], bytearray(stride)
    for y in range(h):
        f = raw[y * (stride + 1)]
        cur = bytearray(raw[y * (stride + 1) + 1:(y + 1) * (stride + 1)])
        if f == 1:
            for i in range(bpp, stride):
                cur[i] = (cur[i] + cur[i - bpp]) & 255
        elif f == 2:
            for i in range(stride):
                cur[i] = (cur[i] + prev[i]) & 255
        elif f == 3:
            for i in range(stride):
                cur[i] = (cur[i] + (((cur[i - bpp] if i >= bpp else 0) + prev[i]) >> 1)) & 255
        elif f == 4:
            for i in range(stride):
                a = cur[i - bpp] if i >= bpp else 0
                b = prev[i]
                c = prev[i - bpp] if i >= bpp else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                cur[i] = (cur[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        elif f != 0:
            raise GateError("bad PNG filter")
        rows.append(cur)
        prev = cur
    out = []
    for r in rows:
        if ctype == 2:
            out.append(bytes(r))
        elif ctype == 6:
            o = bytearray(w * 3)
            o[0::3], o[1::3], o[2::3] = r[0::4], r[1::4], r[2::4]
            out.append(bytes(o))
        elif ctype == 0:
            o = bytearray(w * 3)
            o[0::3] = o[1::3] = o[2::3] = r
            out.append(bytes(o))
        else:
            o = bytearray()
            for i in r:
                o += plte[3 * i:3 * i + 3]
            out.append(bytes(o))
    return w, h, out


def read_png(path):
    """-> (width, height, [row bytes of R,G,B ...])"""
    try:
        data = open(path, "rb").read()
    except OSError as e:
        raise GateError("cannot read %s: %s" % (path, e))
    try:
        from PIL import Image
    except ImportError:
        return _decode_builtin(data)
    try:
        im = Image.open(io.BytesIO(data)).convert("RGB")
    except Exception as e:  # corrupt or not an image
        raise GateError("cannot decode %s: %s" % (path, e))
    w, h = im.size
    raw = im.tobytes()
    return w, h, [raw[y * w * 3:(y + 1) * w * 3] for y in range(h)]


# ---- the gate -----------------------------------------------------------------------------------------------------

def triples(row):
    return list(zip(row[0::3], row[1::3], row[2::3]))


def band_rows_from_log(path):
    try:
        text = open(path, "rb").read().decode("latin-1")
    except OSError as e:
        raise GateError("cannot read %s: %s" % (path, e))
    m = re.search(r"band rows = (\d+)", text)
    if not m:
        raise GateError("no 'band rows = N' line in %s (wel2.fb=band run?)" % path)
    return int(m.group(1))


def check_windows(cand, ref, tol):
    """cand/ref: row lists of the Windows area. Mismatch statistics and the F-44 analysis."""
    pairs = collections.Counter()
    bad_rows = 0
    for cr, rr in zip(cand, ref):
        if cr == rr:
            continue
        bad_rows += 1
        pairs.update(p for p in zip(triples(cr), triples(rr)) if p[0] != p[1])
    total = sum(len(r) // 3 for r in cand)
    mism = sum(pairs.values())
    maxdiff = over = f44 = desktop = dialog = 0
    for (c, r), n in pairs.items():
        d = max(abs(c[0] - r[0]), abs(c[1] - r[1]), abs(c[2] - r[2]))
        maxdiff = max(maxdiff, d)
        if d > tol:
            over += n
        if c in (as8_seen_as_10bit(*r, 0x00), as8_seen_as_10bit(*r, 0xFF)):
            f44 += n
        if c == F44_DESKTOP_SEEN:
            desktop += n
        if c == F44_DIALOG_SEEN:
            dialog += n
    return {"pixels": total, "mismatched": mism, "mismatched_over_tol": over, "max_channel_diff": maxdiff,
            "rows_with_mismatch": bad_rows, "f44_explained": f44, "orange_252_128_20": desktop, "cyan_3_255_255": dialog,
            "f44_signature": mism > 0 and f44 * 10 >= mism * 9}


def check_band(rows):
    cnt = collections.Counter()
    for r in rows:
        cnt.update(triples(r))
    total = sum(cnt.values())
    out = sum(n for c, n in cnt.items() if c not in PALETTE)
    worst = [("%d,%d,%d" % c, n) for c, n in cnt.most_common() if c not in PALETTE][:5]
    return {"pixels": total, "out_of_palette": out, "status_bg_pixels": cnt.get(BAND_BG, 0), "black": cnt.get((0, 0, 0), 0),
            "top_out_of_palette": worst}


def run(cand_path, ref_path, band_rows=None, serial_log=None, tol=0, max_bad=0, band_tol=0.0):
    if AS8_NAME.search(os.path.basename(cand_path)):
        raise GateError("%s is an -as8 image: the same memory read as 8-bit pixels. It looks right on the bench and is wrong on the "
                        "panel (F-44). Pass the real shot-NNNN.png (10-bit decode) instead." % cand_path)
    cw, ch, crows = read_png(cand_path)
    rw, rh, rrows = read_png(ref_path)
    if serial_log:
        band_rows = band_rows_from_log(serial_log)
    if band_rows is None:
        if (cw, ch) == (2560, 1600):
            band_rows = DEFAULT_BAND_ROWS_2560x1600
        else:
            raise GateError("band height unknown for a %dx%d panel: give --band-rows N or --serial-log (0 for wel2.fb=guest)" % (cw, ch))
    if not 0 <= band_rows < ch:
        raise GateError("band rows %d outside the panel height %d" % (band_rows, ch))
    if rw != cw:
        raise GateError("reference width %d differs from the candidate's %d: pixel equality needs the same resolution" % (rw, cw))
    if rh == ch:
        rwin = rrows[band_rows:]
    elif rh == ch - band_rows:
        rwin = rrows
    else:
        raise GateError("reference height %d is neither the panel height %d nor the guest part %d" % (rh, ch, ch - band_rows))
    win = check_windows(crows[band_rows:], rwin, tol)
    win_ok = win["mismatched_over_tol"] <= max_bad
    res = {"candidate": cand_path, "reference": ref_path, "panel": [cw, ch], "band_rows": band_rows, "tolerance": tol,
           "max_bad_pixels": max_bad, "windows": dict(win, ok=win_ok)}
    band_ok = True
    if band_rows:
        b = check_band(crows[:band_rows])
        problems = []
        if b["out_of_palette"] > band_tol * b["pixels"]:
            problems.append("%d band pixels outside the layer palette" % b["out_of_palette"])
        if b["status_bg_pixels"] == 0:
            problems.append("status background (20,40,75) absent")
        if b["black"] == b["pixels"]:
            problems.append("band is all black")
        band_ok = not problems
        res["band"] = dict(b, ok=band_ok, problems=problems)
    else:
        res["band"] = {"skipped": "band rows = 0 (wel2.fb=guest)", "ok": True}
    res["f44_signature"] = win["f44_signature"]
    res["pass"] = bool(win_ok and band_ok)
    why = []
    if not win_ok:
        why.append("Windows area: %d of %d pixels differ from the reference (max channel diff %d)" %
                   (win["mismatched"], win["pixels"], win["max_channel_diff"]))
    if win["f44_signature"]:
        why.append("F-44 colour signature (8-bit pixels read as x2r10g10b10: orange desktop %d px, cyan dialog %d px)" %
                   (win["orange_252_128_20"], win["cyan_3_255_255"]))
    if not band_ok:
        why.append("band: " + "; ".join(res["band"]["problems"]))
    res["summary"] = ("%d of %d Windows pixels equal, band %d rows ok" % (win["pixels"] - win["mismatched"], win["pixels"], band_rows)
                      if res["pass"] else "; ".join(why))
    return res


def main(argv):
    args, opts = [], {"tol": 0, "max_bad": 0, "band_tol": 0.0, "band_rows": None, "serial_log": None, "json_out": None}
    names = {"--tol": ("tol", int), "--max-bad-pixels": ("max_bad", int), "--band-tol": ("band_tol", float),
             "--band-rows": ("band_rows", int), "--serial-log": ("serial_log", str), "--json-out": ("json_out", str)}
    i = 1
    while i < len(argv):
        a = argv[i]
        if a in ("-h", "--help"):
            sys.stdout.write(__doc__)
            return 0
        if a in names:
            if i + 1 >= len(argv):
                sys.stderr.write("missing value for %s\n" % a)
                return 2
            k, f = names[a]
            try:
                opts[k] = f(argv[i + 1])
            except ValueError:
                sys.stderr.write("bad value for %s\n" % a)
                return 2
            i += 2
        elif a.startswith("--"):
            sys.stderr.write("unknown option %s\n" % a)
            return 2
        else:
            args.append(a)
            i += 1
    if len(args) != 2:
        sys.stderr.write(__doc__)
        return 2
    try:
        res = run(args[0], args[1], opts["band_rows"], opts["serial_log"], opts["tol"], opts["max_bad"], opts["band_tol"])
    except GateError as e:
        sys.stderr.write("REFUSED colour-gate: %s\n" % e)
        return 2
    print("%s colour-gate: %s" % ("PASS" if res["pass"] else "FAIL", res["summary"]))
    js = json.dumps(res, sort_keys=True)
    print(js)
    if opts["json_out"]:
        open(opts["json_out"], "w").write(js + "\n")
    return 0 if res["pass"] else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
