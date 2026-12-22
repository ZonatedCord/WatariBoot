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


with tempfile.TemporaryDirectory() as t:
    img, snap = os.path.join(t, "d.img"), os.path.join(t, "s.json")
    msi.build(img, 16, 4, msi.DEFAULT_SEED)
    rc, out = run("snapshot", img, "--out", snap, "--max-mib", "2")
    check(rc == 0 and "4096 sectors" in out, "snapshot: region limited by --max-mib")
    start = v.snapshot(v.Disk(img, False), 2)["start"]
    rc, out = run("check", img, "--snapshot", snap)
    check(rc == 1 and "differ from the pattern" in out, "unwritten disk: FAIL")
    with open(img, "r+b") as f:
        f.seek(start * 512)
        f.write(v.pattern(v.DEFAULT_SEED, 0, 4096))
    rc, out = run("check", img, "--snapshot", snap, "--sectors", "4096")
    check(rc == 0 and "PASS" in out, "written disk: PASS")
    want = [l.split()[-1] for l in out.splitlines() if l.startswith("expected")][0]
    check(run("check", img, "--snapshot", snap, "--expect-sha", want)[0] == 0, "--expect-sha right: PASS")
    check(run("check", img, "--snapshot", snap, "--expect-sha", "0" * 64)[0] == 1, "--expect-sha wrong: FAIL")
    check(run("check", img, "--snapshot", snap, "--sectors", "2")[0] == 1, "--sectors wrong: FAIL")
    check(run("check", img, "--snapshot", snap, "--seed", "0x1")[0] == 1, "wrong seed: FAIL")
    for label, off, word in (("in the clean half", start * 512 + 1, "variant clean"),
                             ("in the dirty half", (start + 4095) * 512 + 511, "variant dirty"),
                             ("in the scratch tail past the region", (start + 4096) * 512, "outside"),
                             ("in the data partition", 2048 * 512 + 9, "outside"),
                             ("in the last sector", 16 * 1024 * 1024 - 1, "outside")):
        bad = os.path.join(t, "bad.img")
        shutil.copyfile(img, bad)
        flip(bad, off)
        rc, out = run("check", bad, "--snapshot", snap)
        check(rc == 1 and word in out, "a flipped byte %s is caught" % label)
    rc, out = run("check", "/dev/disk-does-not-exist", "--snapshot", snap)
    check(rc == 1 and "refusing a /dev path" in out, "/dev path refused (nothing opened)")
    rc, out = run("snapshot", "/dev/rdisk-does-not-exist", "--out", os.path.join(t, "x"))
    check(rc == 1 and "refusing a /dev path" in out, "/dev path refused for snapshot")
    check(run("snapshot", img, "--out", snap)[0] == 1, "existing snapshot is not overwritten")
    check(v.pattern(v.DEFAULT_SEED, 0, 2)[512:] == v.pattern(v.DEFAULT_SEED, 1, 1), "pattern is position dependent")

print("%d failed" % len(FAILS) if FAILS else "all verify-write-test tests passed")
sys.exit(1 if FAILS else 0)
