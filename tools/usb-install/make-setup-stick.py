#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the Windows Setup stick IMAGE FILE of the combined USB + keyboard run (docs/adr/draft-usb-keyboard-combined-run.md).

  make-setup-stick.py --source $WATARI_DATA/setup-media-<tag>/winram-spihid.img --driver-pkg <dir with WatariSpiHid.inf, .sys, .cat>
                      --out $WATARI_DATA/usb-stick-<tag>/watari-setup.img

The driver package is taken from --driver-pkg, NOT from the source image (whose watari-drivers/WatariSpiHid is left out).

Layout: GPT the disk guard approves (wtag.py): a 1 MiB pattern partition at LBA 2048 (every byte 0x55: the block the coherency probe
of the G3 ladder firmware reads, WatariUsbRoReadDxe.c PATTERN_LBA; type MSR, so Windows gives it no letter and no write test can take
it for its scratch range), one basic-data FAT32 partition "WATARISETUP" with the files of the source image
(tools/spi-kbd/make-setup-media.sh: boot.wim, the testsigning BCD, the answer file, the driver package), then the 1 MiB Watari tag.
One stick serves both: the ladder run first, then the combined run.
Added on the volume: watari-check/check.bin (seeded bytes, SHA-256 recorded), watari-check/sha256chk.exe (ours, built here from
sha256chk.c with clang/lld: Windows PE has no certutil and no findstr) and two scripts of ours: the answer file still runs
watari-drivers/load.cmd, which loads the keyboard driver and opens a window with the disk and volume list, the SHA-256 of check.bin
read by Windows against the expected value, and the keyboard device report. Nothing there writes to any disk (diskpart: list only).

The image is smaller than the stick on purpose (less to write): write-image.py moves the backup GPT to the stick's end. This tool
writes REGULAR FILES only; hdiutil attaches them as disk images and every destructive call first checks that the device is that image.
The image holds Microsoft files: it must live under $WATARI_DATA, never in the repository. macOS built-ins and the Homebrew llvm of the project.
"""
import argparse
import hashlib
import importlib.util
import os
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
import xml.etree.ElementTree
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))


def _load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


wtag = _load("wtag")
scratch = _load("make-scratch-image")
SECTOR, MIB = 512, 1024 * 1024
SEED = 0x57415354                      # disk and partition GUIDs, and the check file
STICK_BYTES = 7860125696               # the target stick
FAT_LABEL = "WATARISETUP"
CHECK_DIR = "watari-check"
TYPE_MSR = "E3C9E316-0B5C-4DB8-817D-F92DF00215AE"
PATTERN_LBA = 2048                     # WatariUsbRoReadDxe.c
DRIVER_DIR = "watari-drivers/WatariSpiHid"
CHECK_MIB = 64
FAT_FILE_MAX = 2 ** 32 - 1


def layout(size_mib):
    """(pattern), (FAT), (tag) start and end in sectors: the pattern at 1 MiB, FAT from 2 MiB, the tag, 1 MiB free for the backup GPT."""
    total = size_mib * MIB // SECTOR
    tag = (total - 2 * 2048, total - 2048 - 1)
    return (PATTERN_LBA, PATTERN_LBA + 2047), (PATTERN_LBA + 2048, tag[0] - 1), tag


def make_gpt(path, size_mib, seed=SEED):
    """A new sparse file with the three partitions (the FAT one still unformatted). Returns the disk GUID text."""
    if os.path.abspath(path).startswith("/dev/") or os.path.realpath(path).startswith("/dev/"):
        raise ValueError("refusing a /dev path")
    total = size_mib * MIB // SECTOR
    pat, fat, tag = layout(size_mib)
    disk = scratch.derived_guid(seed, "disk")
    ents = bytearray(wtag.ENTRY_SIZE * wtag.ENTRY_COUNT)
    for i, (ty, lab, (s, e), name) in enumerate(((TYPE_MSR, "pattern", pat, "WATARI-PATTERN"), (wtag.TYPE_BASIC, "setup", fat, "WATARI-SETUP"),
                                             (wtag.TYPE_TAG, "tag", tag, "WATARI-TAG"))):
        ents[i * 128:(i + 1) * 128] = scratch.entry(ty, scratch.derived_guid(seed, lab), s, e, name)
    ecrc = zlib.crc32(bytes(ents))
    mbr = bytearray(SECTOR)
    mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack("<II", 1, min(total - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    with open(path, "xb") as f:
        f.truncate(total * SECTOR)
        f.write(mbr)
        f.write(scratch.header(1, total - 1, 34, total - 34, disk, 2, ecrc))
        f.write(ents)
        f.seek(pat[0] * SECTOR)
        f.write(b"\x55" * ((pat[1] - pat[0] + 1) * SECTOR))
        f.seek(tag[0] * SECTOR)
        f.write(wtag.tag_sector(wtag.guid_text(disk)))
        f.seek((total - 33) * SECTOR)
        f.write(ents)
        f.write(scratch.header(total - 1, 1, 34, total - 34, disk, total - 33, ecrc))
    return wtag.guid_text(disk)


def check_bytes(mib=CHECK_MIB):
    return scratch.pattern_stream(SEED, mib * MIB, first_block_55=False)


def crlf(lines):
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


LLVM = "/opt/homebrew/opt/llvm/bin/"
LLD_LINK = "/opt/homebrew/bin/lld-link"


def build_checker(workdir):
    """sha256chk.exe for Windows ARM64, in workdir. Returns its path."""
    obj, lib, exe = (os.path.join(workdir, "sha256chk" + x) for x in (".obj", ".lib", ".exe"))
    run([LLVM + "clang", "-target", "aarch64-pc-windows-msvc", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
         "-mno-stack-arg-probe", "-O1", "-Wall", "-Wextra", "-Werror", "-c", os.path.join(HERE, "sha256chk.c"), "-o", obj])
    run([LLVM + "llvm-dlltool", "-m", "arm64", "-d", os.path.join(HERE, "sha256chk.def"), "-l", lib])
    run([LLD_LINK if os.path.exists(LLD_LINK) else LLVM + "lld-link", "/subsystem:console", "/entry:mainCRTStartup", "/nodefaultlib",
         "/Brepro", "/out:" + exe, obj, lib])
    return exe


# Setup must never partition or install by itself from this stick.
FORBIDDEN_UNATTEND = ("diskconfiguration", "imageinstall", "willwipedisk")


def check_answer_file(data):
    """Refuse an answer file that can partition, wipe or install: any element of these names, any namespace or letter case."""
    try:
        root = xml.etree.ElementTree.fromstring(data)
    except xml.etree.ElementTree.ParseError as e:
        raise ValueError("the answer file is not readable XML: %s" % e)
    for el in root.iter():
        name = el.tag.rsplit("}", 1)[-1] if isinstance(el.tag, str) else ""
        if name.lower() in FORBIDDEN_UNATTEND:
            raise ValueError("the answer file contains %s: Setup could partition or install by itself" % name)


def load_cmd():
    """Run by the answer file of the source image (windowsPE pass): driver, then the check window."""
    return crlf([
        "@echo off",
        "rem SPDX-License-Identifier: MIT",
        "title Watari keyboard driver",
        "echo WATARI: loading WatariSpiHid",
        'drvload "%~dp0WatariSpiHid\\WatariSpiHid.inf"',
        "set WATARI_DRVLOAD=%errorlevel%",
        "echo WATARI: drvload exit %WATARI_DRVLOAD%",
        "ping -n 5 127.0.0.1 >nul",
        "rem Windows PE does not install the virtual HID device by itself (F-61)",
        'drvload "%~dp0WatariSpiHid\\WatariVhfChild.inf"',
        "echo WATARI: virtual keyboard driver exit %errorlevel%",
        "ping -n 5 127.0.0.1 >nul",
        "rem /wait: Setup opens its own window only afterwards. Side by side, Setup's window took the keys from behind (F-61)",
        'start "Watari: checks, then type here" /wait cmd /c "%~dp0checks.cmd"',
    ])


def checks_cmd(sha):
    """The check window. Writes only to %TEMP% (X:, in RAM); diskpart only lists."""
    return crlf([
        "@echo off",
        "rem SPDX-License-Identifier: MIT",
        "setlocal EnableDelayedExpansion",
        "mode con cols=100 lines=40",
        "echo ==== WATARI USB CHECK (read only) ====",
        '>"%TEMP%\\wlist.txt" echo list disk',
        '>>"%TEMP%\\wlist.txt" echo list volume',
        'diskpart /s "%TEMP%\\wlist.txt"',
        "set WRESULT=FAIL",
        "echo expected " + sha,
        '"%~d0\\' + CHECK_DIR + '\\sha256chk.exe" "%~d0\\' + CHECK_DIR + '\\check.bin" ' + sha + " && set WRESULT=PASS",
        "echo ==== WATARI KEYBOARD DEVICE ====",
        "echo WATARI: drvload exit %WATARI_DRVLOAD%",
        "pnputil /enum-devices /deviceid ACPI\\WBHI0001",
        "rem the details stay for a photo, then an empty page: the prompt must never end below the screen (F-61)",
        "ping -n 11 127.0.0.1 >nul",
        "cls",
        "mode con cols=100 lines=30",
        "pnputil /enum-devices /class Keyboard",
        "echo WATARI USB READ: %WRESULT% (check.bin on %~d0 against its SHA-256)",
        "echo.",
        "echo  ############################################",
        "echo  ##   SCRIVI QUI: watari boot, poi Invio   ##",
        "echo  ############################################",
        "echo WATARI type here",
        "echo  Se scrivi e non compare niente: fai una foto e spegni. L'installazione non si apre.",
        "set WATARI_TYPED=",
        ":ask",
        "set /p WATARI_TYPED=^> ",
        "if not defined WATARI_TYPED goto ask",
        "cls",
        "echo WATARI USB READ: %WRESULT%",
        "echo WATARI KEYBOARD: you typed:",
        "set WATARI_TYPED",
        "pnputil /enum-devices /class Mouse",
        "echo.",
        "echo  Fai una foto. Muovi il dito sul trackpad: la freccia si muove?",
        "echo  Poi scrivi  setup  e premi Invio: si apre l'installazione di Windows.",
        ":wait",
        "set WATARI_GO=",
        "set /p WATARI_GO=^> ",
        "rem !..!: a typed quote or & must not be read as a command",
        'if /i not "!WATARI_GO!"=="setup" goto wait',
    ])


def run(cmd):
    return subprocess.run(cmd, check=True, capture_output=True).stdout


def images_attached():
    """{image path: whole-disk device} of hdiutil."""
    out = {}
    for img in plistlib.loads(run(["hdiutil", "info", "-plist"])).get("images", []):
        devs = sorted((e["dev-entry"] for e in img.get("system-entities", [])), key=len)
        if devs:
            out[os.path.realpath(img.get("image-path", ""))] = devs[0]
    return out


class Attached:
    """Attach a raw image file (never a device) and detach it on exit. .part is partition number `index`."""
    def __init__(self, path, readonly, index=1):
        self.path, self.readonly, self.index = os.path.realpath(path), readonly, index

    def __enter__(self):
        if not os.path.isfile(self.path):
            raise ValueError("not a regular file: " + self.path)
        if self.path in images_attached():
            raise ValueError("already attached, detach it first: " + self.path)
        run(["hdiutil", "attach", "-imagekey", "diskimage-class=CRawDiskImage", "-nobrowse", "-nomount"] +
            (["-readonly"] if self.readonly else []) + [self.path])
        self.dev = images_attached().get(self.path)
        if not self.dev or "Disk Image" not in run(["diskutil", "info", self.dev]).decode():
            if self.dev:
                subprocess.run(["hdiutil", "detach", self.dev, "-force"], capture_output=True)
            raise ValueError("cannot identify the attached image of " + self.path)
        self.part = self.dev + "s%d" % self.index
        return self

    def check(self):
        if images_attached().get(self.path) != self.dev:
            raise ValueError("%s is no longer the image %s: refusing" % (self.dev, self.path))

    def __exit__(self, *exc):
        subprocess.run(["diskutil", "unmount", self.part], capture_output=True)
        r = subprocess.run(["hdiutil", "detach", self.dev], capture_output=True)
        if r.returncode:
            subprocess.run(["hdiutil", "detach", self.dev, "-force"], capture_output=True)


def mount(att, where, readonly):
    att.check()
    os.makedirs(where, exist_ok=True)
    run(["diskutil", "mount"] + (["readOnly"] if readonly else []) + ["-mountPoint", where, att.part])


def walk(root):
    """{relative path: size} of the files of a mounted volume, macOS housekeeping left out."""
    out = {}
    for d, dirs, files in os.walk(root):
        dirs[:] = [x for x in dirs if x not in (".fseventsd", ".Spotlight-V100", ".Trashes")]
        for n in files:
            if n != ".DS_Store" and not n.startswith("._"):
                p = os.path.join(d, n)
                out[os.path.relpath(p, root)] = os.path.getsize(p)
    return out


def file_sha(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(MIB), b""):
            h.update(chunk)
    return h.hexdigest()


def driver_files(pkg):
    """{name: path} of a driver package directory (flat; an .inf, a .sys and a .cat of WatariSpiHid)."""
    if not os.path.isdir(pkg):
        raise ValueError("no such driver package directory: " + pkg)
    files = {n: os.path.join(pkg, n) for n in sorted(os.listdir(pkg)) if not n.startswith(".") and os.path.isfile(os.path.join(pkg, n))}
    missing = [n for n in ("WatariSpiHid.inf", "WatariSpiHid.sys", "WatariSpiHid.cat", "WatariVhfChild.inf") if n.lower() not in {f.lower() for f in files}]
    if missing:
        raise ValueError("the driver package %s lacks %s" % (pkg, ", ".join(missing)))
    return files


def build(source, out, size_mib, data_root, driver_pkg):
    for p in (source, out):
        if os.path.realpath(p).startswith("/dev/") or p.startswith("/dev/"):
            raise ValueError("refusing a /dev path: " + p)
    if not os.path.isfile(source):
        raise ValueError("no such source image: " + source)
    root = os.path.realpath(data_root)
    if not os.path.realpath(out).startswith(root + os.sep):
        raise ValueError("--out must be under WATARI_DATA (%s): the image holds Microsoft files" % root)
    for p in (out, out + ".sha256", out + ".manifest.txt"):
        if os.path.lexists(p):
            raise ValueError("exists, not overwriting: " + p)
    if size_mib * MIB > STICK_BYTES:
        raise ValueError("the image would not fit the %d-byte stick" % STICK_BYTES)
    drivers = driver_files(driver_pkg)
    os.makedirs(os.path.dirname(os.path.abspath(out)), exist_ok=True)
    data = check_bytes()
    sha = hashlib.sha256(data).hexdigest()
    guid = make_gpt(out, size_mib)
    tmp = tempfile.mkdtemp(prefix="watari-stick.")
    with open(build_checker(tmp), "rb") as f:
        checker = f.read()
    src_mnt, dst_mnt = os.path.join(tmp, "src"), os.path.join(tmp, "dst")
    try:
        with Attached(source, True) as src, Attached(out, False, 2) as dst:
            dst.check()
            run(["newfs_msdos", "-F", "32", "-v", FAT_LABEL, dst.part.replace("/dev/", "/dev/r")])
            mount(src, src_mnt, True)
            mount(dst, dst_mnt, False)
            files = walk(src_mnt)
            for need in ("sources/boot.wim", "efi/boot/bootaa64.efi", "autounattend.xml", "watari-drivers/load.cmd"):
                if need.lower() not in {f.lower() for f in files}:
                    raise ValueError("the source image lacks " + need)
            for rel in files:
                if rel.lower() in ("autounattend.xml", "unattend.xml"):
                    with open(os.path.join(src_mnt, rel), "rb") as f:
                        check_answer_file(f.read())
            big = [f for f, n in files.items() if n > FAT_FILE_MAX]
            if big:
                raise ValueError("files over the FAT32 limit: " + ", ".join(big))
            files = {f: n for f, n in files.items() if not f.lower().startswith(DRIVER_DIR.lower() + "/")}
            for rel in sorted(files):
                os.makedirs(os.path.dirname(os.path.join(dst_mnt, rel)), exist_ok=True)
                shutil.copyfile(os.path.join(src_mnt, rel), os.path.join(dst_mnt, rel))
            os.makedirs(os.path.join(dst_mnt, CHECK_DIR))
            os.makedirs(os.path.join(dst_mnt, DRIVER_DIR), exist_ok=True)
            for n, src_path in drivers.items():
                shutil.copyfile(src_path, os.path.join(dst_mnt, DRIVER_DIR, n))
            for rel, content in ((CHECK_DIR + "/check.bin", data), (CHECK_DIR + "/sha256chk.exe", checker),
                                 ("watari-drivers/load.cmd", load_cmd()),
                                 ("watari-drivers/checks.cmd", checks_cmd(sha))):
                with open(os.path.join(dst_mnt, rel), "wb") as f:
                    f.write(content)
            for junk in (".fseventsd", ".Spotlight-V100", ".Trashes"):
                shutil.rmtree(os.path.join(dst_mnt, junk), ignore_errors=True)
            for d, _, names in os.walk(dst_mnt):
                for n in names:
                    if n.startswith("._") or n == ".DS_Store":
                        os.unlink(os.path.join(d, n))
            run(["sync"])
        # read back from a fresh read-only attach: every copied file equal to the source, the check file equal to its hash
        with Attached(source, True) as src, Attached(out, True, 2) as dst:
            mount(src, src_mnt, True)
            mount(dst, dst_mnt, True)
            listing = walk(dst_mnt)
            for rel in walk(src_mnt):
                if rel.lower().startswith(DRIVER_DIR.lower() + "/"):
                    continue
                if rel != "watari-drivers/load.cmd" and file_sha(os.path.join(src_mnt, rel)) != file_sha(os.path.join(dst_mnt, rel)):
                    raise ValueError("copy differs from the source: " + rel)
            for n, src_path in drivers.items():
                if file_sha(src_path) != file_sha(os.path.join(dst_mnt, DRIVER_DIR, n)):
                    raise ValueError("driver file differs: " + n)
            if file_sha(os.path.join(dst_mnt, CHECK_DIR, "check.bin")) != sha:
                raise ValueError("check.bin differs")
    finally:
        shutil.rmtree(tmp, ignore_errors=True) if not os.path.ismount(src_mnt) and not os.path.ismount(dst_mnt) else None
    with open(out, "rb") as f:
        f.seek(PATTERN_LBA * SECTOR)
        if f.read(4096) != b"\x55" * 4096:
            raise ValueError("the pattern at lba %d was overwritten" % PATTERN_LBA)
    verdict, why = wtag.classify(out)
    if verdict != wtag.APPROVED:
        raise ValueError("the disk guard rules refuse the image: %s (%s)" % (verdict, why))
    image_sha = file_sha(out)
    with open(out + ".sha256", "x") as f:
        f.write("%s  %s\n" % (image_sha, os.path.basename(out)))
    with open(out + ".manifest.txt", "x") as f:
        f.write("checker_sha256=%s\n" % hashlib.sha256(checker).hexdigest())
        f.write("source=%s\nsource_sha256=%s\nsize=%d\nsha256=%s\ndisk_guid=%s\ncheck_file=%s/check.bin\ncheck_bytes=%d\ncheck_sha256=%s\n"
                % (source, file_sha(source), size_mib * MIB, image_sha, guid, CHECK_DIR, len(data), sha))
        for n, src_path in drivers.items():
            f.write("driver_sha256=%s %s\n" % (file_sha(src_path), n))
        for rel in sorted(listing):
            f.write("%12d  %s\n" % (listing[rel], rel))
    return image_sha, sha


def main(argv):
    p = argparse.ArgumentParser(description="Make the Windows Setup stick image file of the combined USB + keyboard run.")
    p.add_argument("--source", required=True, help="setup image of make-setup-media.sh (only read)")
    p.add_argument("--driver-pkg", required=True, help="driver package directory")
    p.add_argument("--out", required=True, help="new image file under WATARI_DATA")
    p.add_argument("--size-mib", type=int, default=1024)
    a = p.parse_args(argv)
    data_root = os.environ.get("WATARI_DATA")
    if not data_root:
        raise ValueError("WATARI_DATA is not set: source tools/env.sh")
    image_sha, sha = build(a.source, a.out, a.size_mib, data_root, a.driver_pkg)
    print("wrote %s (%d MiB)\nsha256 %s\ncheck.bin sha256 %s" % (a.out, a.size_mib, image_sha, sha))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main(sys.argv[1:]))
    except (OSError, ValueError, subprocess.CalledProcessError) as e:
        print("make-setup-stick: %s" % (e.stderr.decode() if isinstance(e, subprocess.CalledProcessError) and e.stderr else e), file=sys.stderr)
        sys.exit(1)
