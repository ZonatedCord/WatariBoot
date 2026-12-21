# SPDX-License-Identifier: MIT
"""Watari tag and GPT validator (host reference of the U-32 classifier rules).

Rules from docs/design/watari-usb/G5-ARCHITECTURE.md 4.1 and 4.2 [verified: that document]:
  - protective MBR (start LBA 1, size = disk - 1 or 0xFFFFFFFF, other entries zero), primary and backup GPT valid (CRC32s) and equal,
  - every partition type in the allow-list (else DiskForeign; foreign wins over a valid tag),
  - exactly one partition of the Watari tag type; its first sector is the ASCII line
    `WATARI-TARGET 1 <GPT disk GUID>` followed by zeros only (else DiskUntagged),
  - fail-closed extras (U-32a, mirrored in WatariDiskClassify): exactly 128 entries, usable range inside the disk, unused
    entries all zero, partition GUIDs nonzero and unique, tag partition exactly 1 MiB,
  - verdict order: unreadable, foreign, untagged, approved.
The C classifier of U-32 is to be checked against fixtures made with this module.
Pure standard library; reads regular files only; never writes.
"""
import struct
import uuid
import zlib

SECTOR = 512
ENTRY_SIZE = 128
ENTRY_COUNT = 128
TAG_SECTORS = 2048    # tag partition: exactly 1 MiB [hypothesis: G5-ARCHITECTURE 4.2]

TYPE_ESP = "C12A7328-F81F-11D2-BA4B-00A0C93EC93B"
TYPE_MSR = "E3C9E316-0B5C-4DB8-817D-F92DF00215AE"
TYPE_BASIC = "EBD0A0A2-B9E5-4433-87C0-68B6B72699C7"
TYPE_RECOVERY = "DE94BBA4-06D1-4D40-A16A-BFD50179D6AC"
TYPE_TAG = "68650C03-FE92-409A-99EE-5EEE56C908F3"
TYPE_SCRATCH = "4F33E938-A457-40F9-B699-AC58587BF364"
ALLOWED = {TYPE_ESP, TYPE_MSR, TYPE_BASIC, TYPE_RECOVERY, TYPE_TAG, TYPE_SCRATCH}

APPROVED, FOREIGN, UNTAGGED, UNREADABLE = "DiskApproved", "DiskForeign", "DiskUntagged", "DiskUnreadable"


def guid_text(raw16):
    return str(uuid.UUID(bytes_le=bytes(raw16))).upper()


def guid_raw(text):
    return uuid.UUID(text).bytes_le


def tag_sector(disk_guid_text):
    """The 512-byte tag sector: ASCII line, then zeros (no newline)."""
    line = ("WATARI-TARGET 1 " + disk_guid_text.upper()).encode("ascii")
    return line + b"\0" * (SECTOR - len(line))


def tag_ok(sector, disk_guid_text):
    return len(sector) >= SECTOR and bytes(sector[:SECTOR]) == tag_sector(disk_guid_text)


def _header(raw):
    if len(raw) < 92 or raw[0:8] != b"EFI PART":
        return None
    (rev, hsize, crc, _res, my, alt, first, last) = struct.unpack_from("<IIIIQQQQ", raw, 8)
    guid = raw[56:72]
    (ent_lba, n, esz, ecrc) = struct.unpack_from("<QIII", raw, 72)
    if rev != 0x00010000 or hsize != 92 or esz != ENTRY_SIZE or n != ENTRY_COUNT:
        return None
    h = bytearray(raw[:92])
    h[16:20] = b"\0\0\0\0"
    if zlib.crc32(bytes(h)) != crc:
        return None
    return dict(my=my, alt=alt, first=first, last=last, guid=bytes(guid), ent_lba=ent_lba, n=n, ecrc=ecrc)


def _read(f, lba, count=1):
    f.seek(lba * SECTOR)
    d = f.read(count * SECTOR)
    if len(d) != count * SECTOR:
        raise ValueError("short read at lba %d" % lba)
    return d


def _load_copy(f, hdr_lba, total_lba):
    h = _header(_read(f, hdr_lba))
    if h is None or h["my"] != hdr_lba or h["first"] > h["last"] or h["last"] >= total_lba:
        return None
    size = h["n"] * ENTRY_SIZE
    nsec = (size + SECTOR - 1) // SECTOR
    if h["ent_lba"] < 2 or h["ent_lba"] + nsec > total_lba - 1 or not (h["ent_lba"] + nsec <= h["first"] or h["ent_lba"] > h["last"]):
        return None      # entry array overlaps the usable partition area
    try:
        ents = _read(f, h["ent_lba"], nsec)[:size]
    except ValueError:
        return None
    if zlib.crc32(ents) != h["ecrc"]:
        return None
    return h, ents


def read_gpt(f, total_lba):
    """Return (header dict, [entries]) or raise ValueError('<reason>') (DiskUnreadable)."""
    mbr = _read(f, 0)
    if mbr[510:512] != b"\x55\xaa":
        raise ValueError("no MBR signature")
    start, size = struct.unpack_from("<II", mbr, 454)
    if (mbr[450] != 0xEE or start != 1 or size != min(total_lba - 1, 0xFFFFFFFF)
            or any(mbr[462:510])):
        raise ValueError("MBR is not a protective MBR (hybrid, none, or wrong start/size)")
    prim = _load_copy(f, 1, total_lba)
    if prim is None:
        raise ValueError("primary GPT damaged")
    alt = prim[0]["alt"]
    if alt != total_lba - 1:
        raise ValueError("backup header not at the last LBA")
    back = _load_copy(f, alt, total_lba)
    if back is None:
        raise ValueError("backup GPT damaged")
    ph, pe = prim
    bh, be = back
    if bh["alt"] != 1 or bh["ent_lba"] == ph["ent_lba"]:
        raise ValueError("backup header does not point back at LBA 1 or shares the entry array")
    if pe != be or ph["guid"] != bh["guid"] or (ph["first"], ph["last"], ph["n"]) != (bh["first"], bh["last"], bh["n"]):
        raise ValueError("primary and backup GPT differ")
    ents = []
    for i in range(ph["n"]):
        e = pe[i * ENTRY_SIZE:(i + 1) * ENTRY_SIZE]
        if e[:16] == b"\0" * 16:
            if any(e):
                raise ValueError("unused partition entry %d holds data" % i)
            continue
        s, l = struct.unpack_from("<QQ", e, 32)
        if s < ph["first"] or l < s or l > ph["last"] or e[16:32] == b"\0" * 16:
            raise ValueError("partition %d outside the usable range" % i)
        ents.append(dict(type=guid_text(e[:16]), guid=guid_text(e[16:32]), start=s, end=l,
                         name=e[56:128].decode("utf-16le", "replace").rstrip("\0")))
    if len({e["guid"] for e in ents}) != len(ents):
        raise ValueError("duplicate unique partition GUIDs")
    ents.sort(key=lambda x: x["start"])
    for a, b in zip(ents, ents[1:]):
        if b["start"] <= a["end"]:
            raise ValueError("overlapping partitions")
    return ph, ents


def classify(path):
    """(verdict, reason) for the image file at `path` (regular file only)."""
    import os
    if os.path.realpath(path).startswith("/dev/"):
        raise ValueError("refusing a device path")
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        return classify_fileobj(f, size)


def classify_fileobj(f, size):
    """(verdict, reason) for an already opened, seekable file object of `size` bytes (read only).
    Used by write-image.py for a device opened by its own guarded code."""
    if size % SECTOR or size < 70 * SECTOR:
        return UNREADABLE, "bad size"
    try:
        hdr, ents = read_gpt(f, size // SECTOR)
    except (ValueError, OSError) as e:
        return UNREADABLE, str(e)
    if not ents:
        return UNTAGGED, "zero partitions"
    for e in ents:
        if e["type"] not in ALLOWED:
            return FOREIGN, "partition type " + e["type"]
    tags = [e for e in ents if e["type"] == TYPE_TAG]
    if len(tags) != 1:
        return UNTAGGED, "%d tag partitions" % len(tags)
    t = tags[0]
    if t["end"] - t["start"] + 1 != TAG_SECTORS:
        return UNTAGGED, "tag partition is not 1 MiB"
    try:
        sec = _read(f, t["start"])
    except (ValueError, OSError) as e:
        return UNREADABLE, str(e)
    if not tag_ok(sec, guid_text(hdr["guid"])):
        return UNTAGGED, "tag line wrong or names another disk"
    return APPROVED, "ok"
