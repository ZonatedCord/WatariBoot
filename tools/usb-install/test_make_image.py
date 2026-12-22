#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host tests of the make-image.sh refusals and of the blank GPT. No QEMU, no device."""
import importlib.util
import os
import subprocess
import tempfile
import unittest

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
