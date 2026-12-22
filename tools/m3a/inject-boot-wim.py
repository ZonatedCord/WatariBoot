#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Add files to the Setup image (index 2) of the boot.wim inside a winram disk image, with DISM in Windows PE (QEMU/HVF).

  inject-boot-wim.py --in winram.img --payload DIR --out NEW.img [--iso ISO] [--minutes N]

--in is copied to --out (which must not exist) and only the copy is modified. DIR is copied over the root of the image (X:\\).
Work files go next to --out. Writes NEW.img.sha256. Nothing is downloaded; one QEMU at a time (it refuses otherwise).
"""
import argparse
import importlib.util
import os
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("usbimage", os.path.join(HERE, "..", "usb-install", "usbimage.py"))
u = importlib.util.module_from_spec(spec)
spec.loader.exec_module(u)

SCRATCH_GB = 16


def attach_edit(image, fn):
    """Attach the image file, mount its partition, run fn(mountpoint), detach."""
    r = subprocess.run(["hdiutil", "attach", "-nomount", "-imagekey", "diskimage-class=CRawDiskImage", image],
                       capture_output=True, text=True, check=True)
    dev = r.stdout.split()[0]
    mnt = os.path.join("/tmp", "watari-inject-%d" % os.getpid())
    os.makedirs(mnt, exist_ok=True)
    try:
        info = subprocess.run(["diskutil", "info", dev], capture_output=True, text=True, check=True).stdout
        if "Disk Image" not in info:
            raise SystemExit(dev + " is not a disk image")
        subprocess.run(["diskutil", "mount", "-mountPoint", mnt, dev + "s1"], check=True, capture_output=True)
        fn(mnt)
        for junk in (".fseventsd", ".Spotlight-V100", ".Trashes"):
            shutil.rmtree(os.path.join(mnt, junk), ignore_errors=True)
        subprocess.run(["diskutil", "unmount", mnt], check=True, capture_output=True)
    finally:
        subprocess.run(["hdiutil", "detach", dev], capture_output=True)
        os.rmdir(mnt)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--in", dest="src", required=True)
    ap.add_argument("--payload", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--iso", default=os.path.join(u.DATA, "iso/Windows11_Client_arm64_it-it_26300_9457.iso"))
    ap.add_argument("--minutes", type=int, default=30)
    a = ap.parse_args()
    out = os.path.abspath(a.out)
    u.refuse_comma(out, a.iso, u.DATA)
    if out.startswith("/dev/") or os.path.exists(out):
        raise SystemExit("--out must be a new regular file")
    u.link_data()
    work = out + ".work-" + time.strftime("%H%M%S")
    os.makedirs(os.path.join(work, "cd"))
    shutil.copyfile(a.src, out)
    attach_edit(out, lambda m: open(os.path.join(m, "watari-inject.tag"), "w").close())
    for name in ("autounattend.xml", "watari-inject.cmd"):
        text = open(os.path.join(HERE, "winpe-inject", name), encoding="utf-8").read()
        with open(os.path.join(work, "cd", name), "w", encoding="utf-8", newline="\r\n") as f:
            f.write(text.replace("@SCRATCHGB@", str(SCRATCH_GB)))
    shutil.copytree(a.payload, os.path.join(work, "cd", "payload"))
    cd = os.path.join(work, "inject.iso")
    subprocess.run(["hdiutil", "makehybrid", "-iso", "-joliet", "-default-volume-name", "WATARIPE", "-o", cd,
                    os.path.join(work, "cd")], check=True, capture_output=True)
    scratch = os.path.join(work, "scratch.img")
    with open(scratch, "xb") as f:
        f.truncate(SCRATCH_GB << 30)
    args = u.base_args(u.spacefree(work))
    args[args.index("-m") + 1] = "4G"                       # the Mac has 8 GB
    serial = os.path.join(work, "serial.log")
    args += ["-device", "usb-kbd,bus=xhci.0",
             "-drive", "if=none,id=cd0,format=raw,media=cdrom,readonly=on,file=" + u.spacefree(a.iso),
             "-device", "usb-storage,bus=xhci.0,drive=cd0,bootindex=0",
             "-drive", "if=none,id=cd1,format=raw,media=cdrom,readonly=on,file=" + u.spacefree(cd),
             "-device", "usb-storage,bus=xhci.0,drive=cd1",
             "-drive", "if=none,id=hd0,format=raw,cache=unsafe,file=" + u.spacefree(out),
             "-device", "nvme,drive=hd0,serial=WATARIIMG",
             "-drive", "if=none,id=hd1,format=raw,cache=unsafe,file=" + u.spacefree(scratch),
             "-device", "nvme,drive=hd1,serial=WATARISCRATCH",
             "-serial", "file:" + u.spacefree(serial)]
    q = u.Qemu(args, os.path.join(work, "qemu.log"), "/tmp/watari-inject.sock")
    print("QEMU pid", q.p.pid, "work", work, flush=True)
    try:
        start, last = time.time(), 0
        while q.p.poll() is None:
            el = time.time() - start
            if el < 20:
                q.key("ret")                                # "Press any key to boot from CD"
                time.sleep(1)
                continue
            if el - last >= 60:
                last = el
                q.shot(u.spacefree(os.path.join(work, "shot-%04d.png" % el)))
            if el > a.minutes * 60:
                raise SystemExit("timeout, see " + work)
            time.sleep(2)
    finally:
        q.stop()
    if not os.path.exists(serial) or b"WATARI INJECT-OK" not in open(serial, "rb").read():
        raise SystemExit("injection did not finish, see " + work)
    os.remove(scratch)
    with open(out + ".sha256", "x") as f:
        f.write("%s  %s\n" % (u.sha256(out), os.path.basename(out)))
    print("OK", out, os.path.getsize(out), "bytes")


if __name__ == "__main__":
    main()
