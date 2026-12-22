#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Off-machine judge of the G5a write proof (task U-38). It only reads; it never writes anything but the snapshot file.

  verify-write-test.py snapshot IMAGE --out SNAP.json [--max-mib 1024]          BEFORE the write test
  verify-write-test.py check IMAGE --snapshot SNAP.json [--seed 0x57415257]      AFTER it
                              [--expect-sha HEX] [--sectors N]

The written region is the first min(scratch partition, --max-mib) sectors (rounded down to even) of the one WATARI-SCRATCH
partition, as the firmware computes it. `check` recomputes the pattern from the seed, compares that region byte by byte, and
requires every other byte of the disk (the rest of the scratch partition included) to hash as in the snapshot.
--expect-sha is the "expected sha256" line of the screen, --sectors its sector count.

IMAGE is a regular file. A /dev node is refused unless --device-read-only is given: the node is then opened O_RDONLY. Only
for Marco's own hands on the writing Mac (docs/procedures/m3a-usb-g5.md); tests never use it.
Exit 0 = verified, 1 = refused or mismatch, 2 = usage.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import stat
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


wtag = _load("wtag", os.path.join(HERE, "wtag.py"))
SECTOR = 512
MIB = 1024 * 1024
DEFAULT_SEED = 0x57415257
SCRATCH_NAME = "WATARI-SCRATCH"


class Disk:
    """Read-only, sector-aligned access to an image file or (opt-in) a device node."""

    def __init__(self, path, device_ok):
        real = os.path.realpath(path)
        is_dev = real.startswith("/dev/") or path.startswith("/dev/")
        if is_dev and not device_ok:
            raise ValueError("refusing a /dev path (see --device-read-only)")
        self.fd = os.open(path, os.O_RDONLY)
        st = os.fstat(self.fd)
        if not stat.S_ISREG(st.st_mode) and not device_ok:
            raise ValueError("not a regular file")
        self.pos = 0
        if stat.S_ISREG(st.st_mode):
            if st.st_size % SECTOR:
                raise ValueError("size is not a multiple of 512")
            self.total = st.st_size // SECTOR
        else:
            # a raw device does not tell its size by seeking: take it from the primary GPT header's alternate LBA
            h = os.pread(self.fd, SECTOR, SECTOR)
            if h[0:8] != b"EFI PART":
                raise ValueError("no GPT header at LBA 1")
            self.total = int.from_bytes(h[32:40], "little") + 1

    def seek(self, off):
        self.pos = off

    def read(self, n):
        d = os.pread(self.fd, n, self.pos)
        self.pos += len(d)
        return d

    def chunks(self, start_lba, end_lba):
        """Bytes of [start_lba, end_lba) in pieces of at most 1 MiB; a short read is an error."""
        lba = start_lba
        while lba < end_lba:
            n = min(end_lba - lba, MIB // SECTOR)
            d = os.pread(self.fd, n * SECTOR, lba * SECTOR)
            if len(d) != n * SECTOR:
                raise ValueError("short read at lba %d" % lba)
            yield lba, d
            lba += n


def scratch_of(disk):
    hdr, ents = wtag.read_gpt(disk, disk.total)
    by_type = [e for e in ents if e["type"] == wtag.TYPE_SCRATCH]
    by_name = [e for e in ents if e["name"] == SCRATCH_NAME]
    if len(by_type) != 1 or len(by_name) != 1 or by_type[0] != by_name[0]:
        raise ValueError("need exactly one WATARI-SCRATCH partition (%d of the type, %d of the name)" % (len(by_type), len(by_name)))
    return wtag.guid_text(hdr["guid"]), by_type[0]


def outside_sha(disk, start, sectors):
    h = hashlib.sha256()
    for a, b in ((0, start), (start + sectors, disk.total)):
        for _, d in disk.chunks(a, b):
            h.update(d)
    return h.hexdigest()


def pattern(seed, rel_sector, sectors):
    """As WwtPattern(): 32-byte block i = SHA-256(seed BE32 || i LE64)."""
    pre = hashlib.sha256((seed & 0xFFFFFFFF).to_bytes(4, "big"))
    out = []
    for i in range(rel_sector * 16, (rel_sector + sectors) * 16):
        h = pre.copy()
        h.update(i.to_bytes(8, "little"))
        out.append(h.digest())
    return b"".join(out)


def snapshot(disk, max_mib):
    guid, e = scratch_of(disk)
    sectors = min(e["end"] - e["start"] + 1, max_mib * MIB // SECTOR) & ~1
    if sectors <= 0:
        raise ValueError("empty write region")
    return dict(total_lba=disk.total, disk_guid=guid, start=e["start"], end=e["end"], sectors=sectors,
                outside_sha256=outside_sha(disk, e["start"], sectors))


def check(disk, snap, seed, expect_sha=None, sectors=None):
    """Return (list of failures, sha of what was read, sha of the expected pattern)."""
    bad = []
    if disk.total != snap["total_lba"]:
        return ["disk size differs from the snapshot"], "", ""
    try:
        guid, e = scratch_of(disk)
        if (guid, e["start"], e["end"]) != (snap["disk_guid"], snap["start"], snap["end"]):
            bad.append("the partition table differs from the snapshot")
    except ValueError as err:
        bad.append("partition table no longer valid: %s" % err)
    start, n = snap["start"], snap["sectors"]
    if sectors is not None and sectors != n:
        bad.append("the screen says %d sectors, the snapshot %d" % (sectors, n))
    got, want = hashlib.sha256(), hashlib.sha256()
    wrong, first = 0, None
    for lba, d in disk.chunks(start, start + n):
        p = pattern(seed, lba - start, len(d) // SECTOR)
        got.update(d)
        want.update(p)
        if d != p:
            for i in range(len(d)):
                if d[i] != p[i]:
                    wrong += 1
                    if first is None:
                        first = (lba + i // SECTOR, i % SECTOR)
    if wrong:
        half = "clean" if first[0] - start < n // 2 else "dirty"
        bad.append("%d bytes differ from the pattern, first at lba %d byte %d (variant %s)" % (wrong, first[0], first[1], half))
    if expect_sha and expect_sha.lower() != want.hexdigest():
        bad.append("the screen's expected sha256 is not the one of this seed and length")
    if outside_sha(disk, start, n) != snap["outside_sha256"]:
        bad.append("bytes outside the written region changed")
    return bad, got.hexdigest(), want.hexdigest()


def selftest_core(before, after):
    """Used by the core's host test: BEFORE is the untouched image, AFTER the one the C core wrote."""
    import shutil
    snap = snapshot(Disk(before, False), 1024)
    bad, got, want = check(Disk(after, False), snap, DEFAULT_SEED)
    if bad or got != want:
        print("FAIL C core image: %s" % bad)
        return 1
    print("ok   the C core's image verifies against the Python pattern")
    for label, lba in (("inside the region", snap["start"] + 5), ("outside the region", snap["start"] - 1)):
        doctored = after + ".bad"
        shutil.copyfile(after, doctored)
        with open(doctored, "r+b") as f:
            f.seek(lba * SECTOR + 3)
            c = f.read(1)[0]
            f.seek(lba * SECTOR + 3)
            f.write(bytes([c ^ 1]))
        bad, _, _ = check(Disk(doctored, False), snap, DEFAULT_SEED)
        os.remove(doctored)
        if not bad:
            print("FAIL a flipped byte %s was not caught" % label)
            return 1
        print("ok   a flipped byte %s is caught: %s" % (label, bad[0]))
    return 0


def main(argv):
    p = argparse.ArgumentParser(description="Verify the G5a write test (read-only).")
    sub = p.add_subparsers(dest="cmd", required=True)
    s = sub.add_parser("snapshot")
    s.add_argument("image")
    s.add_argument("--out", required=True)
    s.add_argument("--max-mib", type=int, default=1024)
    c = sub.add_parser("check")
    c.add_argument("image")
    c.add_argument("--snapshot", required=True)
    c.add_argument("--seed", type=lambda v: int(v, 0), default=DEFAULT_SEED)
    c.add_argument("--expect-sha")
    c.add_argument("--sectors", type=int)
    for q in (s, c):
        q.add_argument("--device-read-only", action="store_true", help="allow a /dev node, opened O_RDONLY")
    t = sub.add_parser("selftest-core")
    t.add_argument("before")
    t.add_argument("after")
    a = p.parse_args(argv)
    if a.cmd == "selftest-core":
        return selftest_core(a.before, a.after)
    disk = Disk(a.image, a.device_read_only)
    if a.cmd == "snapshot":
        snap = snapshot(disk, a.max_mib)
        if os.path.realpath(a.out).startswith("/dev/"):
            raise ValueError("refusing a /dev path")
        with open(a.out, "x") as f:
            json.dump(snap, f, indent=1)
        print("snapshot: scratch lba %d..%d, region %d sectors (%d bytes), outside sha256 %s" %
              (snap["start"], snap["end"], snap["sectors"], snap["sectors"] * SECTOR, snap["outside_sha256"]))
        return 0
    with open(a.snapshot) as f:
        snap = json.load(f)
    bad, got, want = check(disk, snap, a.seed, a.expect_sha, a.sectors)
    print("length %d bytes, seed 0x%08x" % (snap["sectors"] * SECTOR, a.seed))
    print("expected sha256 %s" % want)
    print("read     sha256 %s" % got)
    for b in bad:
        print("MISMATCH: %s" % b)
    print("FAIL" if bad else "PASS: region equals the pattern, everything outside it is unchanged")
    return 1 if bad else 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError, KeyError) as err:
        print("verify-write-test: %s" % err, file=sys.stderr)
        sys.exit(1)
