# SPDX-License-Identifier: MIT
"""write-image.py: write a prepared Watari install image onto one approved USB disk (task U-37).

Design: docs/design/watari-usb/G5-ARCHITECTURE.md 4.3 and 4.4 [verified: that document].
  usage: write-image.py IMAGE TARGET [--write]
  - DRY RUN IS THE DEFAULT: without --write the tool only reads the target and prints the plan.
  - A real write needs BOTH --write AND the typed confirmation (size and model typed back).
  - Accepted target: blank (first and last MiB all zero) or carrying a valid Watari tag (wtag.py: DiskApproved).
  - Refused, no override: any other non-blank disk (NTFS, exFAT, Linux, APFS, ...), any Apple partition even with a
    valid tag (Q5-2 pending: default refuse), an internal / boot / synthesized / mounted disk, more than one external
    disk, a disk smaller than the image.
  - Exit codes: 0 done (also a dry run that passed), 1 refused or failed, 2 usage.
The image must itself classify as DiskApproved. If the target is larger than the image, the backup GPT is moved to the
last LBA of the target (the classifier requires it there) [hypothesis: 4.3 does not say; chosen so a stick larger than
the image still classifies as approved].
A target is a path. In tests it is a regular file. A real /dev/(r)diskN path goes through the diskutil code path
(`diskutil_plist`, replaceable in tests); this file is never to be run against a device by an agent.
Standard library only.
"""
import argparse
import fcntl
import hashlib
import importlib.util
import os
import plistlib
import re
import stat
import struct
import subprocess
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location("wtag", os.path.join(HERE, "wtag.py"))
wtag = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(wtag)

SECTOR = 512
MIB = 1 << 20
CHUNK = MIB

# Exit codes (4.4)
EXIT_OK, EXIT_REFUSED, EXIT_USAGE = 0, 1, 2

# Apple GPT types [hypothesis: written from memory, the same list the U-32 note calls "Apple types"]
APPLE_TYPES = {
    "7C3457EF-0000-11AA-AA11-00306543ECAC": "APFS",
    "48465300-0000-11AA-AA11-00306543ECAC": "HFS+",
    "53746F72-6167-11AA-AA11-00306543ECAC": "Core Storage",
    "52637672-7900-11AA-AA11-00306543ECAC": "Apple boot",
}
APPLE_POLICY = "refuse"      # Q5-2 unanswered: default refuse, no flag overrides it

BLANK_WARNING = ("no partition table found; only the first and last MiB were checked; "
                 "any data further on may be recoverable and will be destroyed")

DKIOCSYNCHRONIZECACHE = 0x20006416   # _IO('d', 22) [verified: macOS SDK sys/disk.h]

DEV_RE = re.compile(r"^/dev/r?disk(\d+)$")


class Refused(Exception):
    """A refusal rule fired (exit 1). `rule` is a short stable name used by the tests."""
    def __init__(self, rule, msg):
        Exception.__init__(self, msg)
        self.rule = rule


# ---------------------------------------------------------------- diskutil (replaceable in tests)

def diskutil_plist(args):
    """Run `diskutil <args> -plist ...` and return the parsed plist. Real devices only; tests replace this."""
    out = subprocess.run(["diskutil"] + list(args), check=True, capture_output=True).stdout
    return plistlib.loads(out)


def is_device_path(path):
    return os.path.realpath(path).startswith("/dev/") or path.startswith("/dev/")


def device_facts(path):
    """Facts of a real device from `diskutil info -plist` [hypothesis: key names from memory of diskutil output,
    to be checked on the real Mac in U-43]. Raises Refused for every rule of 4.3 that concerns the device."""
    m = DEV_RE.match(path)
    if not m:
        raise Refused("bad-device-path", "device path must be /dev/diskN or /dev/rdiskN, got %s" % path)
    ident = "disk" + m.group(1)
    info = diskutil_plist(["info", "-plist", ident])
    if not info.get("WholeDisk", False):
        raise Refused("not-whole-disk", "%s is a partition, not a whole disk" % ident)
    if info.get("Internal", True):                       # missing key counts as internal: fail closed
        raise Refused("internal", "%s is internal or not reported external" % ident)
    if info.get("VirtualOrPhysical") == "Virtual" or "APFSContainerReference" in info or info.get("APFSPhysicalStores"):
        raise Refused("synthesized", "%s is a synthesized (APFS) disk" % ident)
    if str(info.get("BusProtocol", "")).upper() != "USB":
        raise Refused("not-usb", "%s is not on the USB bus (%s)" % (ident, info.get("BusProtocol")))
    boot = diskutil_plist(["info", "-plist", "/"])
    if boot.get("ParentWholeDisk") == ident or boot.get("DeviceIdentifier") == ident:
        raise Refused("boot-disk", "%s holds the running system" % ident)
    if info.get("DeviceBlockSize") != SECTOR:             # missing counts as wrong: fail closed
        raise Refused("block-size", "%s logical block size is %r, only 512 is supported"
                      % (ident, info.get("DeviceBlockSize")))
    size = int(info.get("TotalSize", info.get("Size", 0)))
    if size <= 0:
        raise Refused("no-size", "%s reports no size" % ident)
    listing = diskutil_plist(["list", "-plist", ident])
    for d in listing.get("AllDisksAndPartitions", []):
        for part in [d] + list(d.get("Partitions", [])):
            if part.get("MountPoint"):
                raise Refused("mounted", "%s has a mounted volume (%s); unmounting is a manual step "
                              "(procedure U-43), this tool never unmounts" % (ident, part["MountPoint"]))
    ext = diskutil_plist(["list", "-plist", "external", "physical"]).get("WholeDisks", [])
    if len(ext) != 1 or ext[0] != ident:
        raise Refused("several-external", "exactly one external disk must be attached (found: %s)" % ", ".join(ext))
    return dict(kind="device", ident=ident, size=size, model=str(info.get("MediaName", "unknown")).strip(),
                read_path="/dev/r" + ident, write_path="/dev/r" + ident)


def file_facts(path):
    if not os.path.isfile(path):
        raise Refused("not-a-file", "%s is not a regular file or a /dev/diskN path" % path)
    return dict(kind="file", ident=os.path.basename(path), size=os.path.getsize(path), model="file",
                read_path=path, write_path=path)


def target_facts(path):
    return device_facts(path) if is_device_path(path) else file_facts(path)


# ---------------------------------------------------------------- classification

def open_target(path, mode):
    """The only place a target is opened. Tests may replace it."""
    return open(path, mode)


def stdin_is_tty():
    """Replaceable in tests: a real write needs an interactive terminal."""
    return sys.stdin.isatty()


def open_for_write(facts):
    """The only place a target is opened for writing: O_NOFOLLOW, exclusive lock where the OS has O_EXLOCK,
    then fstat must say character device (device target) or regular file (file target)."""
    flags = os.O_RDWR | os.O_NOFOLLOW | getattr(os, "O_EXLOCK", 0)
    fd = os.open(facts["write_path"], flags)
    try:
        mode = os.fstat(fd).st_mode
        want = stat.S_ISCHR if facts["kind"] == "device" else stat.S_ISREG
        if not want(mode):
            raise Refused("bad-file-type", "%s is not a %s" % (facts["write_path"],
                          "character device" if facts["kind"] == "device" else "regular file"))
        return os.fdopen(fd, "r+b")
    except BaseException:
        os.close(fd)
        raise


def _sniff(first_sector):
    if first_sector[3:11] == b"NTFS    ":
        return "NTFS volume"
    if first_sector[3:11] == b"EXFAT   ":
        return "exFAT volume"
    if first_sector[3:11].startswith(b"MSDOS") or first_sector[82:87] == b"FAT32":
        return "FAT volume"
    return None


def classify_target(facts):
    """Return ('blank'|'tagged', note). Raise Refused otherwise."""
    size = facts["size"]
    with open_target(facts["read_path"], "rb") as f:
        head = f.read(min(MIB, size))
        f.seek(max(0, size - MIB))
        tail = f.read(min(MIB, size))
        if not any(head) and not any(tail):
            return "blank", BLANK_WARNING
        # non-blank from here on: only a valid tag can save it
        what = _sniff(head[:SECTOR]) or "unrecognised content"
        verdict, reason = wtag.classify_fileobj(f, size)
        try:
            _hdr, ents = wtag.read_gpt(f, size // SECTOR)
        except (ValueError, OSError):
            ents = []
        for e in ents:
            if e["type"] in APPLE_TYPES:
                raise Refused("apple", "Apple partition (%s) on the target: refused (Q5-2 pending, policy '%s', "
                              "no override)" % (APPLE_TYPES[e["type"]], APPLE_POLICY))
        if verdict == wtag.APPROVED:
            return "tagged", "valid Watari tag"
        if verdict == wtag.FOREIGN:
            raise Refused("foreign", "non-blank disk with a foreign partition (%s): refused, no override" % reason)
        if verdict == wtag.UNTAGGED:
            raise Refused("untagged", "non-blank disk without a valid Watari tag (%s): refused, no override" % reason)
        raise Refused("non-blank-unreadable", "non-blank disk, no readable GPT (%s; %s): refused, no override"
                      % (what, reason))


# ---------------------------------------------------------------- the image and the write plan

def load_image(path):
    if is_device_path(path):
        raise Refused("image-is-device", "the image must be a regular file")
    if not os.path.isfile(path):
        raise Refused("image-missing", "image %s is not a regular file" % path)
    verdict, reason = wtag.classify(path)
    if verdict != wtag.APPROVED:
        raise Refused("image-not-approved", "the image itself is not a valid tagged Watari image: %s (%s)"
                      % (verdict, reason))
    return os.path.getsize(path)


def _hdr_bytes(my, alt, first, last, guid, ent_lba, ecrc):
    h = bytearray(92)
    h[0:8] = b"EFI PART"
    struct.pack_into("<IIIIQQQQ", h, 8, 0x00010000, 92, 0, 0, my, alt, first, last)
    h[56:72] = guid
    struct.pack_into("<QIII", h, 72, ent_lba, wtag.ENTRY_COUNT, wtag.ENTRY_SIZE, ecrc)
    struct.pack_into("<I", h, 16, zlib.crc32(bytes(h)))
    return bytes(h) + b"\0" * (SECTOR - 92)


def build_plan(image_path, target_size):
    """List of regions: (offset, kind, data_or_range). kind 'bytes' = literal data, 'copy' = (src_off, length)
    copied from the image. Moves the backup GPT to the last LBA of the target (identity if sizes are equal)."""
    img_size = os.path.getsize(image_path)
    if target_size < img_size:
        raise Refused("too-small", "target (%d bytes) is smaller than the image (%d bytes)" % (target_size, img_size))
    if target_size % SECTOR:
        raise Refused("bad-size", "target size is not a multiple of 512")
    t_lba, i_lba = target_size // SECTOR, img_size // SECTOR
    with open(image_path, "rb") as f:
        mbr = bytearray(f.read(SECTOR))
        hdr = f.read(SECTOR)
        ents = f.read(wtag.ENTRY_COUNT * wtag.ENTRY_SIZE)
    first, = struct.unpack_from("<Q", hdr, 40)
    guid = hdr[56:72]
    ecrc, = struct.unpack_from("<I", hdr, 88)
    last = t_lba - 34
    struct.pack_into("<I", mbr, 458, min(t_lba - 1, 0xFFFFFFFF))
    new_hdr = _hdr_bytes(1, t_lba - 1, first, last, guid, 2, ecrc)
    backup = ents + _hdr_bytes(t_lba - 1, 1, first, last, guid, t_lba - 33, ecrc)
    body_start = 34 * SECTOR
    body_end = (i_lba - 33) * SECTOR          # the image's own backup copy is not copied
    # order: everything else first, the primary GPT header (LBA 1) last
    return [(0, "bytes", bytes(mbr)),
            (2 * SECTOR, "bytes", ents),
            (body_start, "copy", (body_start, body_end - body_start)),
            ((t_lba - 33) * SECTOR, "bytes", backup),
            (SECTOR, "bytes", new_hdr)]


def allow_list(plan):
    """The block allow-list: exactly the byte ranges of the plan, nothing else may be written."""
    out = []
    for off, kind, d in plan:
        out.append((off, off + (len(d) if kind == "bytes" else d[1])))
    return out


class GuardedWriter:
    """The single write path. `write_at` refuses any byte outside the allow-list."""
    def __init__(self, fileobj, allowed, size):
        self.f, self.allowed, self.size, self.log = fileobj, list(allowed), size, []

    def write_at(self, off, data):
        end = off + len(data)
        if off < 0 or end > self.size:
            raise Refused("write-past-target", "write [%d,%d) is past the target size %d" % (off, end, self.size))
        if not any(a <= off and end <= b for a, b in self.allowed):
            raise Refused("write-outside-allow-list", "write [%d,%d) is outside the allow-list" % (off, end))
        self.f.seek(off)
        self.f.write(data)
        self.log.append((off, len(data)))


def _chunks(image_path, plan):
    """Yield (offset, data) for the whole plan, CHUNK-sized for copied regions."""
    with open(image_path, "rb") as img:
        for off, kind, d in plan:
            if kind == "bytes":
                yield off, d
            else:
                src, n = d
                img.seek(src)
                done = 0
                while done < n:
                    b = img.read(min(CHUNK, n - done))
                    if not b:
                        raise OSError("short read from the image")
                    yield off + done, b
                    done += len(b)


def flush_media(fd):
    """Flush to the medium; errors propagate (the caller exits 1). A raw macOS disk (character device) answers
    F_FULLFSYNC with ENOTTY [verified: real stick, 2026-12-28], so it gets the disk ioctl instead."""
    if sys.platform == "darwin" and stat.S_ISCHR(os.fstat(fd).st_mode):
        fcntl.ioctl(fd, DKIOCSYNCHRONIZECACHE)
    elif hasattr(fcntl, "F_FULLFSYNC"):
        fcntl.fcntl(fd, fcntl.F_FULLFSYNC)
    else:
        os.fsync(fd)


def perform_write(image_path, plan, writer):
    for off, data in _chunks(image_path, plan):
        writer.write_at(off, data)
    writer.f.flush()
    flush_media(writer.f.fileno())


def _digest_plan(image_path, plan):
    h = hashlib.sha256()
    for off, data in _chunks(image_path, plan):
        h.update(struct.pack("<Q", off))
        h.update(hashlib.sha256(data).digest())
    return h.hexdigest()


def reopen_for_read(f):
    """A second, fresh reader on the already opened target. It shares the descriptor on purpose: the exclusive lock
    makes a second open() of a raw disk fail with EBUSY [verified: scratch disk image, 2026-12-28]."""
    return os.fdopen(os.dup(f.fileno()), "rb")


def verify_write(image_path, plan, f):
    """Read the open target `f` back and compare, region by region, with what was meant to be written."""
    want = _digest_plan(image_path, plan)
    h = hashlib.sha256()
    for off, data in _chunks(image_path, plan):
        f.seek(off)
        got = f.read(len(data))
        h.update(struct.pack("<Q", off))
        h.update(hashlib.sha256(got).digest())
    return want == h.hexdigest()


# ---------------------------------------------------------------- confirmation text

def expected_confirmation(facts):
    """What Marco must type back: size in bytes and model, as shown in the plan."""
    return "%d %s" % (facts["size"], facts["model"])


def confirmation_prompt(facts, kind, note, image_size):
    lines = ["TARGET  %s (%s), %d bytes, model: %s" % (facts["ident"], facts["kind"], facts["size"], facts["model"]),
             "IMAGE   %d bytes" % image_size]
    if kind == "blank":
        lines.append("WARNING: " + note + ".")
    else:
        lines.append("The target carries a valid Watari tag. Its whole contents will be overwritten.")
    lines.append("To really write, type exactly: %s" % expected_confirmation(facts))
    return "\n".join(lines)


# ---------------------------------------------------------------- main

def run(argv, input_fn=input, out=None):
    out = out or sys.stdout

    def say(s):
        print(s, file=out)

    p = argparse.ArgumentParser(prog="write-image.py", allow_abbrev=False, description="Write a Watari install image to one approved disk. "
                                "Dry run unless --write is given AND the confirmation is typed.")
    p.add_argument("image")
    p.add_argument("target", help="target disk path (a regular file in tests)")
    p.add_argument("--write", action="store_true", help="really write (still needs the typed confirmation)")
    try:
        a = p.parse_args(argv)
    except SystemExit as e:
        return EXIT_USAGE if e.code else EXIT_OK
    try:
        img_size = load_image(a.image)
        facts = target_facts(a.target)
        kind, note = classify_target(facts)
        plan = build_plan(a.image, facts["size"])
    except Refused as e:
        say("write-image: REFUSED [%s] %s" % (e.rule, e))
        return EXIT_REFUSED
    except (OSError, ValueError) as e:
        say("write-image: REFUSED [io] %s" % e)
        return EXIT_REFUSED
    say("target accepted: %s (%s)" % (kind, note))
    say("plan: %d regions, %d bytes to write, backup GPT at the last LBA of the target"
        % (len(plan), sum(b - a_ for a_, b in allow_list(plan))))
    if not a.write:
        say("DRY RUN: nothing was written. A real write needs --write and the typed confirmation.")
        return EXIT_OK
    say(confirmation_prompt(facts, kind, note, img_size))
    if not stdin_is_tty():
        say("write-image: REFUSED [not-a-tty] a real write needs an interactive terminal; nothing was written")
        return EXIT_REFUSED
    typed = input_fn("> ")
    if typed.strip() != expected_confirmation(facts):
        say("write-image: REFUSED [confirmation] the typed text does not match; nothing was written")
        return EXIT_REFUSED
    try:
        # TOCTOU: look again right before opening; everything must be identical to what was confirmed
        facts2 = target_facts(a.target)
        kind2, _note2 = classify_target(facts2)
        key = lambda x: (x["kind"], x["ident"], x["size"], x["model"])
        if key(facts2) != key(facts) or kind2 != kind:
            say("write-image: REFUSED [target-changed] the target changed after the confirmation; nothing was written")
            return EXIT_REFUSED
        with open_for_write(facts2) as f:
            perform_write(a.image, plan, GuardedWriter(f, allow_list(plan), facts2["size"]))
            # Verify before closing: closing the written disk lets macOS mount it and add its own files.
            with reopen_for_read(f) as back:
                if not verify_write(a.image, plan, back):
                    say("write-image: FAILED [verify] read-back hashes differ")
                    return EXIT_REFUSED
                verdict, reason = wtag.classify_fileobj(back, facts["size"])
            if verdict != wtag.APPROVED:
                say("write-image: FAILED [verify] target classifies as %s (%s)" % (verdict, reason))
                return EXIT_REFUSED
    except (Refused, OSError) as e:
        say("write-image: FAILED %s" % e)
        return EXIT_REFUSED
    say("done: written, read back, hashes equal, target classifies as DiskApproved")
    return EXIT_OK


if __name__ == "__main__":
    sys.exit(run(sys.argv[1:]))
