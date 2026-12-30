#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of make-setup-stick.py: the parts that need no mount (layout against the disk guard rules, write-image.py onto a
stick-sized FILE, the scripts, the refusals). Run: python3 -I tools/usb-install/test_make_setup_stick.py"""
import contextlib
import hashlib
import importlib.util
import io
import os
import struct
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(HERE, name + ".py"))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


ms = load("make-setup-stick")
wi = load("write-image")
FAILED = []


def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        FAILED.append(msg)


def refused(msg, fn):
    try:
        fn()
        check(False, msg)
    except ValueError:
        check(True, msg)


with tempfile.TemporaryDirectory() as tmp:
    img = os.path.join(tmp, "s.img")
    ms.make_gpt(img, 1024)
    check(ms.wtag.classify(img)[0] == ms.wtag.APPROVED, "the layout is approved by the disk guard rules (wtag.py)")
    with open(img, "rb") as f:
        _, ents = ms.wtag.read_gpt(f, os.path.getsize(img) // 512)
    check([e["type"] for e in ents] == [ms.TYPE_MSR, ms.wtag.TYPE_BASIC, ms.wtag.TYPE_TAG], "pattern (MSR), basic data, tag")
    check([e["start"] for e in ents[:2]] == [2048, 4096], "the pattern at LBA 2048, FAT32 after it")
    ladder = open(os.path.join(HERE, "..", "..", "edk2-apple", "WatariM1Pkg", "Drivers", "WatariUsbRoReadDxe", "WatariUsbRoReadDxe.c")).read()
    check("#define PATTERN_LBA       2048u" in ladder and ms.PATTERN_LBA == 2048, "PATTERN_LBA is the one of the ladder reader")
    with open(img, "rb") as f:
        f.seek(2048 * 512)
        check(f.read(4096) == b"\x55" * 4096, "the first 4 KiB there are all 0x55 (the largest block size of the probe)")
    stick = os.path.join(tmp, "stick")
    with open(stick, "wb") as f:
        f.truncate(ms.STICK_BYTES)
    plan = wi.build_plan(img, ms.STICK_BYTES)
    with open(stick, "r+b") as f:
        wi.perform_write(img, plan, wi.GuardedWriter(f, wi.allow_list(plan), ms.STICK_BYTES))
    check(ms.wtag.classify(stick)[0] == ms.wtag.APPROVED, "written to a %d-byte FILE by write-image's plan: approved there" % ms.STICK_BYTES)
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = wi.run([img, stick], out=out)
    check(rc == 0 and "DRY RUN" in out.getvalue(), "write-image.py dry run accepts it on the tagged file")
    refused("an existing file is not overwritten", lambda: ms.build(img, img, 1024, tmp, tmp))
    refused("output outside WATARI_DATA refused", lambda: ms.build(img, "/tmp/x-watari.img", 1024, tmp, tmp))
    refused("/dev output refused", lambda: ms.build(img, "/dev/disk99", 1024, tmp, tmp))
    refused("/dev source refused", lambda: ms.build("/dev/disk99", os.path.join(tmp, "o.img"), 1024, tmp, tmp))
    refused("an image larger than the stick refused", lambda: ms.build(img, os.path.join(tmp, "o.img"), 8192, tmp, tmp))

with tempfile.TemporaryDirectory() as tmp:
    refused("a driver package without its files is refused", lambda: ms.driver_files(tmp))
    for n in ("WatariSpiHid.inf", "WatariSpiHid.sys", "WatariSpiHid.cat", "WatariVhfChild.inf"):
        open(os.path.join(tmp, n), "w").close()
    check(sorted(ms.driver_files(tmp)) == ["WatariSpiHid.cat", "WatariSpiHid.inf", "WatariSpiHid.sys", "WatariVhfChild.inf"], "the package files are listed")

def unattend(body):
    return ('<?xml version="1.0"?><unattend xmlns="urn:schemas-microsoft-com:unattend"><settings pass="windowsPE">'
            '<component name="c">%s</component></settings></unattend>' % body).encode()


ms.check_answer_file(unattend("<RunSynchronous/>"))
check(True, "an answer file that only runs a command is accepted")
for body in ("<DiskConfiguration/>", "<ImageInstall><OSImage/></ImageInstall>", "<a><WillWipeDisk>true</WillWipeDisk></a>",
             "<diskconfiguration/>", '<x:DISKCONFIGURATION xmlns:x="urn:other"/>', "<willwipedisk>false</willwipedisk>"):
    refused("answer file refused: " + body, lambda b=body: ms.check_answer_file(unattend(b)))
refused("an answer file that is not XML is refused", lambda: ms.check_answer_file(b"<unattend"))

sha = "ab" * 32
text = ms.checks_cmd(sha).decode("ascii")
words = [l.split() for l in text.split("\r\n")]
check(sha in text and "sha256chk.exe" in text and "certutil" not in text and "findstr" not in text and "list disk" in text and "list volume" in text, "the window lists disks and volumes and hashes the file")
check(not [w for w in ("clean", "format", "create", "select", "assign", "delete", "attributes", "convert", "online", "offline")
           if any(w in l for l in words)], "no diskpart verb that could change a disk")
check(all('%TEMP%' in l for l in text.split("\r\n") if l.startswith(">") or " >\"" in l), "files are written only under %TEMP%")
check("\r\n" in text and b"checks.cmd" in ms.load_cmd() and b"drvload" in ms.load_cmd(), "load.cmd loads the driver, then opens the window")
check(b"set WATARI_DRVLOAD=%errorlevel%" in ms.load_cmd() and "drvload exit %WATARI_DRVLOAD%" in text and
      text.index("drvload exit %WATARI_DRVLOAD%") > text.index("WATARI KEYBOARD DEVICE"), "the check window repeats the drvload exit code")
load = ms.load_cmd().decode("ascii").split("\r\n")
lines = text.split("\r\n")
check(load.index('drvload "%~dp0WatariSpiHid\\WatariSpiHid.inf"') < load.index('drvload "%~dp0WatariSpiHid\\WatariVhfChild.inf"') <
      load.index('start "Watari: checks, then type here" /wait cmd /c "%~dp0checks.cmd"'), "both drivers are loaded, then Setup waits for the window")
check(lines.index("if not defined WATARI_TYPED goto ask") > lines.index(":ask") > 0 and
      lines.index('if /i not "!WATARI_GO!"=="setup" goto wait') > lines.index(":wait") > 0 and
      "setlocal EnableDelayedExpansion" in lines and "%WATARI_GO%" not in text and "%WATARI_TYPED%" not in text,
      "an empty line asks again, Setup opens on the word setup, typed text is never expanded early")
check(len(ms.check_bytes(1)) == ms.MIB and ms.check_bytes(1) == ms.check_bytes(1), "check.bin is deterministic")

with tempfile.TemporaryDirectory() as tmp:
    host = os.path.join(tmp, "host")
    ms.run(["cc", "-DSHA256CHK_HOST", "-Wall", "-Wextra", "-Werror", "-O1", "-fsanitize=undefined", "-fno-sanitize-recover", os.path.join(HERE, "sha256chk.c"), "-o", host])
    bad = []
    for n in (0, 1, 55, 56, 63, 64, 65, 65535, 65536, 65537, 3 * ms.MIB + 17):
        data = ms.check_bytes(4)[:n]
        path = os.path.join(tmp, "d")
        with open(path, "wb") as f:
            f.write(data)
        want = hashlib.sha256(data).hexdigest()
        ok = subprocess.run([host, path, want.upper()], capture_output=True)
        no = subprocess.run([host, path, "0" * 64], capture_output=True)
        if (ok.returncode, ok.stdout.decode(), no.returncode) != (0, want, 1):
            bad.append(n)
    check(not bad, "sha256chk (host build) agrees with hashlib at the block and buffer edges: %r" % bad)
    check(subprocess.run([host, os.path.join(tmp, "none"), "0" * 64], capture_output=True).returncode == 2, "sha256chk: unreadable file is exit 2")
    with open(ms.build_checker(tmp), "rb") as f:
        pe = f.read()
    check(pe[:2] == b"MZ" and pe[struct.unpack_from("<I", pe, 0x3c)[0] + 4:][:2] == b"\x64\xaa", "sha256chk.exe is an ARM64 PE")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
