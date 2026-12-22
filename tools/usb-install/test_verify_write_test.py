#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of verify-write-test.py (U-38). Regular files in a temp folder only; never a device."""
import contextlib
import importlib.util
import io
import os
import shutil
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name, path):
    spec = importlib.util.spec_from_file_location(name, path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


v = _load("vwt", os.path.join(HERE, "verify-write-test.py"))
msi = _load("msi", os.path.join(HERE, "make-scratch-image.py"))
FAILS = []


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond:
        FAILS.append(what)


def run(*argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(out):
        try:
            rc = v.main(list(argv))
        except (OSError, ValueError) as e:
            rc = 1
            print(e)
        except SystemExit as e:
            rc = e.code
    return rc, out.getvalue()


def flip(path, off):
    with open(path, "r+b") as f:
        f.seek(off)
        c = f.read(1)[0]
        f.seek(off)
        f.write(bytes([c ^ 0x40]))


def core(before, after, seed):
    """BEFORE is the untouched image, AFTER the one the C core wrote (its Makefile): verify it, and two doctored copies."""
    snap = v.snapshot(v.Disk(before, False), 1024)
    bad, got, want = v.check(v.Disk(after, False), snap, seed)
    check(not bad and got == want, "the C core's image verifies against the Python pattern %s" % bad)
    with tempfile.TemporaryDirectory() as d:
        for label, lba in (("inside the region", snap["start"] + 5), ("outside the region", snap["start"] - 1)):
            doctored = os.path.join(d, "bad.img")
            shutil.copyfile(after, doctored)
            flip(doctored, lba * 512 + 3)
            check(bool(v.check(v.Disk(doctored, False), snap, seed)[0]), "a flipped byte %s is caught" % label)
    return 1 if FAILS else 0


if __name__ == "__main__" and sys.argv[1:2] == ["--core"]:
    sys.exit(core(sys.argv[2], sys.argv[3], 0x57415257))

SEED = "0x57415257"

with tempfile.TemporaryDirectory() as t:
    img, snap = os.path.join(t, "d.img"), os.path.join(t, "s.json")
    msi.build(img, 16, 4, msi.DEFAULT_SEED)
    rc, out = run("snapshot", img, "--out", snap, "--max-mib", "2")
    check(rc == 0 and "4096 sectors" in out, "snapshot: region limited by --max-mib")
    start = v.snapshot(v.Disk(img, False), 2)["start"]
    rc, out = run("check", img, "--snapshot", snap, "--seed", SEED)
    check(rc == 1 and "differ from the pattern" in out, "unwritten disk: FAIL")
    with open(img, "r+b") as f:
        f.seek(start * 512)
        f.write(v.pattern(int(SEED, 0), 0, 4096))
    rc, out = run("check", img, "--snapshot", snap, "--seed", SEED, "--sectors", "4096")
    check(rc == 0 and "PASS" in out, "written disk: PASS")
    want = [l.split()[-1] for l in out.splitlines() if l.startswith("expected")][0]
    check(run("check", img, "--snapshot", snap, "--seed", SEED, "--expect-sha", want)[0] == 0, "--expect-sha right: PASS")
    check(run("check", img, "--snapshot", snap, "--seed", SEED, "--expect-sha", "0" * 64)[0] == 1, "--expect-sha wrong: FAIL")
    check(run("check", img, "--snapshot", snap, "--seed", SEED, "--sectors", "2")[0] == 1, "--sectors wrong: FAIL")
    check(run("check", img, "--snapshot", snap, "--seed", "0x1")[0] == 1, "wrong seed: FAIL")
    for label, off, word in (("in the clean half", start * 512 + 1, "variant clean"),
                             ("in the dirty half", (start + 4095) * 512 + 511, "variant dirty"),
                             ("in the scratch tail past the region", (start + 4096) * 512, "outside"),
                             ("in the data partition", 2048 * 512 + 9, "outside"),
                             ("in the last sector", 16 * 1024 * 1024 - 1, "outside")):
        bad = os.path.join(t, "bad.img")
        shutil.copyfile(img, bad)
        flip(bad, off)
        rc, out = run("check", bad, "--snapshot", snap, "--seed", SEED)
        check(rc == 1 and word in out, "a flipped byte %s is caught" % label)
    rc, out = run("check", "/dev/disk-does-not-exist", "--snapshot", snap, "--seed", SEED)
    check(rc == 1 and "refusing a /dev path" in out, "/dev path refused (nothing opened)")
    rc, out = run("snapshot", "/dev/rdisk-does-not-exist", "--out", os.path.join(t, "x"))
    check(rc == 1 and "refusing a /dev path" in out, "/dev path refused for snapshot")
    check(run("snapshot", img, "--out", snap)[0] == 1, "existing snapshot is not overwritten")
    check(run("check", img, "--snapshot", snap)[0] == 2, "check without --seed: usage error")
    again = os.path.join(t, "again.json")
    run("snapshot", img, "--out", again, "--max-mib", "2")
    rc, out = run("check", img, "--snapshot", again, "--seed", SEED)
    check(rc == 1 and "nothing was written" in out, "pattern already on the disk before the snapshot and nothing written: FAIL")
    check(v.pattern(int(SEED, 0), 0, 2)[512:] == v.pattern(int(SEED, 0), 1, 1), "pattern is position dependent")

print("%d failed" % len(FAILS) if FAILS else "all verify-write-test tests passed")
sys.exit(1 if FAILS else 0)
