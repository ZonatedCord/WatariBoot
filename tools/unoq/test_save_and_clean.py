#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of save_and_clean.py on temporary folders: python3 tools/unoq/test_save_and_clean.py"""
import contextlib
import glob
import io
import os
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import save_and_clean as sc

other = lambda a, b: False


class T(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root, self.stick = (os.path.join(self.tmp.name, n) for n in ("WatariBoot-host", "stick"))
        for d in ("work/photos", "work/empty", "venv/bin"):
            os.makedirs(os.path.join(self.root, d))
        os.makedirs(self.stick)
        self.put("work/photos/log 1.txt", b"x" * 3000000)
        self.put("venv/bin/python", b"v")
        os.link(self.p("work/photos/log 1.txt"), self.p("work/hard"))
        os.symlink("photos", self.p("work/link"))

    def tearDown(self):
        self.tmp.cleanup()

    def p(self, rel):
        return os.path.join(self.root, rel)

    def put(self, rel, data):
        with open(self.p(rel), "wb") as f:
            f.write(data)

    def run_(self, fn, *a, **k):
        with contextlib.redirect_stdout(io.StringIO()):
            return fn(*a, **k)

    def saved(self):
        self.assertEqual(self.run_(sc.save, self.root, self.stick, same=other), 0)
        return glob.glob(self.stick + "/*.tar")[0]

    def refuse(self, tar, **k):
        k.setdefault("same", other)
        k.setdefault("ask", lambda _: "CANCELLA")
        self.assertEqual(self.run_(sc.delete, self.root, tar, **k), 1)
        self.assertTrue(os.path.exists(self.p("work/photos/log 1.txt")))

    def test_round_trip(self):
        tar = self.saved()
        self.assertFalse(any(k.startswith("venv") for k in sc.archived(tar)))
        self.assertEqual(self.run_(sc.delete, self.root, tar, ask=lambda _: "CANCELLA", same=other), 0)
        self.assertFalse(os.path.exists(self.root))
        self.assertTrue(os.path.exists(tar))

    def test_word_needed(self):
        self.refuse(self.saved(), ask=lambda _: "si")

    def test_new_file_since_save(self):
        tar = self.saved()
        self.put("work/new.txt", b"n")
        self.refuse(tar)

    def test_changed_file_since_save(self):
        tar = self.saved()
        self.put("work/photos/log 1.txt", b"y" * 3000000)
        self.refuse(tar)

    def test_damaged_archive(self):
        tar = self.saved()
        with open(tar, "r+b") as f:
            f.seek(1500000)
            f.write(b"DAMAGE")
        self.refuse(tar)

    def test_same_disk_refused(self):
        self.assertEqual(self.run_(sc.save, self.root, self.stick), 1)
        self.refuse(self.saved(), same=sc.same_disk)

    def test_link_as_root_refused(self):
        tar = self.saved()
        link = os.path.join(self.tmp.name, "link")
        os.symlink(self.root, link)
        self.assertEqual(self.run_(sc.delete, link, tar, ask=lambda _: "CANCELLA", same=other), 1)
        self.assertTrue(os.path.exists(self.root))


if __name__ == "__main__":
    unittest.main()
