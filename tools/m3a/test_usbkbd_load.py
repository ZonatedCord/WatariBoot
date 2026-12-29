#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of the combined USB + keyboard run: `watari-load.py --usb dma --spi poll --gate G5K`
(docs/adr/draft-usb-keyboard-combined-run.md). Run: python3 -I tools/m3a/test_usbkbd_load.py  (no device, nothing downloaded)
Asserts: the one combination passes and sends exactly the G5 USB tokens and the G2 keyboard tokens; every other gate, mode, firmware
manifest, --ramdisk, --repeat, --allow-usb-write and hand-written argument is refused before anything is sent; a usbkbd=1 firmware
runs under no other gate; the old refusals of --usb together with --spi still stand."""
import contextlib
import hashlib
import importlib.util
import io
import os
import struct
import sys
import tempfile

os.environ.pop("WATARI_HOST_TOOLS", None)
HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("watari_load", os.path.join(HERE, "watari-load.py"))
wl = importlib.util.module_from_spec(spec)
spec.loader.exec_module(wl)

FAILED = []


def check(cond, msg):
    print(("ok   " if cond else "FAIL ") + msg)
    if not cond:
        FAILED.append(msg)


def image(size_hdr, body=b""):
    d = bytearray(64 + len(body))
    struct.pack_into("<QQ", d, 8, 0x80000, size_hdr)
    d[0x38:0x3c] = b"ARM\x64"
    d[64:] = body
    return bytes(d)


def make_bundle(tmp, manifest, chain=b"CHAIN " + wl.USB_G3_MARKER):
    files = {
        "wel2-m1.bin": image(0x100000, b"M1"), "wel2-chain.bin": image(0x100000, chain), "m1guest.bin": image(0x20000, b"GUEST"),
        "j293-minimal.dtb": b"\xd0\x0d\xfe\xed" + struct.pack(">I", 64) + b"\0" * 56,
        "WATARI_M1_EFI.fd": image(0x300000, b"EDK2"),
    }
    if manifest is not None:
        files["WATARI_M1_EFI.fd.build.txt"] = manifest.encode()
    elif os.path.exists(os.path.join(tmp, "WATARI_M1_EFI.fd.build.txt")):
        os.unlink(os.path.join(tmp, "WATARI_M1_EFI.fd.build.txt"))
    for n, d in files.items():
        with open(os.path.join(tmp, n), "wb") as f:
            f.write(d)
    for n, body in (("fdt_m1_dump", "echo 'platform m1 (stub)'\ncat \"$(dirname \"$0\")/usable.txt\"\n"),
                    ("gfdt_dump", "echo 'guest tree (stub)'\nexit 0\n")):
        p = os.path.join(tmp, n)
        with open(p, "w") as f:
            f.write("#!/bin/sh\n" + body)
        os.chmod(p, 0o755)
    with open(os.path.join(tmp, "usable.txt"), "w") as f:
        f.write("usable 0 base=0x800000000 size=0x200000000 end=0xa00000000\n")
    with open(os.path.join(tmp, "SHA256SUMS"), "w") as f:
        for n in sorted(files):
            f.write("%s  %s\n" % (hashlib.sha256(files[n]).hexdigest(), n))


class Fake(wl.DryTarget):
    dry_run = False

    def __init__(self):
        super().__init__(echo=False)


def run(argv, target, tmp, ctl="1"):
    # the loader requires --usb-ctl whenever the guest gets the controller: without it every refusal below would pass for that reason
    if ctl is not None and "--usb" in argv and argv[argv.index("--usb") + 1] in ("host", "dma") and "--usb-ctl" not in argv:
        argv = argv + ["--usb-ctl", ctl]
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = wl.main(["--bundle", tmp, "--out", os.path.join(tmp, "out"), "--fdt-dump", os.path.join(tmp, "fdt_m1_dump"),
                      "--gfdt-dump", os.path.join(tmp, "gfdt_dump")] + argv, target=target)
    return rc, out.getvalue()


def sent_nothing(t):
    return not ({c[0] for c in t.calls} & {"malloc", "memalign", "writemem", "kboot_set_chosen", "kboot_boot"})


def manifest(**change):
    m = {"usbboot": "1", "usbwrite": "0", "usb_order": "uboot", "spikbd": "0", "spikbd_g2": "0", "spikbd_win": "1",
         "spikbd_inputs": "measured", "usbkbd": "1"}
    m.update(change)
    return "".join("%s=%s\n" % (k, v) for k, v in m.items() if v is not None)


EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp", "--fb", "band"]
BOTH = ["--usb", "dma", "--spi", "poll", "--gate", "G5K"]

with tempfile.TemporaryDirectory() as tmp:
    make_bundle(tmp, manifest())
    t = Fake()
    rc, out = run(EDK + BOTH + ["--usb-ctl", "1", "--cpuif", "trap-notc", "--args", "wel2.hold=1"], t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    line = ba[0][2] if ba else ""
    check(rc == 0 and len(ba) == 1, "G5K with the combined firmware: accepted (%s)" % out.strip().splitlines()[-1])
    check([x for x in line.split() if x.startswith("wel2.usb")] ==
          ["wel2.usb=dma", "wel2.usb.gate=G5", "wel2.usb.ctl=1", "wel2.usb.powered=0x7"], "layer gets the G5 USB tokens")
    check([x for x in line.split() if x.startswith("wel2.spi") and not x.startswith("wel2.spi.layout")] ==
          ["wel2.spi=poll", "wel2.spi.gate=G2", "wel2.spi.powered=0xf"], "layer gets the G2 keyboard tokens")
    check(len(line) + len(" wel2.spi.layout=0xffffffff") <= wl.BOOTARGS_MAX, "both token sets fit the layer's buffer (%d chars)" % len(line))
    names = [c[0] for c in t.calls]
    check("ps_read" in names and max(i for i, x in enumerate(names) if x == "ps_read") < names.index("malloc"),
          "both power checks are reads made before the first allocation")
    check("USB power check: PASS" in out and "SPI power check: PASS" in out and "USB init order: u-boot" in out, "both checks and the init order in the plan")

    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd", "--fb", "band"] + BOTH, t, tmp)
    check(rc == 0 and not ({c[0] for c in t.calls} & {"kboot_set_chosen", "kboot_boot"}), "D0 preview: checks only, no jump")

    t = Fake()
    rc, out = run(EDK + BOTH, t, tmp, ctl=None)
    check(rc == 2 and "--usb-ctl" in out and sent_nothing(t), "refused: G5K without --usb-ctl")
    t = Fake()
    t.proxy_ctl = 1
    rc, out = run(EDK + BOTH, t, tmp)
    check(rc == 2 and "proxy" in out and sent_nothing(t), "refused: G5K on the controller of the m1n1 proxy")

    for argv, why in (
            (["--usb", "dma", "--gate", "G5K"], "G5K without --spi"),
            (["--spi", "poll", "--gate", "G5K"], "G5K without --usb"),
            (["--usb", "dma", "--spi", "probe", "--gate", "G5K"], "G5K with --spi probe"),
            (["--usb", "host", "--spi", "poll", "--gate", "G5K"], "G5K with --usb host"),
            (["--usb", "probe", "--spi", "poll", "--gate", "G5K"], "G5K with --usb probe"),
            (["--gate", "G5K"], "G5K alone"),
            (BOTH + ["--args", "wel2.usb=dma"], "a hand-written wel2.usb"),
            (BOTH + ["--args", "wel2.spi=poll"], "a hand-written wel2.spi"),
            (BOTH + ["--allow-usb-write"], "--allow-usb-write"),
            (BOTH + ["--usb-phy-host", "--confirm-usb-phy-write"], "PHY write options"),
            (BOTH + ["--repeat", "2"], "--repeat 2"),
            (["--usb", "dma", "--spi", "poll", "--gate", "G5"], "--usb with --spi under G5"),
            (["--usb", "dma", "--spi", "poll", "--gate", "G3"], "--usb with --spi under G3"),
            (["--usb", "dma", "--spi", "poll", "--gate", "G4"], "--usb with --spi under G4"),
            (["--usb", "host", "--spi", "poll", "--gate", "G2"], "--usb with --spi under G2"),
            (["--usb", "dma", "--gate", "G5"], "the combined firmware under plain G5"),
            (["--usb", "dma", "--gate", "G3"], "the combined firmware under G3"),
            (["--usb", "host", "--gate", "G2"], "the combined firmware under --usb host"),
            (["--usb", "probe"], "the combined firmware under --usb probe"),
            (["--spi", "poll", "--gate", "G4"], "the combined firmware under G4 (keyboard alone)"),
            (["--spi", "poll", "--gate", "G2"], "the combined firmware under --spi G2"),
            (["--spi", "probe", "--gate", "G1b"], "the combined firmware under G1b"),
            ([], "the combined firmware with no gate at all")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and "--usb-ctl" not in out and sent_nothing(t), "refused: %s" % why)

    t = Fake()
    rc, out = run(EDK + BOTH + ["--args", "wel2.canary=1 " + "x" * 120], t, tmp)
    check(rc == 2 and "would cut" in out and not ({c[0] for c in t.calls} & {"kboot_set_chosen", "kboot_boot"}),
          "refused: a boot line the layer would cut (as for every gate, after the blocks are written, before the jump)")

    rd = os.path.join(tmp, "winram.img")
    with open(rd, "wb") as f:
        f.write(b"\0" * (1 << 20))
    with open(rd + ".sha256", "w") as f:
        f.write(hashlib.sha256(b"\0" * (1 << 20)).hexdigest() + "  winram.img\n")
    t = Fake()
    rc, out = run(EDK + BOTH + ["--ramdisk", rd], t, tmp)
    check(rc == 2 and "RAM disk" in out and sent_nothing(t), "refused: G5K with --ramdisk (DART bypass reaches all RAM)")

    for text, why in (
            (None, "no manifest"),
            (manifest(usbkbd=None), "no usbkbd field"),
            (manifest(usbkbd="0"), "usbkbd=0"),
            (manifest(usbboot="0"), "usbboot=0"),
            (manifest(spikbd_win="0"), "spikbd_win=0"),
            (manifest(spikbd="1"), "spikbd=1"),
            (manifest(spikbd_g2="1"), "spikbd_g2=1"),
            (manifest(usbwrite="1"), "usbwrite=1"),
            (manifest(usbwrite=None), "no usbwrite field"),
            (manifest(spikbd_inputs="placeholder"), "placeholder clocks"),
            (manifest() + "usbkbd=0\n", "conflicting usbkbd lines"),
            (manifest() + "spikbd_inputs=placeholder\n", "conflicting spikbd_inputs lines")):
        make_bundle(tmp, text)
        t = Fake()
        rc, out = run(EDK + BOTH, t, tmp)
        check(rc == 2 and sent_nothing(t), "G5K refused: %s" % why)

    clocks = {"spikbd_inputs": "g2-proven", "spikbd_refclk_hz": "120000000", "spikbd_bus_hz": "8000000"}
    make_bundle(tmp, manifest(**clocks))
    t = Fake()
    rc, out = run(EDK + BOTH, t, tmp)
    check(rc == 0, "G5K accepts g2-proven with exactly the G2 clocks (the rule of G4)")
    for key, value in (("spikbd_bus_hz", "4000000"), ("spikbd_refclk_hz", "24000000"), ("spikbd_bus_hz", None)):
        make_bundle(tmp, manifest(**dict(clocks, **{key: value})))
        t = Fake()
        rc, out = run(EDK + BOTH, t, tmp)
        check(rc == 2 and sent_nothing(t), "G5K refused: g2-proven with %s=%s" % (key, value))

    for value, text in (("1", "USB hubs: ALLOWED"), ("0", "USB hubs: refused"), (None, "USB hubs: refused"), ("2", "USB hubs: unknown")):
        make_bundle(tmp, manifest(usb_hubs=value))
        rc, out = run(EDK + BOTH, Fake(), tmp)
        check(rc == 0 and text in out, "the plan says %s for usb_hubs=%s" % (text, value))

    make_bundle(tmp, manifest(), chain=b"PRODUCTION LAYER")
    t = Fake()
    rc, out = run(EDK + BOTH, t, tmp)
    check(rc == 2 and sent_nothing(t), "G5K refused: a production layer in the bundle")
    make_bundle(tmp, manifest())
    t = Fake()
    t.ps_values = {0x23d2800a0: 0x44}
    rc, out = run(EDK + BOTH + ["--usb-ctl", "1"], t, tmp)
    check(rc == 2 and "not ACTIVE" in out and sent_nothing(t), "G5K refused: the USB power domain is off")

    # the check before the device is opened says the same
    for text, why in ((manifest(spikbd_inputs="placeholder"), "placeholder clocks"), (manifest(usbkbd="0"), "usbkbd=0")):
        make_bundle(tmp, text)
        a = wl.parse_args(["--bundle", tmp] + EDK + BOTH + ["--usb-ctl", "1"])
        try:
            wl.prevalidate(a)
            check(False, "prevalidate refuses %s" % why)
        except wl.LoadError as e:
            check(e.code == 2, "prevalidate refuses %s before the device is opened" % why)
    make_bundle(tmp, manifest())
    wl.prevalidate(wl.parse_args(["--bundle", tmp] + EDK + BOTH + ["--usb-ctl", "1"]))
    check(True, "prevalidate accepts the combined firmware under G5K")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
