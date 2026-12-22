# SPDX-License-Identifier: MIT
"""Build the disk images of test_guard.c as regular files in the directory given as argument. Nothing but regular files is touched."""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
CC = os.path.normpath(os.path.join(HERE, "../../../Library/WatariDiskClassifyLib/tests/crosscheck.py"))
spec = importlib.util.spec_from_file_location("crosscheck", CC)
cc = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cc)
S = 512


def main(out):
    os.makedirs(out, exist_ok=True)
    good = os.path.join(out, "good.img")
    cc.mk.build(good, 5, 1, 0x57415241)
    cc.mk.build(os.path.join(out, "good2.img"), 5, 1, 0x57415242)   # same size, other disk GUID
    cc.mk.build(os.path.join(out, "bigger.img"), 6, 1, 0x57415241)  # other size
    base = open(good, "rb").read()
    total = len(base) // S
    _, ents = cc.wtag.read_gpt(open(good, "rb"), total)
    tag_off = [e for e in ents if e["type"] == cc.wtag.TYPE_TAG][0]["start"] * S
    want = {"apfs+tag": "apfs.img", "untagged ntfs": "untagged.img", "copies differ": "damaged_backup.img"}
    for name, b in cc.mutations(base, tag_off, total):
        if name in want:
            open(os.path.join(out, want[name]), "wb").write(b)
    bad = bytearray(base)
    bad[S + 20] ^= 1   # primary header CRC damaged
    open(os.path.join(out, "damaged_primary.img"), "wb").write(bad)
    print("fixtures in", out)


if __name__ == "__main__":
    main(sys.argv[1])
