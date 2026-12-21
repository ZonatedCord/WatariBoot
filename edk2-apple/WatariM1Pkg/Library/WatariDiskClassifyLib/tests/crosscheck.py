#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Cross-check of the C classifier against the Python reference: both must give the same verdict on every fixture.

Fixtures: images built by tools/usb-install/make-scratch-image.py, plus mutated copies, in a temp dir (regular files only).
Usage: python3 -I crosscheck.py <path of the classify_file binary>
"""
import importlib.util
import os
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.normpath(os.path.join(HERE, "../../../../../tools/usb-install"))
S = 512


def load(name, fn):
    s = importlib.util.spec_from_file_location(name, os.path.join(TOOLS, fn))
    m = importlib.util.module_from_spec(s)
    s.loader.exec_module(m)
    return m


wtag = load("wtag", "wtag.py")
mk = load("mk", "make-scratch-image.py")


def fix(b, mirror=True):
    """Recompute entry and header CRCs of both copies (mirror: copy primary entries to the backup first)."""
    total = len(b) // S
    pe, be = 2 * S, (total - 33) * S
    if mirror:
        b[be:be + 16384] = b[pe:pe + 16384]
    for hdr, ents in ((S, pe), ((total - 1) * S, be)):
        struct.pack_into("<I", b, hdr + 88, zlib.crc32(bytes(b[ents:ents + 16384])))
        struct.pack_into("<I", b, hdr + 16, 0)
        struct.pack_into("<I", b, hdr + 16, zlib.crc32(bytes(b[hdr:hdr + 92])))


def put(b, off, fmt, v):
    struct.pack_into(fmt, b, off, v)


def mutations(base, tag_off, total):
    """Yield (name, bytearray)."""
    def m(name, fn, refix=True, mirror=True):
        b = bytearray(base)
        fn(b)
        if refix:
            fix(b, mirror)
        return name, b
    pe, be = 2 * S, (total - 33) * S
    ph, bh = S, (total - 1) * S
    apfs = wtag.guid_raw("7C3457EF-0000-11AA-AA11-00306543ECAC")
    linux = wtag.guid_raw("0FC63DAF-8483-4772-8E79-3D69D8477DE4")
    yield "base", bytearray(base)
    yield m("apfs+tag", lambda b: b.__setitem__(slice(pe, pe + 16), apfs))
    yield m("linux+tag", lambda b: b.__setitem__(slice(pe, pe + 16), linux))
    for nm, t in (("esp", wtag.TYPE_ESP), ("msr", wtag.TYPE_MSR), ("rec", wtag.TYPE_RECOVERY), ("scr", wtag.TYPE_SCRATCH)):
        yield m("data=" + nm, lambda b, t=t: b.__setitem__(slice(pe, pe + 16), wtag.guid_raw(t)))
    yield m("untagged ntfs", lambda b: b.__setitem__(slice(pe + 128, pe + 384), b"\0" * 256))
    yield m("zero parts", lambda b: b.__setitem__(slice(pe, pe + 384), b"\0" * 384))
    yield m("two tags", lambda b: b.__setitem__(slice(pe + 256, pe + 272), wtag.guid_raw(wtag.TYPE_TAG)))
    yield m("no tag", lambda b: b.__setitem__(slice(pe + 128, pe + 144), wtag.guid_raw(wtag.TYPE_SCRATCH)))
    yield m("tag other disk", lambda b: b.__setitem__(slice(tag_off, tag_off + S), wtag.tag_sector("00000000-0000-4000-8000-000000000000")), False)
    yield m("tag size short", lambda b: put(b, pe + 128 + 40, "<Q", struct.unpack_from("<Q", b, pe + 128 + 40)[0] - 1))
    yield m("tag size long", lambda b: (put(b, pe + 128 + 40, "<Q", struct.unpack_from("<Q", b, pe + 128 + 40)[0] + 1),
                                        put(b, pe + 256 + 32, "<Q", struct.unpack_from("<Q", b, pe + 256 + 32)[0] + 1)))
    yield m("copies differ", lambda b: b.__setitem__(be + 56, b[be + 56] ^ 1), True, False)
    yield m("backup guid differs", lambda b: b.__setitem__(bh + 60, b[bh + 60] ^ 1))
    yield m("backup not last", lambda b: put(b, ph + 32, "<Q", total - 2))
    yield m("dup guid", lambda b: b.__setitem__(slice(pe + 256 + 16, pe + 256 + 32), bytes(b[pe + 16:pe + 32])))
    yield m("zero guid", lambda b: b.__setitem__(slice(pe + 16, pe + 32), b"\0" * 16))
    yield m("unused dirty", lambda b: b.__setitem__(pe + 7 * 128 + 127, 1))
    yield m("unused dirty name", lambda b: b.__setitem__(pe + 7 * 128 + 60, 0x78))
    yield m("gap", lambda b: (b.__setitem__(slice(pe + 9 * 128, pe + 10 * 128), bytes(b[pe + 256:pe + 384])),
                             b.__setitem__(slice(pe + 256, pe + 384), b"\0" * 128)))
    yield m("out of range", lambda b: put(b, pe + 256 + 40, "<Q", total - 33))
    yield m("before first", lambda b: put(b, pe + 32, "<Q", 33))
    yield m("overlap", lambda b: put(b, pe + 40, "<Q", struct.unpack_from("<Q", b, pe + 128 + 32)[0]))
    yield m("end<start", lambda b: put(b, pe + 256 + 40, "<Q", struct.unpack_from("<Q", b, pe + 256 + 32)[0] - 1))
    yield m("count 127", lambda b: put(b, ph + 80, "<I", 127))
    yield m("count 1024", lambda b: put(b, ph + 80, "<I", 1024))
    yield m("ent in usable", lambda b: put(b, ph + 72, "<Q", 40))
    yield m("ent wrap", lambda b: put(b, ph + 72, "<Q", 0xFFFFFFFFFFFFFFF6))
    yield m("backup ent wrap", lambda b: put(b, bh + 72, "<Q", 0xFFFFFFFFFFFFFFF6))
    yield m("ent over backup hdr", lambda b: put(b, bh + 72, "<Q", total - 20))
    yield m("backup alt 2", lambda b: put(b, bh + 32, "<Q", 2))
    yield m("shared entries", lambda b: put(b, bh + 72, "<Q", 2))
    yield m("hdr size 96", lambda b: put(b, ph + 12, "<I", 96))
    yield m("last beyond", lambda b: (put(b, ph + 48, "<Q", total), put(b, bh + 48, "<Q", total)))
    yield m("first>last", lambda b: (put(b, ph + 40, "<Q", total - 10), put(b, bh + 40, "<Q", total - 10)))
    yield m("mbr sig", lambda b: b.__setitem__(510, 0), False)
    yield m("mbr hybrid type", lambda b: b.__setitem__(446 + 16 + 4, 7), False)
    yield m("mbr hybrid data", lambda b: b.__setitem__(446 + 16 + 8, 1), False)
    yield m("mbr start 0", lambda b: put(b, 454, "<I", 0), False)
    yield m("mbr start 2", lambda b: put(b, 454, "<I", 2), False)
    yield m("mbr size", lambda b: put(b, 458, "<I", 100), False)
    yield m("mbr size max", lambda b: put(b, 458, "<I", 0xFFFFFFFF), False)
    yield m("mbr not ee", lambda b: b.__setitem__(450, 7), False)
    yield m("mbr bootcode noise", lambda b: b.__setitem__(100, 0xAA), False)
    yield m("backup missing", lambda b: b.__setitem__(slice(bh, bh + S), b"\0" * S), False)
    # raw single-byte flips with no CRC repair: MBR tail, both headers, first entries (both copies), the tag sector
    for off in list(range(440, 512)) + [ph + i for i in range(92)] + [bh + i for i in range(92)] + \
            [pe + i for i in range(0, 512, 7)] + [be + i for i in range(0, 512, 7)] + [tag_off + i for i in range(S)]:
        def flip(b, off=off):
            b[off] ^= 0x01
        yield m("flip@%d" % off, flip, False)
    # flips with the CRCs repaired afterwards: the semantic checks decide
    for off in list(range(ph, ph + 92)) + [pe + i for i in range(384)]:
        def flipf(b, off=off):
            b[off] ^= 0x10
        yield m("fixed flip@%d" % off, flipf, True, off >= pe and off < pe + 16384)


def main(binary):
    bad = n = 0
    proc = subprocess.Popen([binary, "-"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1)
    with tempfile.TemporaryDirectory() as d:
        base_path = os.path.join(d, "base.img")
        mk.build(base_path, 5, 1, 0x57415241)
        with open(base_path, "rb") as f:
            base = f.read()
        total = len(base) // S
        _, ents = wtag.read_gpt(open(base_path, "rb"), total)
        tag_off = [e for e in ents if e["type"] == wtag.TYPE_TAG][0]["start"] * S
        counts = {}
        p = os.path.join(d, "x.img")

        # one file is kept equal to the base image; a case patches only the differing sectors, then restores them
        with open(p, "wb") as f:
            f.write(base)
        fh = open(p, "r+b")

        def patch(src, dst_len):
            """Make the file hold `src`: write the sectors that differ from the file's current content."""
            cur = bytes(patch.cur)
            if len(src) != len(cur):
                fh.seek(0)
                fh.write(src)
                fh.truncate(len(src))
            else:
                for s in range(0, len(src), S):
                    if src[s:s + S] != cur[s:s + S]:
                        fh.seek(s)
                        fh.write(src[s:s + S])
            fh.flush()
            patch.cur = src

        patch.cur = base

        def check(name, data):
            nonlocal bad, n
            data = bytes(data)
            patch(data, len(data))
            want = wtag.classify(p)[0]
            proc.stdin.write(p + "\n")
            proc.stdin.flush()
            got = proc.stdout.readline().split(" ")[0]
            n += 1
            counts[want] = counts.get(want, 0) + 1
            if got != want:
                bad += 1
                print("MISMATCH %-28s python=%s c=%s" % (name, want, got))

        for name, data in mutations(base, tag_off, total):
            check(name, data)
        # sizes: truncated, zero, tiny, odd
        for name, cut in (("zero size", 0), ("1 sector", S), ("69 sectors", 69 * S), ("70 sectors", 70 * S),
                          ("short by 1 sector", len(base) - S), ("short by 1 byte", len(base) - 1), ("one byte extra", None)):
            check(name, base + b"\0" if cut is None else base[:cut])
        # every single byte of the tag sector, each with a second value
        for i in range(S):
            b = bytearray(base)
            b[tag_off + i] = 0xFF if b[tag_off + i] != 0xFF else 0
            check("tag byte %d" % i, b)
    proc.stdin.close()
    proc.wait()
    print("cross-check: %d fixtures, %d mismatches; verdicts seen: %s" % (n, bad, ", ".join("%s=%d" % kv for kv in sorted(counts.items()))))
    for v in (wtag.APPROVED, wtag.FOREIGN, wtag.UNTAGGED, wtag.UNREADABLE):
        if v not in counts:
            print("verdict never exercised:", v)
            bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
