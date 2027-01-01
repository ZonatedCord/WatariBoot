#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Bench side of the USB install image (tasks U-30/U-31). QEMU/HVF only, image FILES only.

  usbimage.py build --iso ISO --iso-sha256 H --out IMG     called by make-image.sh after its checks
  usbimage.py boot IMG --case NAME [--dev storage|removable|uas|swap-control] [--input] [--minutes N]
      boot a throw-away overlay of IMG as the only disk; screendumps and a meta file go to
      $WATARI_DATA/run-u30/NAME-<UTC>/. --dev uas: the firmware has no UAS driver, so it boots from
      usb-storage and the device is swapped for usb-uas when the firmware halts the xHCI at ExitBootServices (bench only).
      Exit 1 if QEMU ended by itself without a clean guest power off ("aborted"); reaching --minutes is a normal end (exit 0),
      meta.txt says which.
One QEMU at a time; only the process started here is ever stopped.
"""
import argparse
import hashlib
import importlib.util
import json
import os
import shutil
import signal
import socket
import struct
import subprocess
import sys
import time
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))
DATA = os.environ.get("WATARI_DATA", "/Volumes/Arthur Fonzarelli/WatariBoot-data")
FV = os.path.join(DATA, "src/edk2/Build/ArmVirtQemu-AArch64/DEBUG_CLANGDWARF/FV")
SIZE_GIB = 40
SEED = 0x55534231  # fixed disk and partition GUIDs
SECTOR, MIB = 512, 1024 * 1024


def _load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), os.path.join(HERE, name + ".py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


wtag = _load("wtag")
scratch = _load("make-scratch-image")


def refuse_comma(*values):
    """Paths go into -drive/-blockdev strings, where a comma starts a new option."""
    for v in values:
        if "," in v:
            raise SystemExit("refusing a comma in a path given to QEMU: " + v)


def require_approved(image):
    verdict, why = wtag.classify(image)
    if verdict != wtag.APPROVED:
        raise SystemExit("the built image is not approved: %s (%s); no manifest written" % (verdict, why))
    return verdict, why


def end_result(returncode, guest_off):
    """How a QEMU that exited by itself ended."""
    if returncode == 0 and guest_off:
        return "guest powered off"
    return "aborted (QEMU exit code %s, guest shutdown %s)" % (returncode, "seen" if guest_off else "not seen")


def _terminate(signum, frame):
    raise SystemExit(128 + signum)  # unwinds through the finally blocks, which stop our QEMU


def make_blank(path, size_mib=SIZE_GIB * 1024):
    """Sparse file with the GPT of G5-ARCHITECTURE 2.6: ESP 300 MiB, MSR 16 MiB, Windows, 1 MiB tag."""
    if os.path.abspath(path).startswith("/dev/") or os.path.realpath(path).startswith("/dev/"):
        raise ValueError("refusing a /dev path")
    total = size_mib * MIB // SECTOR
    esp = (2048, 2048 + 300 * 2048 - 1)
    msr = (esp[1] + 1, esp[1] + 16 * 2048)
    tag = (total - 2 * 2048, total - 2048 - 1)
    win = (msr[1] + 1, tag[0] - 1)
    disk = scratch.derived_guid(SEED, "disk")
    parts = [(wtag.TYPE_ESP, "esp", esp, "EFI"), (wtag.TYPE_MSR, "msr", msr, "MSR"),
             (wtag.TYPE_BASIC, "win", win, "Windows"), (wtag.TYPE_TAG, "tag", tag, "WATARI-TAG")]
    ents = bytearray(wtag.ENTRY_SIZE * wtag.ENTRY_COUNT)
    for i, (ty, lab, (s, e), name) in enumerate(parts):
        ents[i * 128:(i + 1) * 128] = scratch.entry(ty, scratch.derived_guid(SEED, lab), s, e, name)
    ecrc = zlib.crc32(bytes(ents))
    mbr = bytearray(SECTOR)
    mbr[446:462] = bytes([0, 0, 2, 0, 0xEE, 0xFF, 0xFF, 0xFF]) + struct.pack("<II", 1, min(total - 1, 0xFFFFFFFF))
    mbr[510:512] = b"\x55\xaa"
    with open(path, "xb") as f:
        f.truncate(total * SECTOR)
        f.write(mbr)
        f.write(scratch.header(1, total - 1, 34, total - 34, disk, 2, ecrc))
        f.write(ents)
        f.seek(tag[0] * SECTOR)
        f.write(wtag.tag_sector(wtag.guid_text(disk)))
        f.seek((total - 33) * SECTOR)
        f.write(ents)
        f.write(scratch.header(total - 1, 1, 34, total - 34, disk, total - 33, ecrc))
    return wtag.guid_text(disk)


class Qemu:
    def __init__(self, args, log, sock):
        if subprocess.run(["pgrep", "qemu-system"], capture_output=True).returncode == 0:
            raise SystemExit("another QEMU is running: one at a time")
        if os.path.exists(sock):
            os.unlink(sock)
        self.cmd = ["qemu-system-aarch64"] + args + ["-qmp", "unix:%s,server,nowait" % sock, "-display", "none"]
        self.log = open(log, "wb")
        self.p = subprocess.Popen(self.cmd, stdin=subprocess.DEVNULL, stdout=self.log, stderr=self.log)
        self.guest_off = False
        try:
            self._connect(sock, log)
        except BaseException:
            self.p.kill()
            self.p.wait()
            raise

    def _connect(self, sock, log):
        self.s = socket.socket(socket.AF_UNIX)
        for _ in range(100):
            try:
                self.s.connect(sock)
                break
            except OSError:
                if self.p.poll() is not None:
                    raise SystemExit("QEMU did not start, see " + log)
                time.sleep(0.1)
        self.buf, self.events = b"", []
        self._msg(10)
        self.qmp("qmp_capabilities")

    def _msg(self, timeout):
        self.s.settimeout(timeout)
        while b"\n" not in self.buf:
            try:
                d = self.s.recv(65536)
            except (TimeoutError, socket.timeout, OSError):
                return None
            if not d:
                return None
            self.buf += d
        line, self.buf = self.buf.split(b"\n", 1)
        m = json.loads(line)
        if m.get("event") == "SHUTDOWN" and m.get("data", {}).get("guest"):
            self.guest_off = True
        return m

    def qmp(self, execute, **arguments):
        try:
            self.s.sendall(json.dumps({"execute": execute, "arguments": arguments}).encode() + b"\n")
        except OSError:
            return None
        while True:
            m = self._msg(30)
            if m is None or "return" in m:
                return m
            if "error" in m:
                print("QMP", execute, m["error"], file=sys.stderr)
                return m
            self.events.append(m)

    def poll_events(self):
        while True:
            m = self._msg(0.05)
            if m is None:
                break
            self.events.append(m)
        ev, self.events = self.events, []
        return [e.get("event") for e in ev]

    def key(self, qcode):
        self.qmp("send-key", keys=[{"type": "qcode", "data": qcode}])

    def shot(self, path):
        self.qmp("screendump", filename=path, format="png")

    def stop(self):
        if self.p.poll() is None:
            self.qmp("quit")
            try:
                self.p.wait(20)
            except subprocess.TimeoutExpired:
                self.p.kill()
                self.p.wait()
        self.log.close()


def base_args(work, mem="6G"):
    code, varsf = os.path.join(work, "efi.img"), os.path.join(work, "vars.img")
    for dst, src in ((code, "QEMU_EFI.fd"), (varsf, "QEMU_VARS.fd")):
        shutil.copyfile(os.path.join(FV, src), dst)
        os.truncate(dst, 64 * MIB)
    return ["-M", "virt,gic-version=3", "-accel", "hvf", "-cpu", "host", "-smp", "4", "-m", mem,
            "-drive", "if=pflash,format=raw,readonly=on,file=" + code,
            "-drive", "if=pflash,format=raw,file=" + varsf,
            "-device", "ramfb", "-device", "qemu-xhci,id=xhci", "-net", "none"]


def spacefree(path):
    """screendump and -drive commas/spaces: use the /tmp/watari-data link."""
    link = "/tmp/watari-data"
    if path.startswith(DATA) and os.path.realpath(link) == os.path.realpath(DATA):
        return link + path[len(DATA):]
    return path


def link_data():
    link = "/tmp/watari-data"
    if not os.path.lexists(link):
        os.symlink(DATA, link)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(8 * MIB), b""):
            h.update(b)
    return h.hexdigest()


def esp_read(image, names):
    """Mount the ESP of the image file read-only on the host and read some files."""
    out = {}
    r = subprocess.run(["hdiutil", "attach", "-readonly", "-nomount", "-imagekey",
                        "diskimage-class=CRawDiskImage", image], capture_output=True, text=True, check=True)
    dev = r.stdout.split()[0]
    mnt = os.path.join("/tmp", "watari-esp-%d" % os.getpid())
    os.makedirs(mnt, exist_ok=True)
    try:
        if subprocess.run(["diskutil", "mount", "readOnly", "-mountPoint", mnt, dev + "s1"],
                          capture_output=True).returncode:
            return out  # ESP never formatted
        for n in names:
            p = os.path.join(mnt, n)
            if os.path.exists(p):
                with open(p, "rb") as f:
                    out[n] = f.read()
        subprocess.run(["diskutil", "unmount", mnt], capture_output=True)
    finally:
        subprocess.run(["hdiutil", "detach", dev], capture_output=True)
        os.rmdir(mnt)
    return out


def build(a):
    refuse_comma(a.out, a.iso, DATA)
    link_data()
    t0 = time.time()
    outdir = os.path.dirname(os.path.abspath(a.out))
    work = os.path.join(outdir, "build-" + time.strftime("%Y%m%dT%H%M%SZ", time.gmtime()))
    os.makedirs(work)
    if shutil.disk_usage(outdir).free < 60 * 1024 * MIB:
        raise SystemExit("less than 60 GiB free")
    disk_guid = make_blank(a.out, a.size_gib * 1024)
    src = os.path.join(work, "cd")
    os.makedirs(src)
    for name in os.listdir(os.path.join(HERE, "winpe")):
        text = open(os.path.join(HERE, "winpe", name), encoding="utf-8").read()
        text = text.replace("@DISKGUID@", disk_guid).replace("@DISKGB@", str(a.size_gib))
        text = text.replace("@COMPACT@", "/Compact" if a.compact else "")
        with open(os.path.join(src, name), "w", encoding="utf-8", newline="\r\n") as f:
            f.write(text)
    if a.bench_flow:
        with open(os.path.join(src, "bench-flow.txt"), "w") as f:
            f.write("bench build: watari-boot.cmd may restart and shut down\r\n")
    cd = os.path.join(work, "watari-pe.iso")
    subprocess.run(["hdiutil", "makehybrid", "-iso", "-joliet", "-default-volume-name", "WATARIPE", "-o", cd, src],
                   check=True, capture_output=True)
    args = base_args(spacefree(work), a.mem)
    args += ["-device", "usb-kbd,bus=xhci.0",
             "-drive", "if=none,id=cd0,format=raw,media=cdrom,readonly=on,file=" + spacefree(a.iso),
             "-device", "usb-storage,bus=xhci.0,drive=cd0,bootindex=0",
             "-drive", "if=none,id=cd1,format=raw,media=cdrom,readonly=on,file=" + spacefree(cd),
             "-device", "usb-storage,bus=xhci.0,drive=cd1",
             # NVMe and cache=unsafe: the apply over usb-storage with flushes ran at 8 % in 3.5 minutes on the
             # external data disk. The bus does not end up in the image; the result is verified after the run.
             "-drive", "if=none,id=hd0,format=raw,cache=unsafe,file=" + spacefree(a.out),
             "-device", "nvme,drive=hd0,serial=WATARITARGET",
             "-serial", "file:" + spacefree(os.path.join(work, "serial.log"))]
    q = Qemu(args, os.path.join(work, "qemu.log"), "/tmp/watari-u30.sock")
    print("QEMU pid", q.p.pid, "work", work, flush=True)
    try:
        start, last = time.time(), 0
        while q.p.poll() is None:
            el = time.time() - start
            if el < 20:
                q.key("ret")  # "Press any key to boot from CD or DVD"
                time.sleep(1)
                continue
            if el - last >= 45:
                last = el
                q.shot(spacefree(os.path.join(work, "shot-%04d.png" % el)))
            if el > a.minutes * 60:
                q.shot(spacefree(os.path.join(work, "shot-timeout.png")))
                raise SystemExit("timeout: no shutdown from PE, see " + work)
            time.sleep(2)
    finally:
        q.stop()
    got = esp_read(a.out, ["watari-apply.log", "watari-apply-ok.txt"])
    if "watari-apply.log" in got:
        open(os.path.join(work, "watari-apply.log"), "wb").write(got["watari-apply.log"])
    if "watari-apply-ok.txt" not in got:
        raise SystemExit("apply did not finish (no watari-apply-ok.txt on the ESP), see " + work)
    index = got["watari-apply-ok.txt"].decode().strip().split("=")[1]
    verdict, why = require_approved(a.out)
    with open(a.out, "rb") as f:
        _, ents = wtag.read_gpt(f, os.path.getsize(a.out) // SECTOR)
    git = lambda *x: subprocess.run(["git", "-C", REPO] + list(x), capture_output=True, text=True).stdout.strip()
    commit = git("rev-parse", "HEAD") + ("+dirty" if git("status", "--porcelain", "tools/usb-install") else "")
    lines = ["iso=" + os.path.basename(a.iso), "iso_sha256=" + a.iso_sha256, "image_index=" + index,
             "apply_bus=nvme", "bench_flow=%d" % a.bench_flow, "compact=%d" % a.compact,
             "disk_size_bytes=%d" % os.path.getsize(a.out), "disk_guid=" + disk_guid]
    lines += ["partition%d=%s type=%s start=%d end=%d name=%s" % (i + 1, e["guid"], e["type"], e["start"],
              e["end"], e["name"]) for i, e in enumerate(ents)]
    lines += ["classifier=%s (%s)" % (verdict, why), "commit=" + commit, "image_sha256=" + sha256(a.out),
              "build_seconds=%d" % (time.time() - t0)]
    with open(a.out + ".manifest.txt", "x") as f:
        f.write("\n".join(lines) + "\n")
    os.chmod(a.out, 0o444)  # pristine: boot overlays of it only
    print("\n".join(lines))


def boot(a):
    image = os.path.abspath(a.image)
    refuse_comma(image, a.case, DATA)
    link_data()
    run = os.path.join(DATA, "run-u30", "%s-%s" % (a.case, time.strftime("%Y%m%dT%H%M%SZ", time.gmtime())))
    os.makedirs(run)
    overlay = os.path.join(run, "overlay.qcow2")
    subprocess.run(["qemu-img", "create", "-q", "-f", "qcow2", "-b", spacefree(image), "-F",
                    "qcow2" if image.endswith(".qcow2") else "raw", overlay], check=True)
    args = base_args(spacefree(run), a.mem)
    if a.input:
        args += ["-device", "usb-kbd,bus=xhci.0", "-device", "usb-tablet,bus=xhci.0"]
    storage = {"driver": "usb-storage", "id": "disk", "bus": "xhci.0", "drive": "hd", "serial": "WATARITARGET",
               "removable": a.dev == "removable"}
    args += ["-blockdev", "driver=qcow2,node-name=hd,cache.no-flush=on,file.driver=file,file.filename=" + spacefree(overlay),
             "-device", json.dumps(storage),
             "-serial", "file:" + spacefree(os.path.join(run, "serial.log")),
             "-msg", "timestamp=on", "-D", spacefree(os.path.join(run, "trace.log")),
             "-trace", "usb_xhci_reset", "-trace", "usb_xhci_run", "-trace", "usb_xhci_stop",
             "-trace", "usb_uas_command"]
    if a.uas_data:  # positive control: an empty UAS disk beside the boot disk; Windows must send it commands
        data = os.path.join(run, "uas-data.img")
        with open(data, "xb") as f:
            f.truncate(64 * MIB)
        args += ["-drive", "if=none,id=data,format=raw,file=" + spacefree(data),
                 "-device", "usb-uas,id=uasd,bus=xhci.0", "-device", "scsi-hd,bus=uasd.0,drive=data"]
    q = Qemu(args, os.path.join(run, "qemu.log"), "/tmp/watari-u30.sock")
    print("QEMU pid", q.p.pid, "run", run, flush=True)
    trace = os.path.join(run, "trace.log")
    start, last, seen, mode, notes = time.time(), 0, 0, "storage", []

    def note(t):
        notes.append("t+%ds %s" % (time.time() - start, t))
        print(notes[-1], flush=True)

    def unplug(dev):
        q.qmp("device_del", id=dev)
        time.sleep(0.3)
        q.poll_events()

    result = "aborted"
    try:
        while q.p.poll() is None:
            el = time.time() - start
            ev = q.poll_events()
            if "RESET" in ev:
                note("guest reset")
                if mode == "swapped-storage":
                    mode = "storage"
                if mode == "uas":
                    q.qmp("stop")
                    unplug("sd")
                    unplug("uas")
                    q.qmp("device_add", **storage)
                    q.qmp("cont")
                    mode = "storage"
                    note("usb-storage back for the firmware")
            if os.path.exists(trace):
                with open(trace, errors="replace") as f:
                    f.seek(seen)
                    new = f.read()
                    seen = f.tell()
                for line in new.splitlines():
                    for w in ("usb_xhci_reset", "usb_xhci_run", "usb_xhci_stop"):
                        if w in line:
                            note(w)
                    # usb_xhci_stop is the firmware halting the controller at ExitBootServices: it has read all it
                    # needs, and Windows has not enumerated yet (its reset follows about 0.8 s later).
                    if "usb_xhci_stop" in line and a.dev in ("uas", "swap-control") and mode == "storage":
                        q.qmp("stop")
                        unplug("disk")
                        if a.dev == "uas":
                            q.qmp("device_add", driver="usb-uas", id="uas", bus="xhci.0")
                            q.qmp("device_add", driver="scsi-hd", id="sd", bus="uas.0", drive="hd", serial="WATARITARGET")
                        else:  # control of the method: the same unplug and plug, same device type
                            q.qmp("device_add", **storage)
                        q.qmp("cont")
                        mode = "uas" if a.dev == "uas" else "swapped-storage"
                        note("swapped to " + mode)
            if el - last >= a.every:
                last = el
                q.shot(spacefree(os.path.join(run, "shot-%04d.png" % el)))
            if el > a.minutes * 60:
                q.shot(spacefree(os.path.join(run, "shot-timeout.png")))
                result = "stopped at the time limit"
                break
            time.sleep(0.05 if a.dev in ("uas", "swap-control") else 2)
        else:
            q.poll_events()  # the SHUTDOWN event may still be in the socket
            result = end_result(q.p.returncode, q.guest_off)
    finally:
        q.stop()
        manifest = image + ".manifest.txt"
        sha = ""
        if os.path.exists(manifest):
            sha = [x for x in open(manifest).read().splitlines() if x.startswith("image_sha256=")][0]
        with open(os.path.join(run, "meta.txt"), "w") as f:
            f.write("case=%s\ncommand=%s\nimage=%s\n%s\nduration_s=%d\nresult=%s\nmode_at_end=%s\n%s\n" % (
                a.case, " ".join(q.cmd), image, sha, time.time() - start, result, mode, "\n".join(notes)))
    print(result, int(time.time() - start), "s", run)
    return 1 if result.startswith("aborted") else 0  # the time limit is a normal end of a bench boot: exit 0


def main(argv):
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    s = p.add_subparsers(dest="op", required=True)
    b = s.add_parser("build")
    b.add_argument("--iso", required=True)
    b.add_argument("--iso-sha256", required=True)
    b.add_argument("--out", required=True)
    b.add_argument("--minutes", type=int, default=40)
    b.add_argument("--size-gib", type=int, default=SIZE_GIB, help="disk size; must not be larger than the real stick")
    b.add_argument("--compact", action="store_true", help="apply Windows with its system files compressed")
    b.add_argument("--bench-flow", action="store_true", help="the image restarts and shuts down by itself")
    c = s.add_parser("boot")
    c.add_argument("image")
    c.add_argument("--case", required=True)
    c.add_argument("--dev", choices=("storage", "removable", "uas", "swap-control"), default="storage")
    c.add_argument("--input", action="store_true", help="attach usb-kbd and usb-tablet")
    c.add_argument("--minutes", type=int, default=20)
    c.add_argument("--every", type=int, default=30)
    c.add_argument("--uas-data", action="store_true", help="attach a second, empty disk on usb-uas")
    for x in (b, c):
        x.add_argument("--mem", default="6G", help="guest RAM")
    a = p.parse_args(argv)
    if a.op == "build" and not 13 <= a.size_gib <= 1024:
        p.error("--size-gib: 13 to 1024")
    signal.signal(signal.SIGTERM, _terminate)
    sys.exit((build if a.op == "build" else boot)(a))


if __name__ == "__main__":
    main(sys.argv[1:])
