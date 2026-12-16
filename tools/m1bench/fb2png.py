#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# fb2png.py: grab the bench's fake panel through the QEMU monitor (pmemsave) and write it as PNG (stdlib only: socket, zlib, struct).
#   python3 -I fb2png.py <monitor-socket> <base> <width> <height> <stride> <fmt> <out.png> [<crop.png> <crop-rows>]
# fmt = x8r8g8b8 (little-endian words: bytes B,G,R,X) or x2r10g10b10 (bits 29:20 R, 19:10 G, 9:0 B, each shifted down to 8 bits).
# The optional crop is the bottom <crop-rows> rows, full width (the F-46 result block sits at the bottom of the panel).
import os, socket, struct, sys, time, zlib

def monitor(sock_path, cmd, tmo=3.0):
    """Send one HMP command and return what the monitor printed (the banner and the answer; read with a short timeout)."""
    s = socket.socket(socket.AF_UNIX)
    for _ in range(50):
        try:
            s.connect(sock_path); break
        except OSError:
            time.sleep(0.1)
    else:
        raise SystemExit("cannot connect to " + sock_path)
    s.settimeout(tmo)
    def rd():
        d = b""
        try:
            while True:
                c = s.recv(4096)
                if not c: break
                d += c
        except OSError:
            pass
        return d
    rd()
    s.sendall(cmd.encode() + b"\n")
    time.sleep(1.0)
    out = rd()
    s.close()
    return out

def png(path, w, h, rgb):
    raw = b"".join(b"\0" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))

def convert(data, w, h, stride, fmt):
    out = bytearray(w * h * 3)
    for y in range(h):
        row = data[y * stride:y * stride + w * 4]
        o = y * w * 3
        if fmt == "x8r8g8b8":
            out[o + 0:o + w * 3:3] = row[2::4]; out[o + 1:o + w * 3:3] = row[1::4]; out[o + 2:o + w * 3:3] = row[0::4]
        else:
            for x, v in enumerate(struct.unpack("<%dI" % w, row)):
                out[o + 3 * x] = (v >> 22) & 255; out[o + 3 * x + 1] = (v >> 12) & 255; out[o + 3 * x + 2] = (v >> 2) & 255
    return bytes(out)

def main():
    sock, base, w, h, stride, fmt, outp = sys.argv[1:8]
    w, h, stride = int(w), int(h), int(stride)
    if fmt not in ("x8r8g8b8", "x2r10g10b10"): raise SystemExit("bad format " + fmt)
    dump = outp + ".raw"        # next to the PNG (the run folder), not a predictable name in /tmp
    ans = monitor(sock, "pmemsave %d %d \"%s\"" % (int(base, 0), stride * h, dump))
    for _ in range(100):
        if os.path.exists(dump) and os.path.getsize(dump) >= stride * h: break
        time.sleep(0.1)
    if not os.path.exists(dump):
        raise SystemExit("pmemsave made no file; monitor said: %r" % ans[-300:])
    try:
        data = open(dump, "rb").read()
    finally:
        os.path.exists(dump) and os.unlink(dump)
    rgb = convert(data, w, h, stride, fmt)
    png(outp, w, h, rgb)
    print("%s: %dx%d" % (outp, w, h))
    if len(sys.argv) >= 10:
        n = min(int(sys.argv[9]), h)
        png(sys.argv[8], w, n, rgb[(h - n) * w * 3:])
        print("%s: %dx%d" % (sys.argv[8], w, n))

main()
