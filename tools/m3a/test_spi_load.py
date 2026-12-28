#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of the watari-spi-kbd loader side (task K-6): tools/m3a/spi_power.py and `watari-load.py --spi probe|poll --gate G1b|G2`.
Run: python3 -I tools/m3a/test_spi_load.py   (no device, no m1n1 checkout, nothing downloaded)
Asserts: the power check reads and never writes; mask bit 1 needs BOTH sio and sio_cpu; every refusal happens before the first proxy
write; the boot arguments are exactly `wel2.spi=<mode> wel2.spi.gate=<gate> wel2.spi.powered=0xf [wel2.spi.layout=0x..]`; any wel2.spi*
in --args is refused; irq is refused (no interrupt route); D0 sends no wel2 argument; the argument-length guard."""
import contextlib
import hashlib
import importlib.util
import io
import os
import struct
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def load(name, fname):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fname))
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


wl = load("watari_load", "watari-load.py")
sp = load("spi_power_t", "spi_power.py")
ehw2 = sp.load_ehw2()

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


def make_bundle(tmp):
    files = {
        "wel2-m1.bin": image(0x100000, b"M1"), "wel2-chain.bin": image(0x100000, b"CHAIN"), "m1guest.bin": image(0x20000, b"GUEST"),
        "j293-minimal.dtb": b"\xd0\x0d\xfe\xed" + struct.pack(">I", 64) + b"\0" * 56,
        "WATARI_M1_EFI.fd": image(0x300000, b"EDK2"),
    }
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


def run(argv, target, tmp):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        rc = wl.main(["--bundle", tmp, "--out", os.path.join(tmp, "out"), "--fdt-dump", os.path.join(tmp, "fdt_m1_dump"),
                      "--gfdt-dump", os.path.join(tmp, "gfdt_dump")] + argv, target=target)
    return rc, out.getvalue()


class Fake(wl.DryTarget):
    dry_run = False

    def __init__(self):
        super().__init__(echo=False)


def names(t):
    return [c[0] for c in t.calls]


def bootargs(t):
    return [c[2] for c in t.calls if c[0] == "kboot_set_chosen"]


def untouched(t):
    return not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot"))


def addr(name):
    return sp.ps_addr(ehw2, name)


# ---- spi_power.py ---------------------------------------------------------------------------------------------------------
check([addr(n) for n in ("sio", "sio_cpu", "spi_p", "spi3", "gpio")] == [0x23b7001c8, 0x23b7001d0, 0x23b700218, 0x23b700258, 0x23b700130],
      "static PMGR addresses of sio, sio_cpu, spi_p, spi3, gpio")
check(sp.SPI3_PA == 0x23510c000, "spi_power's SPI3 address equals the layer's window table")
src_layer = open(os.path.join(HERE, "..", "..", "el2", "boot", "spi_windows.c")).read()
check('"spi3", 0x%xULL' % sp.SPI3_PA in src_layer, "el2/boot/spi_windows.c has the same SPI3 address")

logs = []
t = Fake()
mask, rows = sp.check(t, logs.append, ehw2)
check(mask == 0xf and [r[2] for r in rows] == [True] * 4, "all gates ACTIVE -> mask 0xf")
check(set(names(t)) == {"ps_read"} and sorted(c[1] for c in t.calls) == sorted(addr(n) for n in ("sio", "sio_cpu", "spi_p", "spi3", "gpio")),
      "five READS (spi3, sio, sio_cpu, spi_p, gpio), nothing else")
for gate, bit in (("spi3", 0x1), ("sio", 0x2), ("sio_cpu", 0x2), ("spi_p", 0x4), ("gpio", 0x8)):
    for v in (0x44, 0x00, None):
        t = Fake()
        t.ps_values = {addr(gate): v}
        mask = sp.check(t, logs.append, ehw2)[0]
        check(mask == 0xf & ~bit, "%s = %s clears exactly bit 0x%x (got 0x%x)" % (gate, "unreadable" if v is None else hex(v), bit, mask))
t = Fake()
t.ps_values = {addr("sio_cpu"): 0x44}
try:
    sp.require_all(t, logs.append, ehw2)
    check(False, "require_all raises when sio_cpu is gated")
except sp.PowerError as e:
    check("not ACTIVE" in str(e) and "sio" in str(e), "require_all names the block that is not ACTIVE")


class FakeAdt:
    class Node:
        def __init__(self, props, reg=None):
            self._properties = props
            self._reg = reg

        def get_reg(self, i):
            return (self._reg, 0x4000)

    def __init__(self, reg0=0x23510c000, gates=(5,), ipd=None):
        self.nodes = {"/arm-io/spi3": FakeAdt.Node({"clock-gates": list(gates)}, reg0)}
        if ipd is not None:
            self.nodes["/arm-io/spi3/ipd"] = FakeAdt.Node(ipd)

    def __getitem__(self, p):
        return self.nodes[p]


class AdtFake(Fake):
    def __init__(self, adt):
        super().__init__()
        self.adt = adt


stub = sp.load_ehw2()
stub.pmgr_devices = lambda adt, say: {5: ("SPI3", addr("spi3")), 6: ("OTHER", 0x23b700777 & ~3)}
t = AdtFake(FakeAdt())
mask = sp.check(t, logs.append, stub)[0]
check(mask == 0xf and len(t.calls) == 5, "ADT and static gate of spi3 agree: one read each")
t = AdtFake(FakeAdt(gates=(6,)))
t.ps_values = {0x23b700777 & ~3: 0x44}
check(sp.check(t, logs.append, stub)[0] == 0xe, "an ADT gate that differs and is not ACTIVE clears bit 0 (stricter of the two)")
check(sp.check(AdtFake(FakeAdt(reg0=0x999990000)), logs.append, stub)[0] == 0xe, "ADT reg of spi3 differs from the layer's window: bit 0 refused")
check(sp.check(AdtFake(FakeAdt(gates=(99,))), logs.append, stub)[0] == 0xe, "an unresolvable ADT gate: bit 0 refused")
m, r = sp.check(AdtFake(FakeAdt(reg0=None)), logs.append, stub)
check(m == 0xe and not r[0][2] and "reg[0]" in r[0][3] and "unreadable" in r[0][3],
      "an ADT whose spi3 reg[0] cannot be read fails closed with a reason (not skipped): %r" % (r[0][3],))

# the layout code: the property name is not known before G1
check(sp.LAYOUT_PROP is None, "the ADT layout property name is not guessed (filled from G1)")
ipd = {"some-layout": b"\x2a\0\0\0", "name": "ipd"}
check(sp.read_layout(AdtFake(FakeAdt(ipd=ipd)), logs.append) is None, "no property name -> no layout")
sp.LAYOUT_PROP = "some-layout"
check(sp.read_layout(AdtFake(FakeAdt(ipd=ipd)), logs.append) == 0x2a, "a little-endian byte property is read")
check(sp.read_layout(AdtFake(FakeAdt(ipd={"some-layout": 7})), logs.append) == 7, "an integer property is read")
check(sp.read_layout(AdtFake(FakeAdt(ipd={"some-layout": "xyz-long"})), logs.append) is None, "a property that is not a 32-bit number is ignored")
check(sp.read_layout(AdtFake(FakeAdt()), logs.append) is None, "no ipd node -> no layout")
check(sp.read_layout(Fake(), logs.append) is None, "no ADT -> no layout")
sp.LAYOUT_PROP = None

src = open(os.path.join(HERE, "spi_power.py")).read()
check(not any(w in src for w in (".write", "write32", "write64", "set32", "clear32", "mask32", "memcpy")), "spi_power.py has no write call")

# ---- the loader -----------------------------------------------------------------------------------------------------------
PROBE = ["--spi", "probe", "--gate", "G1b"]
POLL = ["--spi", "poll", "--gate", "G2"]
with tempfile.TemporaryDirectory() as tmp:
    make_bundle(tmp)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]

    for argv, mode, gate in ((PROBE, "probe", "G1b"), (POLL, "poll", "G2")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        n = names(t)
        ba = bootargs(t)
        want = "wel2.spi=%s wel2.spi.gate=%s wel2.spi.powered=0xf" % (mode, gate)
        check(rc == 0 and len(ba) == 1 and ba[0].endswith(want) and ba[0].count("wel2.spi") == 3, "D2 %s: boot arguments end with %r: %r" % (mode, want, ba))
        check(n.count("ps_read") == 5 and max(i for i, x in enumerate(n) if x == "ps_read") < n.index("malloc"),
              "%s: the five power reads come BEFORE the first allocation or write" % mode)
        check("SPI power check: PASS" in out, "%s: the power check is reported" % mode)

        t = Fake()
        t.ps_values = {addr("sio_cpu"): 0x44}
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and "not ACTIVE" in out and untouched(t), "%s with sio_cpu gated: exit 2 before any write" % mode)

        t = Fake()
        rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd"] + argv, t, tmp)
        check(rc == 0 and "kboot_set_chosen" not in names(t) and "kboot_boot" not in names(t) and names(t).count("ps_read") == 5,
              "D0 %s: power check, no boot arguments, no jump" % mode)

        t = Fake()
        rc, out = run(["--rung", "L3", "--go"] + argv, t, tmp)
        check(rc == 2 and t.calls == [], "%s without --edk2 is refused" % mode)

    for argv, why in ((["--spi", "probe"], "probe without --gate"), (["--spi", "poll"], "poll without --gate"),
                      (["--spi", "probe", "--gate", "G2"], "probe with G2"), (["--spi", "poll", "--gate", "G1b"], "poll with G1b"),
                      (["--spi", "poll", "--gate", "G5"], "poll with G5"), (["--spi", "irq", "--gate", "G5"], "irq (no interrupt route)"),
                      (["--gate", "G1b"], "--gate G1b without --spi"), (["--gate", "G5"], "--gate G5 without --spi"),
                      (["--spi", "off", "--gate", "G1b"], "--gate with --spi off"),
                      (["--spi", "poll", "--usb", "probe", "--gate", "G2"], "--spi together with --usb probe"),
                      (["--spi", "poll", "--usb", "host", "--gate", "G2"], "--spi together with --usb host"),
                      (["--usb", "host", "--gate", "G1b"], "--usb host with G1b")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "%s refused (exit 2), no proxy call at all" % why)
    # N-2: gate G5 and --spi irq are refused before ANY proxy call, in every combination
    for argv, why in ((["--spi", "irq"], "--spi irq without --gate"), (["--spi", "irq", "--gate", "G5"], "--spi irq --gate G5"),
                      (["--spi", "irq", "--gate", "G1b"], "--spi irq --gate G1b"), (["--spi", "probe", "--gate", "G5"], "--spi probe --gate G5"),
                      (["--spi", "poll", "--gate", "G5"], "--spi poll --gate G5"), (["--usb", "host", "--gate", "G5"], "--usb host --gate G5"),
                      (["--usb", "probe", "--gate", "G5"], "--usb probe --gate G5"), (["--gate", "G5"], "--gate G5 alone")):
        for rung in (["--rung", "D2", "--go", "--no-smp"], ["--rung", "D0"]):
            t = Fake()
            rc, out = run(["--edk2", "WATARI_M1_EFI.fd"] + rung + argv, t, tmp)
            check(rc == 2 and t.calls == [], "%s (%s): exit 2 before any proxy call" % (why, rung[1]))
    t = Fake()
    rc, out = run(EDK + ["--spi", "irq", "--gate", "G5"], t, tmp)
    check("G5" in out and "interrupt" in out, "--spi irq says why")

    for bad in ("wel2.spi=probe", "wel2.spi=poll", "wel2.spi=off", "wel2.spi.gate=G2", "wel2.spi.powered=0xf", "wel2.spi.layout=1",
                "wel2.spix=1", "wel2.hold=1 wel2.spi=irq", "wel2.hold=1\twel2.spi=poll", "  wel2.spi.gate=G5"):
        for flags in ([], PROBE, POLL, ["--usb", "probe"]):
            t = Fake()
            rc, out = run(EDK + flags + ["--args", bad], t, tmp)
            check(rc == 2 and untouched(t), "%s --args %r refused" % (" ".join(flags) or "(no flag)", bad))
        t = Fake()
        rc, out = run(EDK + ["--args", bad], t, tmp)
        check(t.calls == [], "--args %r refused before any proxy call" % bad)

    t = Fake()
    rc, out = run(EDK + POLL + ["--args", "wel2.test=" + "x" * 200], t, tmp)
    check(rc == 2 and "255" in out and "kboot_boot" not in names(t), "boot arguments longer than the layer's buffer are refused with --spi")

    # the layout token: only when the ADT gives it
    real_read = wl.spi_power.read_layout
    wl.spi_power.read_layout = lambda target, say: 0x2a
    t = Fake()
    rc, out = run(EDK + PROBE, t, tmp)
    ba = bootargs(t)
    check(rc == 0 and ba and ba[0].endswith("wel2.spi.powered=0xf wel2.spi.layout=0x2a"), "the layout from the ADT is appended: %r" % ba)
    wl.spi_power.read_layout = real_read

    t = Fake()
    rc, out = run(EDK, t, tmp)
    check(rc == 0 and "spi" not in bootargs(t)[0] and "ps_read" not in names(t), "without --spi nothing about SPI is read or sent")

# ---- gate G4 (K-19): loader gate only, the layer gets G2; needs the --spikbd-win firmware, which runs under no other gate -----------
def add_manifest(tmp, body):
    name = "WATARI_M1_EFI.fd.build.txt"
    with open(os.path.join(tmp, name), "w") as f:
        f.write(body)
    lines = [l for l in open(os.path.join(tmp, "SHA256SUMS")) if not l.endswith("  %s\n" % name)]
    with open(os.path.join(tmp, "SHA256SUMS"), "w") as f:
        f.write("".join(lines) + "%s  %s\n" % (hashlib.sha256(body.encode()).hexdigest(), name))


G4 = ["--spi", "poll", "--gate", "G4"]
with tempfile.TemporaryDirectory() as tmp:
    make_bundle(tmp)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]
    t = Fake()
    rc, out = run(EDK + G4, t, tmp)
    check(rc == 2 and untouched(t), "G4 without a firmware manifest is refused")

    add_manifest(tmp, "spikbd=0\nspikbd_g2=0\nspikbd_win=1\nspikbd_inputs=measured\n")
    t = Fake()
    rc, out = run(EDK + G4, t, tmp)
    ba = bootargs(t)
    check(rc == 0 and len(ba) == 1 and ba[0].endswith("wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf"),
          "G4 with the --spikbd-win firmware: the same boot arguments as G2: %r" % ba)
    check(names(t).count("ps_read") == 5, "G4 runs the power check")
    # G4 boots Windows Setup from the RAM disk: the longer boot arguments must still fit the layer's buffer
    rd = os.path.join(tmp, "winram.img")
    with open(rd, "wb") as f:
        f.write(b"\0" * (1 << 20))
    with open(rd + ".sha256", "w") as f:
        f.write(hashlib.sha256(b"\0" * (1 << 20)).hexdigest() + "  winram.img\n")
    wl.spi_power.read_layout, real_read = (lambda target, say: 0xffffffff), wl.spi_power.read_layout
    t = Fake()
    rc, out = run(EDK + G4 + ["--ramdisk", rd], t, tmp)
    wl.spi_power.read_layout = real_read
    ba = bootargs(t)
    check(rc == 0 and ba and "wel2.ramdisk=" in ba[0] and ba[0].endswith("wel2.spi.layout=0xffffffff") and len(ba[0]) <= wl.BOOTARGS_MAX,
          "G4 with --ramdisk and a layout token fits (%s characters)" % (len(ba[0]) if ba else out[-300:]))
    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd"] + G4, t, tmp)
    check(rc == 0 and "kboot_boot" not in names(t), "D0 G4: preview only")
    for argv, why in ((POLL, "G2 poll"), (PROBE, "G1b probe")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [] and "G4" in out, "--spikbd-win firmware under %s is refused" % why)
    for argv, why in ((["--spi", "probe", "--gate", "G4"], "probe with G4"), (["--gate", "G4"], "--gate G4 alone"),
                      (["--usb", "host", "--gate", "G4"], "--usb host with G4"), (["--usb", "probe", "--gate", "G4"], "--usb probe with G4")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "%s is refused" % why)
    t = Fake()
    rc, out = run(["--rung", "L3", "--go"] + G4, t, tmp)
    check(rc == 2 and t.calls == [], "G4 without --edk2 is refused")

    for body, why in (("spikbd=0\nspikbd_win=0\n", "spikbd_win=0"), ("spikbd=1\nspikbd_g2=0\n", "a probe --spikbd firmware"),
                      ("spikbd=1\nspikbd_win=1\n", "spikbd=1 too"), ("spikbd_g2=1\nspikbd_win=1\n", "spikbd_g2=1 too"),
                      ("spikbd_win=0\nspikbd_win=1\n", "conflicting spikbd_win lines"),
                      ("spikbd_win=1\nspikbd_inputs=placeholder\n", "placeholder clocks"), ("model=j293\n", "no spikbd_win line")):
        add_manifest(tmp, body)
        t = Fake()
        rc, out = run(EDK + G4, t, tmp)
        check(rc == 2 and untouched(t), "G4 refused: %s" % why)

    G2P = "spikbd_win=1\nspikbd_refclk_hz=%s\nspikbd_bus_hz=%s\nspikbd_inputs=g2-proven\n"
    add_manifest(tmp, G2P % ("120000000", "8000000"))
    t = Fake()
    rc, out = run(EDK + G4, t, tmp)
    check(rc == 0, "G4 with the clocks of the G2 run (g2-proven) runs: %s" % out[-300:])
    for body, why in ((G2P % ("24000000", "8000000"), "another reference clock"), (G2P % ("120000000", "4000000"), "another bus rate"),
                      ("spikbd_win=1\nspikbd_inputs=g2-proven\n", "no clock lines"),
                      (G2P % ("120000000", "8000000") + "spikbd_bus_hz=4000000\n", "two bus lines"),
                      (G2P % ("120000000", "8000000") + "spikbd_inputs=placeholder\n", "two inputs lines")):
        add_manifest(tmp, body)
        t = Fake()
        rc, out = run(EDK + G4, t, tmp)
        check(rc == 2 and untouched(t), "G4 refused: g2-proven with %s" % why)

    add_manifest(tmp, "spikbd=1\nspikbd_g2=1\nspikbd_win=0\n")
    t = Fake()
    rc, out = run(EDK + POLL, t, tmp)
    check(rc == 0, "G2 with a G2 manifest still runs")

check(wl.build_bootargs(None, None, None, "", spi=("probe", "G1b", 0xf, None)) == "wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf",
      "build_bootargs formats the spi arguments")
check(wl.build_bootargs(None, None, None, "") == "", "build_bootargs without spi is unchanged")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
