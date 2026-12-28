# SPDX-License-Identifier: MIT
"""Tests for write-image.py, fixture files in a temp dir only. Run: python3 -I tools/usb-install/test_write_image.py
Nothing here touches /dev, diskutil, dd, hdiutil or asr; diskutil is replaced by injected fake plists."""
import hashlib
import importlib.util
import io
import os
import plistlib
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fn):
    s = importlib.util.spec_from_file_location(name, os.path.join(HERE, fn))
    m = importlib.util.module_from_spec(s)
    s.loader.exec_module(m)
    return m


wi = load("wi", "write-image.py")
mk = load("mk", "make-scratch-image.py")
wtag = wi.wtag
_real_tty = wi.stdin_is_tty
MIB = 1 << 20
APFS = "7C3457EF-0000-11AA-AA11-00306543ECAC"
LINUX = "0FC63DAF-8483-4772-9E47-F8F8E0A6E2DB"


def rd(p):
    with open(p, "rb") as f:
        return f.read()


def sha(p):
    return hashlib.sha256(rd(p)).hexdigest()


class Base(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.addCleanup(self.d.cleanup)
        self.img = self.path("image.img")
        mk.build(self.img, 16, 4, 0x57415241)
        # the tool must never reach diskutil in these tests
        def boom(*a, **k):
            raise AssertionError("diskutil called")
        self._old = wi.diskutil_plist
        wi.diskutil_plist = boom
        wi.stdin_is_tty = lambda: True
        self.addCleanup(lambda: setattr(wi, "stdin_is_tty", _real_tty))
        self.addCleanup(lambda: setattr(wi, "diskutil_plist", self._old))

    def path(self, n):
        return os.path.join(self.d.name, n)

    def blank(self, mib=32, name="blank.img"):
        p = self.path(name)
        with open(p, "wb") as f:
            f.truncate(mib * MIB)
        return p

    def with_bytes(self, mib, patches, name):
        p = self.blank(mib, name)
        with open(p, "r+b") as f:
            for off, b in patches:
                f.seek(off)
                f.write(b)
        return p

    def ntfs(self):
        return self.with_bytes(32, [(3, b"NTFS    "), (510, b"\x55\xaa"), (5 * MIB, b"x")], "ntfs.img")

    def exfat(self):
        return self.with_bytes(32, [(3, b"EXFAT   "), (510, b"\x55\xaa")], "exfat.img")

    def linux(self):
        # a GPT disk (valid) holding a Linux filesystem partition: foreign type
        p = self.path("linux.img")
        mk.build(p, 32, 4, 7)
        return self.retype(p, LINUX, "linux.img")

    def retype(self, src, type_text, name):
        """copy of a scratch image with the first partition's type GUID replaced, GPT CRCs fixed (both copies)"""
        b = bytearray(rd(src))
        total = len(b) // 512
        import zlib
        for base_lba, hdr_lba in ((2, 1), (total - 33, total - 1)):
            off = base_lba * 512
            b[off:off + 16] = wtag.guid_raw(type_text)
            ents = bytes(b[off:off + 128 * 128])
            h = bytearray(b[hdr_lba * 512:hdr_lba * 512 + 92])
            struct.pack_into("<I", h, 88, zlib.crc32(ents))
            h[16:20] = b"\0\0\0\0"
            struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)))
            b[hdr_lba * 512:hdr_lba * 512 + 92] = h
        p = self.path(name)
        with open(p, "wb") as f:
            f.write(b)
        return p

    def apfs(self):
        p = self.path("apfs_src.img")
        mk.build(p, 32, 4, 9)
        return self.retype(p, APFS, "apfs.img")

    def apfs_tagged(self):
        # first partition APFS, tag partition still valid
        return self.apfs()

    def tagged(self, mib=32):
        p = self.path("tagged.img")
        mk.build(p, mib, 4, 11)
        return p

    def run_tool(self, args, typed=None):
        out = io.StringIO()
        code = wi.run(args, input_fn=(lambda _p: typed), out=out)
        return code, out.getvalue()


class Refusals(Base):
    def assert_refused(self, target, rule):
        before = sha(target)
        code, out = self.run_tool([self.img, target, "--write"], typed="anything")
        self.assertEqual(code, 1, out)
        self.assertIn("[%s]" % rule, out)
        self.assertEqual(before, sha(target), "a refused target must stay byte-identical")

    def test_untagged_ntfs(self):
        self.assert_refused(self.ntfs(), "non-blank-unreadable")
        self.assertIn("NTFS", self.run_tool([self.img, self.ntfs()])[1])

    def test_exfat(self):
        self.assert_refused(self.exfat(), "non-blank-unreadable")
        self.assertIn("exFAT", self.run_tool([self.img, self.exfat()])[1])

    def test_linux(self):
        self.assert_refused(self.linux(), "foreign")

    def test_apfs(self):
        self.assert_refused(self.apfs(), "apple")

    def test_apple_with_valid_tag_still_refused(self):
        # the retyped image keeps a valid tag partition: Apple wins
        t = self.apfs_tagged()
        self.assertEqual(wtag.classify(t)[0], wtag.FOREIGN)
        self.assert_refused(t, "apple")

    def test_untagged_gpt_with_allowed_types(self):
        # tag partition retyped to basic data: GPT fine, allowed types, but no tag
        p = self.path("nt.img")
        mk.build(p, 32, 4, 5)
        b = bytearray(rd(p))
        # entry 1 (the tag) -> basic data, fix CRCs
        import zlib
        total = len(b) // 512
        for base_lba, hdr_lba in ((2, 1), (total - 33, total - 1)):
            off = base_lba * 512 + 128
            b[off:off + 16] = wtag.guid_raw(wtag.TYPE_BASIC)
            ents = bytes(b[base_lba * 512:base_lba * 512 + 128 * 128])
            h = bytearray(b[hdr_lba * 512:hdr_lba * 512 + 92])
            struct.pack_into("<I", h, 88, zlib.crc32(ents))
            h[16:20] = b"\0\0\0\0"
            struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)))
            b[hdr_lba * 512:hdr_lba * 512 + 92] = h
        q = self.path("nt2.img")
        with open(q, "wb") as f:
            f.write(b)
        self.assertEqual(wtag.classify(q)[0], wtag.UNTAGGED)
        self.assert_refused(q, "untagged")

    def test_wrong_tag_disk_guid(self):
        t = self.tagged()
        b = bytearray(rd(t))
        with open(t, "rb") as g:
            mk_t = wtag.read_gpt(g, len(b) // 512)[1]
        tag = [e for e in mk_t if e["type"] == wtag.TYPE_TAG][0]
        b[tag["start"] * 512 + 20] ^= 1
        with open(t, "wb") as f:
            f.write(b)
        self.assert_refused(t, "untagged")

    def test_blank_with_data_in_the_middle_is_blank(self):
        # the weak test: accepted, and the plan says so (dry run)
        p = self.with_bytes(32, [(10 * MIB, b"secret")], "mid.img")
        code, out = self.run_tool([self.img, p])
        self.assertEqual(code, 0)
        self.assertIn("blank", out)

    def test_data_in_first_or_last_mib_is_not_blank(self):
        self.assert_refused(self.with_bytes(32, [(100, b"z")], "f.img"), "non-blank-unreadable")
        self.assert_refused(self.with_bytes(32, [(32 * MIB - 5, b"z")], "l.img"), "non-blank-unreadable")

    def test_target_smaller_than_image(self):
        self.assert_refused(self.blank(8, "small.img"), "too-small")

    def test_image_must_be_approved(self):
        bad = self.blank(16, "bad.img")
        code, out = self.run_tool([bad, self.blank()])
        self.assertEqual(code, 1)
        self.assertIn("[image-not-approved]", out)

    def test_missing_files_and_dev_image(self):
        self.assertEqual(self.run_tool([self.img, self.path("nope")])[0], 1)
        code, out = self.run_tool(["/dev/null", self.blank()])
        self.assertEqual(code, 1)
        self.assertIn("[image-is-device]", out)

    def test_usage_error_exit_2(self):
        import contextlib
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(wi.run([], out=io.StringIO()), 2)
            self.assertEqual(wi.run([self.img, "t", "--bogus"], out=io.StringIO()), 2)

    def test_no_override_flag_exists(self):
        import contextlib
        a = self.apfs()
        for flag in ("--force", "--yes", "--allow-apple", "--override"):
            with contextlib.redirect_stderr(io.StringIO()):
                self.assertEqual(wi.run([self.img, a, flag], out=io.StringIO()), 2)


class Accepted(Base):
    def test_blank_dry_run_default_writes_nothing(self):
        t = self.blank()
        before = sha(t)
        calls = []
        old = wi.perform_write
        wi.perform_write = lambda *a, **k: calls.append(1) or (_ for _ in ()).throw(AssertionError("write in dry run"))
        self.addCleanup(lambda: setattr(wi, "perform_write", old))
        code, out = self.run_tool([self.img, t])
        self.assertEqual((code, calls), (0, []))
        self.assertIn("DRY RUN", out)
        self.assertEqual(before, sha(t))

    def test_write_flag_without_confirmation_writes_nothing(self):
        t = self.blank()
        before = sha(t)
        for typed in ("", "yes", "y", "WRITE", "%d wrongmodel" % (32 * MIB)):
            code, out = self.run_tool([self.img, t, "--write"], typed=typed)
            self.assertEqual(code, 1)
            self.assertIn("[confirmation]", out)
        self.assertEqual(before, sha(t))

    def test_confirmation_without_write_flag_is_ignored(self):
        t = self.blank()
        before = sha(t)
        code, out = self.run_tool([self.img, t], typed="%d file" % (32 * MIB))
        self.assertEqual(code, 0)
        self.assertEqual(before, sha(t))

    def test_blank_confirmation_text_has_the_warning(self):
        code, out = self.run_tool([self.img, self.blank(), "--write"], typed="no")
        self.assertIn("no partition table found; only the first and last MiB were checked; "
                      "any data further on may be recoverable and will be destroyed", out)
        self.assertIn("type exactly: %d file" % (32 * MIB), out)

    def test_tagged_confirmation_text_has_no_blank_warning(self):
        code, out = self.run_tool([self.img, self.tagged(), "--write"], typed="no")
        self.assertNotIn("only the first and last MiB", out)
        self.assertIn("valid Watari tag", out)

    def test_real_write_on_blank_larger_file(self):
        t = self.blank()
        code, out = self.run_tool([self.img, t, "--write"], typed="%d file" % (32 * MIB))
        self.assertEqual(code, 0, out)
        self.assertEqual(wtag.classify(t), (wtag.APPROVED, "ok"))
        self.assertEqual(len(rd(t)), 32 * MIB)
        # the data partition (pattern) is byte-identical to the image's
        a, b = rd(self.img), rd(t)
        self.assertEqual(a[2048 * 512:4 * MIB + 2048 * 512], b[2048 * 512:4 * MIB + 2048 * 512])

    def test_real_write_on_equal_size_tagged_is_identical_to_image(self):
        t = self.tagged(16)
        # same size, different seed -> tagged target with another disk GUID
        code, out = self.run_tool([self.img, t, "--write"], typed="%d file" % (16 * MIB))
        self.assertEqual(code, 0, out)
        self.assertEqual(sha(t), sha(self.img))

    def test_hash_verification_detects_a_bad_write(self):
        t = self.blank()
        plan = wi.build_plan(self.img, 32 * MIB)
        with open(t, "r+b") as f:
            wi.perform_write(self.img, plan, wi.GuardedWriter(f, wi.allow_list(plan), 32 * MIB))
        with open(t, "rb") as f:
            self.assertTrue(wi.verify_write(self.img, plan, f))
        with open(t, "r+b") as f:
            f.seek(3 * MIB)
            f.write(b"\xff")
        with open(t, "rb") as f:
            self.assertFalse(wi.verify_write(self.img, plan, f))

    def test_allow_list_blocks_outside_writes(self):
        t = self.blank()
        plan = wi.build_plan(self.img, 32 * MIB)
        with open(t, "r+b") as f:
            w = wi.GuardedWriter(f, wi.allow_list(plan), 32 * MIB)
            with self.assertRaises(wi.Refused):
                w.write_at(20 * MIB, b"x")          # inside the disk, inside the gap of the old backup copy
            with self.assertRaises(wi.Refused):
                w.write_at(32 * MIB - 100, b"x" * 200)
            self.assertEqual(w.log, [])
        # every logged write of a real run lies in the allow-list
        with open(t, "r+b") as f:
            w = wi.GuardedWriter(f, wi.allow_list(plan), 32 * MIB)
            wi.perform_write(self.img, plan, w)
        al = wi.allow_list(plan)
        for off, n in w.log:
            self.assertTrue(any(a <= off and off + n <= b for a, b in al))


class Hardening(Base):
    def test_toctou_file_content_changes(self):
        t = self.blank()
        orig = wi.classify_target
        n = []
        def flip(facts):
            n.append(1)
            if len(n) == 2:
                raise wi.Refused("untagged", "changed")
            return orig(facts)
        wi.classify_target = flip
        self.addCleanup(lambda: setattr(wi, "classify_target", orig))
        before = sha(t)
        code, out = self.run_tool([self.img, t, "--write"], typed="%d file" % (32 * MIB))
        self.assertEqual(code, 1)
        self.assertEqual(before, sha(t))

    def test_toctou_verdict_changes(self):
        t = self.blank()
        orig = wi.classify_target
        n = []
        def flip(facts):
            n.append(1)
            return ("tagged", "x") if len(n) == 2 else orig(facts)
        wi.classify_target = flip
        self.addCleanup(lambda: setattr(wi, "classify_target", orig))
        code, out = self.run_tool([self.img, t, "--write"], typed="%d file" % (32 * MIB))
        self.assertEqual(code, 1)
        self.assertIn("[target-changed]", out)

    def test_symlink_target_not_written(self):
        t = self.blank()
        link = self.path("link.img")
        os.symlink(t, link)
        before = sha(t)
        code, out = self.run_tool([self.img, link, "--write"], typed="%d file" % (32 * MIB))
        self.assertEqual(code, 1)
        self.assertEqual(before, sha(t))

    def test_open_for_write_checks_type(self):
        with self.assertRaises(wi.Refused):
            wi.open_for_write(dict(kind="device", write_path=self.blank()))     # regular file is not a char device
        with wi.open_for_write(dict(kind="file", write_path=self.blank(name="b2.img"))):
            pass

    def test_abbreviated_flag_is_usage_error(self):
        import contextlib
        with contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(wi.run([self.img, self.blank(), "--wri"], out=io.StringIO()), 2)

    def test_no_tty_refuses_write_but_not_dry_run(self):
        wi.stdin_is_tty = lambda: False
        t = self.blank()
        before = sha(t)
        code, out = self.run_tool([self.img, t, "--write"], typed="%d file" % (32 * MIB))
        self.assertEqual((code, before == sha(t)), (1, True))
        self.assertIn("[not-a-tty]", out)
        self.assertEqual(self.run_tool([self.img, t])[0], 0)

    def test_writer_refuses_past_target_end(self):
        t = self.blank(1, "one.img")
        with open(t, "r+b") as f:
            w = wi.GuardedWriter(f, [(0, 10 * MIB)], 1 * MIB)
            with self.assertRaises(wi.Refused):
                w.write_at(MIB - 1, b"xx")
            self.assertEqual(w.log, [])

    def test_primary_header_written_last(self):
        plan = wi.build_plan(self.img, 32 * MIB)
        self.assertEqual(plan[-1][0], 512)
        t = self.blank()
        with open(t, "r+b") as f:
            w = wi.GuardedWriter(f, wi.allow_list(plan), 32 * MIB)
            wi.perform_write(self.img, plan, w)
        self.assertEqual(w.log[-1][0], 512)

    def test_fsync_error_propagates(self):
        class F:
            def flush(self): pass
            def fileno(self): return 99999
        w = wi.GuardedWriter(F(), [], 1)
        with self.assertRaises(OSError):
            wi.perform_write(self.img, [], w)
        # and through run(): exit 1, not a traceback
        t = self.blank()
        old = wi.perform_write
        def bad(*a, **k): raise OSError("fsync boom")
        wi.perform_write = bad
        self.addCleanup(lambda: setattr(wi, "perform_write", old))
        self.assertEqual(self.run_tool([self.img, t, "--write"], typed="%d file" % (32 * MIB))[0], 1)


class FakeDiskutil(Base):
    """The device code path, fed by fake diskutil plists. The target 'device' is mapped to a fixture file."""
    def setUp(self):
        Base.setUp(self)
        self.t = self.blank()
        self.info = dict(WholeDisk=True, Internal=False, BusProtocol="USB", TotalSize=32 * MIB,
                         MediaName="Fake Stick", DeviceBlockSize=512, VirtualOrPhysical="Physical")
        self.root = dict(DeviceIdentifier="disk3s1s1", ParentWholeDisk="disk3")
        self.listing = dict(AllDisksAndPartitions=[dict(DeviceIdentifier="disk9", Partitions=[])])
        self.ext = dict(WholeDisks=["disk9"])
        self.calls = []

        def fake(args):
            self.calls.append(list(args))
            if args[:2] == ["info", "-plist"]:
                return self.root if args[2] == "/" else self.info
            if args[:2] == ["list", "-plist"]:
                return self.ext if args[2:] == ["external", "physical"] else self.listing
            raise AssertionError("unexpected diskutil call %r" % args)
        wi.diskutil_plist = fake
        self._open = wi.open_target
        wi.open_target = lambda path, mode: open(self.t, mode)     # never opens a real /dev path
        self._ofw = wi.open_for_write
        wi.open_for_write = lambda facts: open(self.t, "r+b")
        def restore():
            wi.open_target = self._open
            wi.open_for_write = self._ofw
        self.addCleanup(restore)

    def go(self, *extra):
        return self.run_tool([self.img, "/dev/rdisk9"] + list(extra), typed="%d Fake Stick" % (32 * MIB))

    def test_good_device_dry_run(self):
        code, out = self.go()
        self.assertEqual(code, 0, out)
        self.assertIn("DRY RUN", out)

    def test_good_device_write_goes_to_rdisk_path(self):
        code, out = self.go("--write")
        self.assertEqual(code, 0, out)
        self.assertEqual(wtag.classify(self.t)[0], wtag.APPROVED)

    def refused(self, rule):
        before = sha(self.t)
        code, out = self.go("--write")
        self.assertEqual(code, 1, out)
        self.assertIn("[%s]" % rule, out)
        self.assertEqual(before, sha(self.t))

    def test_internal(self):
        self.info["Internal"] = True
        self.refused("internal")

    def test_internal_key_missing_fails_closed(self):
        del self.info["Internal"]
        self.refused("internal")

    def test_not_usb(self):
        self.info["BusProtocol"] = "PCI-Express"
        self.refused("not-usb")

    def test_boot_disk(self):
        self.root = dict(DeviceIdentifier="disk9s1", ParentWholeDisk="disk9")
        self.refused("boot-disk")

    def test_synthesized(self):
        self.info["VirtualOrPhysical"] = "Virtual"
        self.refused("synthesized")
        self.info["VirtualOrPhysical"] = "Physical"
        self.info["APFSContainerReference"] = "disk9"
        self.refused("synthesized")

    def test_mounted(self):
        self.listing = dict(AllDisksAndPartitions=[dict(DeviceIdentifier="disk9",
                            Partitions=[dict(DeviceIdentifier="disk9s1", MountPoint="/Volumes/X")])])
        self.refused("mounted")

    def test_two_external_disks(self):
        self.ext = dict(WholeDisks=["disk9", "disk10"])
        self.refused("several-external")

    def test_partition_not_whole_disk(self):
        self.info["WholeDisk"] = False
        self.refused("not-whole-disk")

    def test_block_size_not_512(self):
        self.info["DeviceBlockSize"] = 4096
        self.refused("block-size")
        del self.info["DeviceBlockSize"]
        self.refused("block-size")

    def test_toctou_device_changes_between_calls(self):
        n = []
        base = wi.diskutil_plist
        def flip(args):
            r = base(args)
            if args[:2] == ["info", "-plist"] and args[2] != "/":
                n.append(1)
                if len(n) > 1:                       # second look: another stick with the same id
                    r = dict(r, MediaName="Other Stick")
            return r
        wi.diskutil_plist = flip
        before = sha(self.t)
        code, out = self.go("--write")
        self.assertEqual(code, 1, out)
        self.assertIn("[target-changed]", out)
        self.assertEqual(before, sha(self.t))

    def test_bad_device_paths(self):
        for bad in ("/dev/null", "/dev/disk9s1", "/dev/../dev/tty", "/dev/disk"):
            code, out = self.run_tool([self.img, bad])
            self.assertEqual(code, 1, bad)

    def test_never_calls_anything_but_info_and_list(self):
        self.go()
        for c in self.calls:
            self.assertIn(c[0], ("info", "list"))


@unittest.skipUnless(sys.platform == "darwin", "needs hdiutil and a raw macOS disk")
class RawScratchDevice(Base):
    """The real write path on a raw character device: a scratch disk image, never a physical disk.
    Regular files hid two faults on 2026-12-28: F_FULLFSYNC gives ENOTTY, a second open() gives EBUSY."""
    def setUp(self):
        super().setUp()
        t = self.blank()
        out = subprocess.check_output(["hdiutil", "attach", "-nomount", "-plist", "-imagekey",
                                       "diskimage-class=CRawDiskImage", t])
        self.ident = plistlib.loads(out)["system-entities"][0]["dev-entry"].split("/")[-1]
        self.addCleanup(lambda: subprocess.run(["hdiutil", "detach", "-force", self.ident], check=True,
                                               stdout=subprocess.DEVNULL))
        raw = "/dev/r" + self.ident
        old = wi.target_facts
        wi.target_facts = lambda path: dict(kind="device", ident=self.ident, size=32 * MIB, model="Scratch",
                                            read_path=raw, write_path=raw)
        self.addCleanup(lambda: setattr(wi, "target_facts", old))

    def go(self):
        return self.run_tool([self.img, "/dev/" + self.ident, "--write"], typed="%d Scratch" % (32 * MIB))

    def test_write_flush_and_read_back(self):
        code, out = self.go()
        self.assertEqual(code, 0, out)
        self.assertIn("done: written, read back, hashes equal", out)

    def test_corruption_after_the_write_is_caught(self):
        old = wi.perform_write
        def corrupt(image, plan, writer):
            old(image, plan, writer)
            os.pwrite(writer.f.fileno(), b"\xff" * 512, 3 * MIB)
        wi.perform_write = corrupt
        self.addCleanup(lambda: setattr(wi, "perform_write", old))
        code, out = self.go()
        self.assertEqual(code, 1, out)
        self.assertIn("[verify]", out)


if __name__ == "__main__":
    unittest.main()
