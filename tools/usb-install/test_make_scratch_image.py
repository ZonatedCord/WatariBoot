# SPDX-License-Identifier: MIT
"""Tests for make-scratch-image.py and wtag.py. Run: python3 -I tools/usb-install/test_make_scratch_image.py"""
import hashlib
import importlib.util
import os
import struct
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    s = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(s)
    s.loader.exec_module(m)
    return m


wtag = load("wtag", "wtag.py")
mk = load("mk", "make-scratch-image.py")
S = 512


def sha(p):
    with open(p, "rb") as f:
        return hashlib.sha256(f.read()).hexdigest()


def rd(p):
    with open(p, "rb") as f:
        return f.read()


class Base(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.addCleanup(self.d.cleanup)

    def build(self, name="a.img", size=8, data=2, seed=0x57415241):
        p = os.path.join(self.d.name, name)
        mk.build(p, size, data, seed)
        return p

    def copy_with(self, src, offset, newbyte, name="c.img"):
        b = bytearray(rd(src))
        b[offset] = newbyte
        p = os.path.join(self.d.name, name)
        with open(p, "wb") as f:
            f.write(b)
        return p

    def gpt(self, p):
        with open(p, "rb") as f:
            return wtag.read_gpt(f, os.path.getsize(p) // S)


class Determinism(Base):
    def test_same_hash_twice(self):
        self.assertEqual(sha(self.build("a.img")), sha(self.build("b.img")))

    def test_wrong_seed_differs(self):
        self.assertNotEqual(sha(self.build("a.img")), sha(self.build("b.img", seed=0x57415242)))

    def test_refuses_dev_and_existing(self):
        with self.assertRaises(ValueError):
            mk.build("/dev/null", 8, 2, 1)
        p = self.build()
        with self.assertRaises(FileExistsError):
            mk.build(p, 8, 2, 1)

    def test_too_small(self):
        with self.assertRaises(ValueError):
            mk.build(os.path.join(self.d.name, "x.img"), 4, 2, 1)


class Cli(Base):
    def test_no_tracebacks(self):
        import contextlib, io
        p = self.build()
        for argv in (["--check", os.path.join(self.d.name, "missing.img")],
                     ["--check", "/dev/null"],
                     ["--out", p],
                     ["--out", "/dev/null"],
                     ["--out", os.path.join(self.d.name, "s.img"), "--size", "3"]):
            err = io.StringIO()
            with contextlib.redirect_stderr(err):
                self.assertEqual(mk.run(argv), 1, argv)
            self.assertEqual(len(err.getvalue().strip().splitlines()), 1, argv)

    def test_entry_array_overlap_unreadable(self):
        p = self.build()
        b = bytearray(rd(p))
        struct.pack_into("<Q", b, S + 72, 40)       # entries LBA inside usable area
        struct.pack_into("<I", b, S + 16, 0)
        struct.pack_into("<I", b, S + 16, zlib.crc32(bytes(b[S:S + 92])))
        q = os.path.join(self.d.name, "ov.img")
        with open(q, "wb") as f:
            f.write(b)
        self.assertEqual(wtag.classify(q)[0], wtag.UNREADABLE)


class Gpt(Base):
    def test_structure(self):
        p = self.build()
        b = rd(p)
        total = len(b) // S
        self.assertEqual(b[510:512], b"\x55\xaa")
        self.assertEqual(b[450], 0xEE)
        ph, be = b[S:S + 92], b[(total - 1) * S:(total - 1) * S + 92]
        for h, my, alt in ((ph, 1, total - 1), (be, total - 1, 1)):
            self.assertEqual(h[:8], b"EFI PART")
            z = bytearray(h)
            z[16:20] = b"\0" * 4
            self.assertEqual(zlib.crc32(bytes(z)), struct.unpack_from("<I", h, 16)[0])
            self.assertEqual(struct.unpack_from("<QQ", h, 24), (my, alt))
        ents_p = b[2 * S:2 * S + 128 * 128]
        ents_b = b[(total - 33) * S:(total - 33) * S + 128 * 128]
        self.assertEqual(ents_p, ents_b)
        crc = struct.unpack_from("<I", ph, 88)[0]
        self.assertEqual(zlib.crc32(ents_p), crc)
        self.assertEqual(struct.unpack_from("<I", be, 88)[0], crc)
        self.assertEqual(be[56:72], ph[56:72])
        types = [wtag.guid_text(ents_p[i * 128:i * 128 + 16]) for i in range(3)]
        self.assertEqual(types, [wtag.TYPE_BASIC, wtag.TYPE_TAG, wtag.TYPE_SCRATCH])
        self.assertEqual(ents_p[3 * 128:4 * 128], b"\0" * 128)

    def test_layout(self):
        h, e = self.gpt(self.build(size=8, data=2))
        self.assertEqual([x["name"] for x in e], ["WATARI-DATA", "WATARI-TAG", "WATARI-SCRATCH"])
        self.assertEqual(e[0]["start"], 2048)
        self.assertEqual(e[1]["end"] - e[1]["start"] + 1, 2048)       # tag 1 MiB
        self.assertEqual(e[2]["end"] - e[2]["start"] + 1, 3 * 2048)    # 8 - 1 - 2 - 1 - 1
        self.assertLessEqual(e[2]["end"], h["last"])

    def test_classifier_approves(self):
        self.assertEqual(wtag.classify(self.build())[0], wtag.APPROVED)

    def test_damaged_gpt_unreadable(self):
        p = self.build()
        self.assertEqual(wtag.classify(self.copy_with(p, S + 40, 0xFF))[0], wtag.UNREADABLE)
        total = os.path.getsize(p) // S
        self.assertEqual(wtag.classify(self.copy_with(p, (total - 1) * S + 40, 0xFF, "d.img"))[0], wtag.UNREADABLE)
        self.assertEqual(wtag.classify(self.copy_with(p, 2 * S + 5, 0x77, "e.img"))[0], wtag.UNREADABLE)

    def test_foreign_type_wins_over_tag(self):
        p = self.build()
        b = bytearray(rd(p))
        total = len(b) // S
        apfs = wtag.guid_raw("7C3457EF-0000-11AA-AA11-00306543ECAC")
        b[2 * S:2 * S + 16] = apfs
        b[(total - 33) * S:(total - 33) * S + 16] = apfs
        crc = zlib.crc32(bytes(b[2 * S:2 * S + 128 * 128]))
        for base in (S, (total - 1) * S):
            struct.pack_into("<I", b, base + 88, crc)
            struct.pack_into("<I", b, base + 16, 0)
            struct.pack_into("<I", b, base + 16, zlib.crc32(bytes(b[base:base + 92])))
        q = os.path.join(self.d.name, "f.img")
        with open(q, "wb") as f:
            f.write(b)
        self.assertEqual(wtag.classify(q)[0], wtag.FOREIGN)


class FailClosedExtras(Base):
    """The U-32a checks added to wtag.py (mirrored in WatariDiskClassify)."""

    def mutate(self, fn, refix=True):
        self.n = getattr(self, "n", 0) + 1
        p = self.build("m%d.img" % self.n)
        b = bytearray(rd(p))
        fn(b, len(b) // S)
        if refix:
            total = len(b) // S
            for hdr, ents in ((S, 2 * S), ((total - 1) * S, (total - 33) * S)):
                if hdr == (total - 1) * S:
                    b[ents:ents + 16384] = b[2 * S:2 * S + 16384]
                struct.pack_into("<I", b, hdr + 88, zlib.crc32(bytes(b[ents:ents + 16384])))
                struct.pack_into("<I", b, hdr + 16, 0)
                struct.pack_into("<I", b, hdr + 16, zlib.crc32(bytes(b[hdr:hdr + 92])))
        q = os.path.join(self.d.name, "q%d.img" % self.n)
        with open(q, "wb") as f:
            f.write(b)
        return wtag.classify(q)[0]

    def test_tag_partition_size(self):
        self.assertEqual(self.mutate(lambda b, t: struct.pack_into("<Q", b, 2 * S + 128 + 40,
                                                                    struct.unpack_from("<Q", b, 2 * S + 128 + 40)[0] - 1)), wtag.UNTAGGED)

    def test_unique_partition_guids(self):
        self.assertEqual(self.mutate(lambda b, t: b.__setitem__(slice(2 * S + 256 + 16, 2 * S + 256 + 32), bytes(b[2 * S + 16:2 * S + 32]))),
                         wtag.UNREADABLE)
        self.assertEqual(self.mutate(lambda b, t: b.__setitem__(slice(2 * S + 16, 2 * S + 32), b"\0" * 16)), wtag.UNREADABLE)

    def test_protective_mbr_start_size_and_rest(self):
        for off, fmt, v in ((454, "<I", 0), (454, "<I", 2), (458, "<I", 100), (458, "<I", 0xFFFFFFFF)):
            self.assertEqual(self.mutate(lambda b, t, off=off, fmt=fmt, v=v: struct.pack_into(fmt, b, off, v), False), wtag.UNREADABLE)
        self.assertEqual(self.mutate(lambda b, t: b.__setitem__(446 + 16 + 8, 1), False), wtag.UNREADABLE)

    def test_unused_entries_must_be_zero(self):
        self.assertEqual(self.mutate(lambda b, t: b.__setitem__(2 * S + 7 * 128 + 127, 1)), wtag.UNREADABLE)
        self.assertEqual(self.mutate(lambda b, t: b.__setitem__(2 * S + 7 * 128 + 60, 0x78)), wtag.UNREADABLE)

    def test_gap_in_the_array_is_legal(self):
        def gap(b, t):
            b[2 * S + 9 * 128:2 * S + 10 * 128] = b[2 * S + 256:2 * S + 384]
            b[2 * S + 256:2 * S + 384] = b"\0" * 128
        self.assertEqual(self.mutate(gap), wtag.APPROVED)

    def test_backup_header_rules_and_entry_lba(self):
        for off, v in ((72, 0xFFFFFFFFFFFFFFF6), (72, 2), (72, None), (32, 2)):
            def f(b, t, off=off, v=v):
                h = (t - 1) * S
                struct.pack_into("<Q", b, h + off, t - 20 if v is None else v)
            self.assertEqual(self.mutate(f), wtag.UNREADABLE, (off, v))
        self.assertEqual(self.mutate(lambda b, t: struct.pack_into("<Q", b, S + 72, 0xFFFFFFFFFFFFFFF6)), wtag.UNREADABLE)

    def test_entry_count_and_usable_range(self):
        self.assertEqual(self.mutate(lambda b, t: struct.pack_into("<I", b, S + 80, 127)), wtag.UNREADABLE)
        self.assertEqual(self.mutate(lambda b, t: (struct.pack_into("<Q", b, S + 48, t), struct.pack_into("<Q", b, (t - 1) * S + 48, t))),
                         wtag.UNREADABLE)


class Tag(Base):
    def tag_off(self, p):
        return self.gpt(p)[1][1]["start"] * S

    def test_tag_text(self):
        p = self.build()
        o = self.tag_off(p)
        sec = rd(p)[o:o + S]
        h, _ = self.gpt(p)
        line = ("WATARI-TARGET 1 " + wtag.guid_text(h["guid"])).encode()
        self.assertEqual(sec, line + b"\0" * (S - len(line)))

    def test_every_single_byte_change_refused(self):
        p = self.build()
        o = self.tag_off(p)
        orig = rd(p)[o:o + S]
        for i in range(S):
            for nb in (orig[i] ^ 0x01, 0xFF if orig[i] != 0xFF else 0):
                q = self.copy_with(p, o + i, nb)
                self.assertEqual(wtag.classify(q)[0], wtag.UNTAGGED, "byte %d accepted" % i)

    def test_tag_of_another_disk_refused(self):
        p = self.build()
        o = self.tag_off(p)
        b = bytearray(rd(p))
        b[o:o + S] = wtag.tag_sector("00000000-0000-4000-8000-000000000000")
        q = os.path.join(self.d.name, "o.img")
        with open(q, "wb") as f:
            f.write(b)
        self.assertEqual(wtag.classify(q)[0], wtag.UNTAGGED)

    def test_cli_check(self):
        p = self.build()
        self.assertEqual(mk.main(["--check", p]), 0)
        self.assertEqual(mk.main(["--check", self.copy_with(p, self.tag_off(p) + 20, 0x41)]), 1)


class Pattern(Base):
    def test_g3_reader_blocks(self):
        b = rd(self.build())
        self.assertEqual(b[510:512], b"\x55\xaa")                         # block 0 signature (sig=55AA)
        self.assertEqual(b[2048 * S:2049 * S], b"\x55" * S)               # PATTERN_LBA = 2048
        self.assertNotEqual(b[2049 * S:2050 * S], b"\x55" * S)
        exp = hashlib.sha256(b"\x57\x41\x52\x41" + (16).to_bytes(8, "little")).digest()   # stream block 16 = offset 512
        self.assertEqual(b[2049 * S:2049 * S + 32], exp)

    def test_data_partition_filled_scratch_zero(self):
        p = self.build(size=8, data=2)
        b = rd(p)
        _, e = self.gpt(p)
        data = b[e[0]["start"] * S:(e[0]["end"] + 1) * S]
        self.assertEqual(len(data), 2 * 1024 * 1024)
        self.assertGreater(len(set(data[S:4096])), 100)
        scr = b[e[2]["start"] * S:(e[2]["end"] + 1) * S]
        self.assertEqual(scr, b"\0" * len(scr))


if __name__ == "__main__":
    unittest.main()
