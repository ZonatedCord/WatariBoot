#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the G3/G5a scratch stick image as a regular FILE (never a device) -- task U-45.

Layout (G5-ARCHITECTURE 4.2; sizes in MiB, 512-byte sectors):
  LBA 0        protective MBR            LBA 1 primary GPT header   LBA 2-33 entries (128 x 128 B)
  LBA 2048     WATARI-DATA  (basic data) seeded pattern; its FIRST block (LBA 2048) is all 0x55 -- the block the
               G3 reader WatariUsbRoReadDxe probes (PATTERN_LBA), rest = SHA-256 counter stream, seed as the bench stick
  then         WATARI-TAG   (tag type)   1 MiB; first sector `WATARI-TARGET 1 <disk GUID>` then zeros (4.2)
  then         WATARI-SCRATCH (scratch type) no file system, zero-filled (sparse); the write-test range (G5a)
  last 1 MiB   free; backup entries and backup header at the end (header at the last LBA)
Disk and partition GUIDs are derived from the seed, so the same arguments give the same bytes.

  make-scratch-image.py --out FILE [--seed 0x57415241] [--size MIB] [--data-mib MIB]
  make-scratch-image.py --full --out FILE       the real stick: data 63 MiB (the G3 64 MiB region), scratch >= 1.5 GiB
  make-scratch-image.py --check IMAGE           classify with wtag.py; exit 0 only if DiskApproved
It refuses /dev/* paths and existing files, and calls no disk tool.
"""
import argparse
import hashlib
import importlib.util
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("wtag", os.path.join(HERE, "wtag.py"))
wtag = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(wtag)

SECTOR = 512
MIB = 1024 * 1024
DEFAULT_SEED = 0x57415241
FULL_SIZE_MIB = 63 + 1 + 1 + 1536 + 1 + 1   # data 63, tag 1, scratch 1536, head 1, tail 1 -> 1603
TAG_MIB = 1


def derived_guid(seed, label):
    d = bytearray(hashlib.sha256(b"WATARI-U45" + seed.to_bytes(8, "little") + label.encode()).digest()[:16])
    d[7] = (d[7] & 0x0F) | 0x40      # version-4 style bits in the mixed-endian layout
    d[8] = (d[8] & 0x3F) | 0x80
    return bytes(d)


def pattern_stream(seed, nbytes, first_block_55=True):
    """Yield chunks of `nbytes` of the seeded pattern (SHA-256 counter stream)."""
    sb = (seed & 0xFFFFFFFF).to_bytes(4, "big")      # 0x57415241 -> bytes 57 41 52 41 as in usb-g3-stick.py
    out = bytearray()
    i = 0
    while len(out) < nbytes:
        out += hashlib.sha256(sb + i.to_bytes(8, "little")).digest()
        i += 1
    out = out[:nbytes]
    if first_block_55:
        out[0:SECTOR] = b"\x55" * SECTOR
    return bytes(out)


def entry(type_text, guid, start, end, name):
    e = bytearray(ENTRY_SIZE)
    e[0:16] = wtag.guid_raw(type_text)
    e[16:32] = guid
    struct.pack_into("<QQQ", e, 32, start, end, 0)
    e[56:56 + 72] = name.encode("utf-16le").ljust(72, b"\0")[:72]
    return bytes(e)


ENTRY_SIZE = wtag.ENTRY_SIZE


def header(my, alt, first, last, disk_guid, ent_lba, ecrc):
    h = bytearray(92)
    h[0:8] = b"EFI PART"
    struct.pack_into("<IIIIQQQQ", h, 8, 0x00010000, 92, 0, 0, my, alt, first, last)
    h[56:72] = disk_guid
    struct.pack_into("<QIII", h, 72, ent_lba, wtag.ENTRY_COUNT, ENTRY_SIZE, ecrc)
    struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)))
    return bytes(h).ljust(SECTOR, b"\0")


def build(path, size_mib, data_mib, seed, esp=None):
    """`esp` (opt-in): bytes of a FAT volume (whole MiB) placed in a fourth partition of type ESP, after the scratch range."""
    if os.path.realpath(path).startswith("/dev/") or path.startswith("/dev/"):
        raise ValueError("refusing a /dev path: this tool writes regular files only")
    esp_mib = 0
    if esp is not None:
        if not esp or len(esp) % MIB:
            raise ValueError("the ESP volume must be a whole number of MiB")
        esp_mib = len(esp) // MIB
    scratch_mib = size_mib - 1 - data_mib - TAG_MIB - esp_mib - 1
    if data_mib < 1 or scratch_mib < 1:
        raise ValueError("size too small: need head 1 + data + tag 1 + scratch >= 1 + tail 1 MiB")
    total = size_mib * MIB // SECTOR
    d_start = 2048
    d_end = d_start + data_mib * MIB // SECTOR - 1
    t_start = d_end + 1
    t_end = t_start + TAG_MIB * MIB // SECTOR - 1
    s_start = t_end + 1
    s_end = s_start + scratch_mib * MIB // SECTOR - 1
    e_start = s_end + 1
    e_end = e_start + esp_mib * MIB // SECTOR - 1
    last_usable = total - 34
    assert (e_end if esp_mib else s_end) <= last_usable
    disk = derived_guid(seed, "disk")
    ents = bytearray(ENTRY_SIZE * wtag.ENTRY_COUNT)
    parts = [(wtag.TYPE_BASIC, "data", d_start, d_end, "WATARI-DATA"),
             (wtag.TYPE_TAG, "tag", t_start, t_end, "WATARI-TAG"),
             (wtag.TYPE_SCRATCH, "scratch", s_start, s_end, "WATARI-SCRATCH")]
    if esp_mib:
        parts.append((wtag.TYPE_ESP, "esp", e_start, e_end, "WATARI-ESP"))
    for i, (ty, lab, s, e, nm) in enumerate(parts):
        ents[i * ENTRY_SIZE:(i + 1) * ENTRY_SIZE] = entry(ty, derived_guid(seed, lab), s, e, nm)
    ecrc = zlib.crc32(bytes(ents))
    mbr = bytearray(SECTOR)
    mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack("<II", 1, min(total - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    with open(path, "xb") as f:
        f.truncate(total * SECTOR)
        f.seek(0)
        f.write(mbr)
        f.write(header(1, total - 1, 34, last_usable, disk, 2, ecrc))
        f.write(ents)
        f.seek(d_start * SECTOR)
        f.write(pattern_stream(seed, data_mib * MIB))
        f.seek(t_start * SECTOR)
        f.write(wtag.tag_sector(wtag.guid_text(disk)))
        # scratch partition: left as a hole (zeros)
        if esp_mib:
            f.seek(e_start * SECTOR)
            f.write(esp)
        f.seek((total - 33) * SECTOR)
        f.write(ents)
        f.write(header(total - 1, 1, 34, last_usable, disk, total - 33, ecrc))


def main(argv):
    p = argparse.ArgumentParser(description="Build or check the G3/G5a scratch stick image file.")
    p.add_argument("--out")
    p.add_argument("--check")
    p.add_argument("--seed", default=hex(DEFAULT_SEED))
    p.add_argument("--size", type=int, default=16, help="total MiB (default 16, tests)")
    p.add_argument("--data-mib", type=int, default=4)
    p.add_argument("--full", action="store_true", help="real stick: data 63 MiB, scratch 1536 MiB, total 1603 MiB")
    a = p.parse_args(argv)
    if a.check:
        v, why = wtag.classify(a.check)
        print("%s (%s)" % (v, why))
        return 0 if v == wtag.APPROVED else 1
    if not a.out:
        p.error("--out or --check required")
    if a.full:
        a.size, a.data_mib = FULL_SIZE_MIB, 63
    build(a.out, a.size, a.data_mib, int(a.seed, 0))
    print("wrote %s (%d MiB)" % (a.out, a.size))
    return 0


def run(argv):
    try:
        return main(argv)
    except (OSError, ValueError) as e:
        print("make-scratch-image: %s" % e, file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
