#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host tests of the make-image.sh refusals and of the blank GPT. No QEMU, no device."""
import argparse
import importlib.util
import os
import subprocess
import tempfile
import time
import unittest
from unittest import mock

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("usbimage", os.path.join(HERE, "usbimage.py"))
usbimage = importlib.util.module_from_spec(spec)
spec.loader.exec_module(usbimage)


def run(*args):
    return subprocess.run(["bash", os.path.join(HERE, "make-image.sh")] + list(args), capture_output=True, text=True)


class Refusals(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        self.iso = os.path.join(self.d, "fake.iso")
        with open(self.iso, "wb") as f:
            f.write(b"not the ISO")
        self.out = os.path.join(self.d, "out.img")

    def refused(self, r, text):
        self.assertEqual(r.returncode, 1, r.stderr)
        self.assertIn(text, r.stderr)

    def test_wrong_hash(self):
        self.refused(run("--iso", self.iso, "--out", self.out), "SHA-256 mismatch")
        self.assertFalse(os.path.exists(self.out))

    def test_existing_output(self):
        with open(self.out, "wb") as f:
            f.write(b"keep")
        self.refused(run("--iso", self.iso, "--out", self.out), "output exists")
        with open(self.out, "rb") as f:
            self.assertEqual(f.read(), b"keep")

    def test_dev_path(self):
        self.refused(run("--iso", self.iso, "--out", "/dev/watari-nothing"), "/dev")

    def test_link_to_dev(self):
        os.symlink("/dev/watari-nothing", self.out)
        self.refused(run("--iso", self.iso, "--out", self.out), "/dev")


    def test_comma(self):
        self.refused(run("--iso", self.iso, "--out", self.out + ",snapshot=off"), "comma")
        for op in (lambda: usbimage.boot(argparse.Namespace(image=self.out + ",x", case="c")),
                   lambda: usbimage.boot(argparse.Namespace(image=self.out, case="a,b")),
                   lambda: usbimage.build(argparse.Namespace(out=self.out + ",x", iso=self.iso))):
            with mock.patch.object(usbimage, "link_data") as link, self.assertRaisesRegex(SystemExit, "comma"):
                op()
            link.assert_not_called()


class FakeQemu:
    """Stands for usbimage.Qemu: no process is started."""
    mode = "exit"

    def __init__(self, args, log, sock):
        self.cmd, self.guest_off = ["fake"], self.mode == "guest-off"
        self.p = mock.Mock(pid=0, returncode=0)
        if self.mode == "crash":
            self.p.returncode = -9
        self.p.poll = mock.Mock(side_effect=KeyboardInterrupt) if self.mode == "ctrl-c" else mock.Mock(return_value=0)

    def poll_events(self):
        return []

    def stop(self):
        pass


class NoQemu(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.mkdtemp()
        for name, new in (("Qemu", FakeQemu), ("link_data", lambda: None), ("DATA", self.d),
                          ("base_args", lambda work, mem: []), ("spacefree", lambda p: p)):
            m = mock.patch.object(usbimage, name, new)
            m.start()
            self.addCleanup(m.stop)

    def boot(self, mode):
        FakeQemu.mode = mode
        a = argparse.Namespace(image=os.path.join(self.d, "i.img"), case=mode, input=False, dev="storage",
                               uas_data=False, minutes=1, every=30, mem="6G")
        self.rc = None
        with mock.patch.object(usbimage.subprocess, "run"):
            try:
                self.rc = usbimage.boot(a)
            except KeyboardInterrupt:
                pass
        runs = os.path.join(self.d, "run-u30")
        name = [n for n in os.listdir(runs) if n.startswith(mode + "-")][0]
        with open(os.path.join(runs, name, "meta.txt")) as f:
            return [x for x in f.read().splitlines() if x.startswith("result=")][0]

    def test_results(self):
        self.assertEqual(self.boot("guest-off"), "result=guest powered off")
        self.assertIn("result=aborted", self.boot("exit"))
        self.assertIn("result=aborted", self.boot("crash"))
        self.assertEqual(self.boot("ctrl-c"), "result=aborted")

    def test_exit_status(self):
        self.boot("guest-off")
        self.assertEqual(self.rc, 0)
        for mode in ("exit", "crash"):
            time.sleep(1.1)  # run folders are named by the second
            self.boot(mode)
            self.assertEqual(self.rc, 1, mode)
        with mock.patch.object(usbimage, "boot", return_value=1), mock.patch.object(usbimage.signal, "signal"), \
                self.assertRaises(SystemExit) as e:
            usbimage.main(["boot", "x.img", "--case", "c"])
        self.assertEqual(e.exception.code, 1)

    def test_not_approved_image_gets_no_manifest(self):
        FakeQemu.mode = "exit"
        out = os.path.join(self.d, "o.img")

        def bad_blank(path, size_mib):
            with open(path, "xb") as f:
                f.truncate(1024 * 1024)
            return "0"

        a = argparse.Namespace(out=out, iso="x.iso", iso_sha256="0", minutes=1, bench_flow=False, size_gib=14, compact=True, mem="4G")
        ok = {"watari-apply-ok.txt": b"index=2"}
        with mock.patch.object(usbimage, "make_blank", bad_blank), \
                mock.patch.object(usbimage, "esp_read", lambda image, names: ok), \
                mock.patch.object(usbimage.subprocess, "run"), \
                mock.patch.object(usbimage.shutil, "disk_usage", return_value=mock.Mock(free=1 << 50)), \
                self.assertRaisesRegex(SystemExit, "not approved"):
            usbimage.build(a)
        self.assertFalse(os.path.exists(out + ".manifest.txt"))


class Small(unittest.TestCase):
    def test_14_gib_disk(self):
        p = os.path.join(tempfile.mkdtemp(), "s.img")
        usbimage.make_blank(p, 14 * 1024)
        self.assertEqual(os.path.getsize(p), 14 << 30)
        self.assertEqual(usbimage.wtag.classify(p), (usbimage.wtag.APPROVED, "ok"))

    def test_too_small_is_usage_error(self):
        with mock.patch("sys.stderr"), self.assertRaises(SystemExit) as e:
            usbimage.main(["build", "--iso", "i", "--iso-sha256", "0", "--out", "o", "--size-gib", "8"])
        self.assertEqual(e.exception.code, 2)


class Blank(unittest.TestCase):
    def test_gpt(self):
        p = os.path.join(tempfile.mkdtemp(), "b.img")
        guid = usbimage.make_blank(p, 1024)
        self.assertEqual(usbimage.wtag.classify(p), (usbimage.wtag.APPROVED, "ok"))
        with open(p, "rb") as f:
            _, ents = usbimage.wtag.read_gpt(f, os.path.getsize(p) // 512)
        self.assertEqual([e["name"] for e in ents], ["EFI", "MSR", "Windows", "WATARI-TAG"])
        self.assertEqual(guid, usbimage.make_blank(p + "2", 1024))
        with self.assertRaises(FileExistsError):
            usbimage.make_blank(p, 1024)
        with self.assertRaises(ValueError):
            usbimage.make_blank("/dev/watari-nothing", 1024)


if __name__ == "__main__":
    unittest.main()
