#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Disk fixtures of run-usb-g5.sh (U-39): regular files only, everything synthetic (our own bytes, no real file system of anybody).

  usb-g5-disk.py fat --out FILE --mib N BOOT-PATH=STUB.efi ...     a bare FAT32 volume holding the given files
  usb-g5-disk.py disk --kind KIND --fat FAT --out FILE             a GPT disk built on make-scratch-image.py, plus ESP = FAT
     KIND: good | apfs | ntfs | badprimary | badbackup   (every kind carries the same bootable ESP, so a wrong approval would BOOT)
"""
import argparse
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


msi = _load("msi", os.path.join(HERE, "..", "usb-install", "make-scratch-image.py"))
wtag = msi.wtag
SECTOR = 512
TYPE_APFS = "7C3457EF-0000-11AA-AA11-00306543ECAC"


def short_name(name):
    base, _, ext = name.upper().partition(".")
    if len(base) <= 8 and len(ext) <= 3:
        return (base.ljust(8) + ext.ljust(3)).encode("ascii"), False
    return (base[:6] + "~1").ljust(8).encode("ascii") + ext[:3].ljust(3).encode("ascii"), True


def dir_entry(sname, attr, cluster, size):
    e = bytearray(32)
    e[0:11] = sname
    e[11] = attr
    struct.pack_into("<H", e, 20, cluster >> 16)
    struct.pack_into("<HI", e, 26, cluster & 0xFFFF, size)
    return bytes(e)


def lfn_entries(name, sname):
    csum = 0
    for c in sname:
        csum = (((csum & 1) << 7) + (csum >> 1) + c) & 0xFF
    units = list(struct.unpack("<%dH" % len(name), name.encode("utf-16le"))) + [0]
    while len(units) % 13:
        units.append(0xFFFF)
    out = []
    n = len(units) // 13
    for i in range(n):
        u = units[i * 13:(i + 1) * 13]
        e = bytearray(32)
        e[0] = (i + 1) | (0x40 if i == n - 1 else 0)
        e[11], e[13] = 0x0F, csum
        e[1:11] = struct.pack("<5H", *u[0:5])
        e[14:26] = struct.pack("<6H", *u[5:11])
        e[28:32] = struct.pack("<2H", *u[11:13])
        out.insert(0, bytes(e))
    return b"".join(out)


def fat32(path, mib, files):
    total = mib * 2048
    reserved = 32
    fatsz = ((total - reserved) * 4 + SECTOR - 1) // (SECTOR + 8) + 1
    data0 = reserved + 2 * fatsz
    if total - data0 < 65525:
        raise ValueError("too small for FAT32")
    fat = {0: 0x0FFFFFF8, 1: 0x0FFFFFFF, 2: 0x0FFFFFFF}
    content, nxt = {}, [3]
    tree = {}
    for spec, src in files:
        parts = spec.split("/")
        d = tree
        for p in parts[:-1]:
            d = d.setdefault(p, {})
        with open(src, "rb") as f:
            d[parts[-1]] = f.read()

    def alloc(data):
        n = max(1, (len(data) + SECTOR - 1) // SECTOR)
        first = nxt[0]
        for i in range(n):
            fat[first + i] = first + i + 1 if i < n - 1 else 0x0FFFFFFF
        content[first] = data
        nxt[0] += n
        return first

    def mkdir(node, me, parent):
        ents = b""
        if me != 2:
            ents += dir_entry(b".          ", 0x10, me, 0) + dir_entry(b"..         ", 0x10, 0 if parent == 2 else parent, 0)
        for name, val in node.items():
            sname, long_ = short_name(name)
            if isinstance(val, dict):
                c = alloc(b"\0" * SECTOR)        # one-sector directories: enough for the fixtures
                content[c] = mkdir(val, c, me)
                attr, size = 0x10, 0
            else:
                c, attr, size = alloc(val), 0x20, len(val)
            if long_ or name != name.upper():
                ents += lfn_entries(name, sname)
            ents += dir_entry(sname, attr, c, size)
        if len(ents) > SECTOR:
            raise ValueError("directory too large")
        return ents.ljust(SECTOR, b"\0")

    content[2] = mkdir(tree, 2, 2)
    bs = bytearray(SECTOR)
    bs[0:11] = b"\xeb\x58\x90WATARI  "
    struct.pack_into("<HBHBHHBHHHII", bs, 11, SECTOR, 1, reserved, 2, 0, 0, 0xF8, 0, 63, 255, 0, total)
    struct.pack_into("<IHHIHH", bs, 36, fatsz, 0, 0, 2, 1, 6)
    bs[64], bs[66] = 0x80, 0x29
    struct.pack_into("<I", bs, 67, 0x57415241)
    bs[71:90] = b"WATARIESP  FAT32   "
    bs[510:512] = b"\x55\xaa"
    info = bytearray(SECTOR)
    struct.pack_into("<I", info, 0, 0x41615252)
    struct.pack_into("<III", info, 484, 0x61417272, 0xFFFFFFFF, 0xFFFFFFFF)
    info[510:512] = b"\x55\xaa"
    table = bytearray(fatsz * SECTOR)
    for k, v in fat.items():
        struct.pack_into("<I", table, k * 4, v)
    with open(path, "xb") as f:
        f.truncate(total * SECTOR)
        for lba, data in ((0, bs), (1, info), (6, bs), (7, info), (reserved, table), (reserved + fatsz, table)):
            f.seek(lba * SECTOR)
            f.write(data)
        for c, data in content.items():
            f.seek((data0 + c - 2) * SECTOR)
            f.write(data)


def rewrite_entries(path, change):
    """Apply `change(entries bytearray)` to both GPT copies and recompute the CRCs."""
    with open(path, "r+b") as f:
        for hlba in (1, os.path.getsize(path) // SECTOR - 1):
            f.seek(hlba * SECTOR)
            h = bytearray(f.read(SECTOR))
            elba = struct.unpack_from("<Q", h, 72)[0]
            f.seek(elba * SECTOR)
            ents = bytearray(f.read(128 * 128))
            change(ents)
            f.seek(elba * SECTOR)
            f.write(ents)
            struct.pack_into("<I", h, 88, zlib.crc32(bytes(ents)))
            struct.pack_into("<I", h, 16, 0)
            struct.pack_into("<I", h, 16, zlib.crc32(bytes(h[:92])))
            f.seek(hlba * SECTOR)
            f.write(h)


def disk(path, kind, fat_path, seed):
    with open(fat_path, "rb") as f:
        esp = f.read()
    msi.build(path, 16 + len(esp) // (1024 * 1024), 4, seed, esp=esp)
    # entry order of the builder: 0 data, 1 tag, 2 scratch, 3 ESP
    with open(path, "rb") as f:
        f.seek(2 * SECTOR)
        ents = f.read(128 * 128)
    data_start = struct.unpack_from("<Q", ents, 32)[0]
    if kind == "apfs":
        def change(e):
            e[0:16] = wtag.guid_raw(TYPE_APFS)
        rewrite_entries(path, change)
        with open(path, "r+b") as f:                  # container superblock magic only, synthetic
            f.seek(data_start * SECTOR + 32)
            f.write(b"NXSB")
    elif kind == "ntfs":
        def change(e):
            e[128:256] = b"\0" * 128                  # no tag partition
        rewrite_entries(path, change)
        with open(path, "r+b") as f:                  # NTFS OEM id only, synthetic
            f.seek(data_start * SECTOR)
            f.write(b"\xeb\x52\x90NTFS    ")
    elif kind in ("badprimary", "badbackup"):
        hlba = 1 if kind == "badprimary" else os.path.getsize(path) // SECTOR - 1
        with open(path, "r+b") as f:
            f.seek(hlba * SECTOR + 16)                # the header CRC32
            c = bytearray(f.read(4))
            c[0] ^= 0xFF
            f.seek(hlba * SECTOR + 16)
            f.write(c)
    elif kind != "good":
        raise ValueError("unknown kind " + kind)
    print("%s: %s (%s)" % (kind, *wtag.classify(path)))


def main(argv):
    p = argparse.ArgumentParser()
    sub = p.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("fat")
    a.add_argument("--out", required=True)
    a.add_argument("--mib", type=int, default=40)
    a.add_argument("files", nargs="+")
    b = sub.add_parser("disk")
    b.add_argument("--out", required=True)
    b.add_argument("--kind", required=True)
    b.add_argument("--fat", required=True)
    b.add_argument("--seed", type=lambda v: int(v, 0), default=msi.DEFAULT_SEED)
    n = p.parse_args(argv)
    for path in [n.out]:
        if os.path.realpath(path).startswith("/dev/"):
            raise ValueError("refusing a /dev path")
    if n.cmd == "fat":
        fat32(n.out, n.mib, [f.split("=", 1) for f in n.files])
    else:
        disk(n.out, n.kind, n.fat, n.seed)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
