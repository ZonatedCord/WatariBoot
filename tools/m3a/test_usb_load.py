#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of the watari-usb G1b loader side: tools/m3a/usb_power.py and `watari-load.py --usb probe` and `--usb host --gate G2` (U-8).
Run: python3 -I tools/m3a/test_usb_load.py   (no device, no m1n1 checkout, nothing downloaded)
Asserts: the power check reads and never writes; the mask; every refusal happens before the first proxy write; the boot arguments are
exactly `wel2.usb=probe wel2.usb.ctl=N wel2.usb.powered=0x7` (probe) or `wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=N wel2.usb.powered=0x7` (host + --gate G2); wel2.usb* in --args and host|dma|gate tokens are refused unless the loader generated them (host needs --gate G2, dma only from a G3 test bundle with --gate G3); D0 sends no wel2
argument; the argument-length guard."""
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
up = load("usb_power_t", "usb_power.py")
ehw2 = up.load_ehw2()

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


def make_bundle(tmp, chain=b"CHAIN"):
    files = {
        "wel2-m1.bin": image(0x100000, b"M1"), "wel2-chain.bin": image(0x100000, chain), "m1guest.bin": image(0x20000, b"GUEST"),
        "j293-minimal.dtb": b"\xd0\x0d\xfe\xed" + struct.pack(">I", 64) + b"\0" * 56,
        "WATARI_M1_EFI.fd": image(0x300000, b"EDK2"),
    }
    for n, d in files.items():
        with open(os.path.join(tmp, n), "wb") as f:
            f.write(d)
    dump = os.path.join(tmp, "fdt_m1_dump")
    with open(dump, "w") as f:
        f.write("#!/bin/sh\necho 'platform m1 (stub)'\ncat \"$(dirname \"$0\")/usable.txt\"\n")
    with open(os.path.join(tmp, "usable.txt"), "w") as f:
        f.write("usable 0 base=0x800000000 size=0x200000000 end=0xa00000000\n")
    os.chmod(dump, 0o755)
    gdump = os.path.join(tmp, "gfdt_dump")
    with open(gdump, "w") as f:
        f.write("#!/bin/sh\necho 'guest tree (stub)'\nexit 0\n")
    os.chmod(gdump, 0o755)
    with open(os.path.join(tmp, "SHA256SUMS"), "w") as f:
        for n in sorted(files):
            f.write("%s  %s\n" % (hashlib.sha256(files[n]).hexdigest(), n))
    return files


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


# ---- usb_power.py ---------------------------------------------------------------------------------------------------------
def addr(name):
    return up.ps_addr(ehw2, name)


check(addr("atc0_usb") == 0x23d280098 and addr("atc1_usb") == 0x23d2800a0, "static PMGR addresses: atc0_usb 0x23d280098, atc1_usb 0x23d2800a0")
check(up.window_const(ehw2, 0, 0) == 0x382280000 and up.window_const(ehw2, 0, 1) == 0x382f00000 and up.window_const(ehw2, 0, 2) == 0x382f80000
      and up.window_const(ehw2, 1, 0) == 0x502280000 and up.window_const(ehw2, 1, 1) == 0x502f00000 and up.window_const(ehw2, 1, 2) == 0x502f80000,
      "ehw2's window constants equal the layer's window table (el2/boot/usb_windows.c)")
check(all(up.static_gate_name(ehw2, c, b) == ("atc%d_usb" % c) for c in (0, 1) for b in (0, 1, 2)), "every block of controller N is gated by atc<N>_usb")

t = Fake()
logs = []
mask, rows = up.check(t, 0, logs.append, ehw2)
check(mask == 7 and [r[2] for r in rows] == [True] * 3, "all gates ACTIVE -> mask 0x7")
check(names(t) == ["ps_read"] * 3 and all(c[1] == 0x23d280098 for c in t.calls), "three READS of the atc0_usb PS register, nothing else")
t = Fake()
t.ps_values = {addr("atc0_usb"): 0x00000044}                         # CLKGATED
mask, rows = up.check(t, 0, logs.append, ehw2)
check(mask == 0 and not any(r[2] for r in rows), "a clock-gated domain: no block is powered")
t = Fake()
t.ps_values = {addr("atc0_usb"): None}
mask, rows = up.check(t, 0, logs.append, ehw2)
check(mask == 0 and "unreadable" in rows[0][3], "an unreadable PS register counts as not powered")
t = Fake()
t.ps_values = {addr("atc0_usb"): 0xf0}                                # ACTUAL = 0xf, target 0: still ACTIVE by ehw2's rule (actual only)
check(up.check(t, 0, logs.append, ehw2)[0] == 7, "the ACTUAL field decides (as ehw2.gate_ok)")
t = Fake()
t.ps_values = {addr("atc0_usb"): 0x44}
check(up.check(t, 1, logs.append, ehw2)[0] == 7, "controller 1 reads atc1_usb, not atc0_usb")
try:
    up.require_all(Fake(), 2, logs.append, ehw2)
    check(False, "controller 2 refused")
except up.PowerError:
    check(True, "controller 2 refused")
t = Fake()
t.ps_values = {addr("atc0_usb"): 0x44}
try:
    up.require_all(t, 0, logs.append, ehw2)
    check(False, "require_all raises when a block is not ACTIVE")
except up.PowerError as e:
    check("not ACTIVE" in str(e) and "dart-usb stream 0" in str(e), "require_all names the blocks that are not ACTIVE")


class FakeAdt:
    """A node with clock-gates and a reg, enough for gate_from_adt / get_reg; the PMGR table is stubbed through ehw2.pmgr_devices."""
    class Node:
        def __init__(self, reg, gates):
            self._properties = {"clock-gates": gates}
            self._reg = reg

        def get_reg(self, i):
            return (self._reg, 0xcd00)

    def __init__(self, reg0, gate_dev):
        self.nodes = {"/arm-io/usb-drd0": FakeAdt.Node(reg0, [gate_dev]), "/arm-io/dart-usb0": FakeAdt.Node(0x382f00000, [gate_dev])}

    def __getitem__(self, p):
        return self.nodes[p]


class AdtFake(Fake):
    def __init__(self, adt):
        super().__init__()
        self.adt = adt


ehw2_stub = up.load_ehw2()
ehw2_stub.pmgr_devices = lambda adt, say: {5: ("ATC0_USB", 0x23d280098), 6: ("OTHER", 0x23d280777)}
t = AdtFake(FakeAdt(0x382280000, 6))                                  # the ADT names a different domain: both must be ACTIVE
t.ps_values = {0x23d280777: 0x44}
mask, rows = up.check(t, 0, logs.append, ehw2_stub)
check(mask == 0, "ADT gate differs from the static one and is not ACTIVE: refused (stricter of the two)")
t = AdtFake(FakeAdt(0x382280000, 5))                                  # the ADT agrees with the static table
mask, rows = up.check(t, 0, logs.append, ehw2_stub)
check(mask == 7 and len(t.calls) == 3, "ADT and static gate agree: one read per block")
t = AdtFake(FakeAdt(0x999990000, 5))
mask, rows = up.check(t, 0, logs.append, ehw2_stub)
check(mask == 6 and "layer's window" in rows[0][3], "ADT reg of usb-drd0 differs from the layer's window: the DWC3 block is refused")

# no write path in usb_power.py or in the target calls it makes
src = open(os.path.join(HERE, "usb_power.py")).read()
check(not any(w in src for w in (".write", "write32", "write64", "set32", "clear32", "mask32", "memcpy")), "usb_power.py has no write call")

# ---- the loader -----------------------------------------------------------------------------------------------------------
with tempfile.TemporaryDirectory() as tmp:
    files = make_bundle(tmp)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]

    t = Fake()
    rc, out = run(EDK + ["--usb", "probe"], t, tmp)
    n = names(t)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and len(ba) == 1, "D2 --usb probe exits 0 and sets the boot arguments once")
    check(ba and "wel2.usb=probe wel2.usb.ctl=0 wel2.usb.powered=0x7" in ba[0][2], "boot arguments carry wel2.usb=probe, ctl 0 and the mask 0x7: %r" % (ba[0][2] if ba else None))
    check(n.count("ps_read") == 3 and max(i for i, x in enumerate(n) if x == "ps_read") < n.index("malloc"),
          "the three power reads come BEFORE the first allocation or write")
    check("USB power check: PASS" in out, "the power check is reported")
    check(ba and ba[0][2].split().index("wel2.usb=probe") > ba[0][2].split().index("wel2.fb=layer" if "wel2.fb=layer" in ba[0][2] else "wel2.gfdt=build"),
          "the usb arguments follow the edk2 arguments")

    t = Fake()
    rc, out = run(EDK + ["--usb", "probe", "--usb-ctl", "1"], t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and ba and "wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x7" in ba[0][2], "--usb-ctl 1 passes ctl 1")

    t = Fake()
    t.ps_values = {addr("atc0_usb"): 0x44}
    rc, out = run(EDK + ["--usb", "probe"], t, tmp)
    check(rc == 2 and "not ACTIVE" in out and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")),
          "an unpowered block: exit 2 before any write, no hand-over")
    t = Fake()
    t.ps_values = {addr("atc0_usb"): 0x44}
    rc, out = run(EDK + ["--usb", "probe", "--usb-ctl", "1"], t, tmp)
    check(rc == 0, "the other controller still works when only controller 0 is gated")

    # gate G2 (U-8): --usb host --gate G2
    t = Fake()
    rc, out = run(EDK + ["--usb", "host", "--gate", "G2"], t, tmp)
    n = names(t)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and len(ba) == 1, "D2 --usb host --gate G2 exits 0 and sets the boot arguments once")
    check(ba and "wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=0 wel2.usb.powered=0x7" in ba[0][2], "host+G2 tokens exactly: %r" % (ba[0][2] if ba else None))
    check(ba and ba[0][2].count("wel2.usb") == 4 and "wel2.usb=probe" not in ba[0][2], "host+G2 sends four wel2.usb tokens, no probe")
    check(n.count("ps_read") == 3 and max(i for i, x in enumerate(n) if x == "ps_read") < n.index("malloc"), "host+G2: the same three power reads BEFORE the first allocation")
    check("USB power check: PASS" in out, "host+G2 reports the power check")
    check(ba and ba[0][2].split().index("wel2.usb=host") > ba[0][2].split().index("wel2.fb=layer" if "wel2.fb=layer" in ba[0][2] else "wel2.gfdt=build"),
          "host+G2: the usb arguments follow the edk2 arguments, as for probe")
    t = Fake()
    rc, out = run(EDK + ["--usb", "host", "--gate", "G2", "--usb-ctl", "1"], t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and ba and "wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb.powered=0x7" in ba[0][2], "host+G2 with --usb-ctl 1")
    t = Fake()
    t.ps_values = {addr("atc0_usb"): 0x44}
    rc, out = run(EDK + ["--usb", "host", "--gate", "G2"], t, tmp)
    check(rc == 2 and "not ACTIVE" in out and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")),
          "host+G2 with an unpowered block: exit 2 before any write")
    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd", "--usb", "host", "--gate", "G2"], t, tmp)
    check(rc == 0 and "kboot_set_chosen" not in names(t) and "kboot_boot" not in names(t) and names(t).count("ps_read") == 3,
          "D0 host+G2: power check, no boot arguments, no jump")
    t = Fake()
    rc, out = run(["--rung", "L3", "--go", "--usb", "host", "--gate", "G2"], t, tmp)
    check(rc == 2 and t.calls == [], "host+G2 without --edk2 is refused")
    for argv, why in ((["--usb", "host"], "host without --gate"), (["--gate", "G2"], "--gate without --usb"),
                      (["--usb", "probe", "--gate", "G2"], "--gate with probe"), (["--usb", "off", "--gate", "G2"], "--gate with --usb off"),
                      (["--usb", "dma"], "dma"), (["--usb", "dma", "--gate", "G2"], "dma with --gate G2")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "%s refused (exit 2), no proxy call at all" % why)
    t = Fake()
    rc, out = run(EDK + ["--usb", "dma"], t, tmp)
    check("G3" in out and "not implemented" in out, "--usb dma names G3")
    check(not any(x in names(t) for x in ("ps_read", "malloc", "kboot_boot")), "a production bundle: --usb dma stops before any proxy call")
    for argv in (["--usb", "host", "--gate", "G3"], ["--usb", "probe", "--gate", "G3"], ["--gate", "G3"],
                 ["--usb", "host", "--gate", "G2", "--usb-dma-type", "noncoherent"], ["--usb-dma-type", "coherent"],
                 ["--args", "wel2.usb.dmatype=coherent"], ["--args", "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x7"]):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "production bundle: %r refused, no proxy call" % (argv,))
    for bad in ("wel2.usb=host", "wel2.usb.gate=G2", "wel2.usb.powered=7", "wel2.usb=host wel2.usb.gate=G2", "wel2.usb=dma"):
        t = Fake()
        rc, out = run(EDK + ["--usb", "host", "--gate", "G2", "--args", bad], t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "--usb host --gate G2 --args %r refused" % bad)
        t = Fake()
        rc, out = run(EDK + ["--usb", "probe", "--args", bad], t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "--usb probe --args %r refused by the scan" % bad)
    for bad in ("wel2.usb=host", "wel2.usb.gate=G2"):
        t = Fake()
        rc, out = run(EDK + ["--usb", "probe", "--args", bad], t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "--usb probe --args %r refused" % bad)
    for bad in ("wel2.hold=1\twel2.usb=host", " wel2.usb=host", "  wel2.usb.gate=G2", "wel2.usb.gateX=1", "wel2.usb=host\twel2.usb.gate=G2"):
        t = Fake()
        rc, out = run(EDK + ["--args", bad], t, tmp)
        check(rc == 2 and t.calls == [], "--args %r (tab / leading space / gateX) refused before any proxy call" % bad)
        t = Fake()
        rc, out = run(EDK + ["--usb", "host", "--gate", "G2", "--args", bad], t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "--usb host --gate G2 --args %r refused" % bad)
    t = Fake()
    rc, out = run(EDK + ["--usb", "host", "--gate", "G2", "--args", "wel2.usb=host"], t, tmp)
    check(rc == 2 and "kboot_boot" not in names(t), "duplicate wel2.usb=host (loader + --args) refused")
    exp = ["wel2.usb=host", "wel2.usb.gate=G2", "wel2.usb.ctl=0", "wel2.usb.powered=0x7"]
    check(wl.check_usb_args(None, " ".join(exp), exp) is None, "check_usb_args: exact expected tokens pass")
    for ba, why in ((" ".join(exp + ["wel2.usb=host"]), "duplicate"), (" ".join(exp[:3]), "missing token"), (" ".join(exp + ["wel2.usb.x=1"]), "extra token")):
        try:
            wl.check_usb_args(None, ba, exp)
            check(False, "check_usb_args sorted-mismatch branch: %s" % why)
        except wl.LoadError as e:
            check("wel2.usb" in str(e), "check_usb_args sorted-mismatch branch refuses: %s" % why)
    t = Fake()
    rc, out = run(EDK + ["--usb", "host", "--gate", "G2", "--args", "wel2.test=" + "x" * 200], t, tmp)
    check(rc == 2 and "255" in out and "kboot_boot" not in names(t), "the length guard applies to host+G2")
    for bad in ("wel2.usb=host", "wel2.usb=dma", "wel2.usb=probe", "wel2.usb.powered=0x7", "wel2.usb.gate=G2", "wel2.usb=probe wel2.usb.powered=0x7",
                "wel2.hold=1 wel2.usb=host wel2.fbshadow=off", "wel2.usbx=1"):
        t = Fake()
        rc, out = run(EDK + ["--args", bad], t, tmp)
        check(rc == 2 and t.calls == [], "--args %r refused before any proxy call" % bad)
        t = Fake()
        rc, out = run(EDK + ["--usb", "probe", "--args", bad], t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "--usb probe --args %r refused" % bad)
    t = Fake()
    rc, out = run(EDK + ["--args", "wel2.usb=host"], t, tmp)
    check("G2" in out or "write modes" in out, "the refusal of wel2.usb=host in --args names the missing gate")

    # --usb needs the EDK2 rungs
    t = Fake()
    rc, out = run(["--rung", "L3", "--go", "--usb", "probe"], t, tmp)
    check(rc == 2 and t.calls == [], "--usb probe without --edk2 is refused")

    # preview D0: the check runs (read-only), no wel2 argument is sent, nothing jumps
    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd", "--usb", "probe"], t, tmp)
    n = names(t)
    check(rc == 0 and "kboot_set_chosen" not in n and "kboot_boot" not in n and n.count("ps_read") == 3, "D0 --usb probe: power check, no boot arguments, no jump")

    # off: the arguments are exactly what they were
    t = Fake()
    rc, out = run(EDK, t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and ba and "usb" not in ba[0][2] and "ps_read" not in names(t), "without --usb nothing about USB is read or sent")

    # the length guard: the layer reads 255 characters
    t = Fake()
    rc, out = run(EDK + ["--usb", "probe", "--args", "wel2.test=" + "x" * 200], t, tmp)
    check(rc == 2 and "255" in out and "kboot_boot" not in names(t), "boot arguments longer than the layer's buffer are refused with --usb probe")
    t = Fake()
    rc, out = run(EDK + ["--args", "wel2.test=" + "x" * 200], t, tmp)
    check(rc == 0, "the length guard applies only to --usb probe (other runs are as before)")

# ---- gate G3: a G3 TEST bundle (its wel2-chain.bin carries the marker of the test build) --------------------------------------
with tempfile.TemporaryDirectory() as tmp:
    files = make_bundle(tmp, chain=b"CHAIN " + wl.USB_G3_MARKER)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]
    DMA = ["--usb", "dma", "--gate", "G3"]

    t = Fake()
    rc, out = run(EDK + DMA, t, tmp)
    n = names(t)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and len(ba) == 1, "G3 test bundle: D2 --usb dma --gate G3 exits 0")
    check(ba and "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=0 wel2.usb.powered=0x7" in ba[0][2] and "dmatype" not in ba[0][2],
          "dma+G3 tokens exactly: %r" % (ba[0][2] if ba else None))
    check(n.count("ps_read") == 3 and max(i for i, x in enumerate(n) if x == "ps_read") < n.index("malloc"), "dma+G3: power reads before the first write")
    t = Fake()
    rc, out = run(EDK + DMA + ["--usb-ctl", "1", "--usb-dma-type", "noncoherent"], t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and ba and "wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.usb.dmatype=noncoherent" in ba[0][2], "dma type and controller 1")
    for argv, why in ((["--usb", "dma"], "no --gate"), (["--usb", "dma", "--gate", "G2"], "--gate G2"), (DMA + ["--args", "wel2.usb=dma"], "--args duplicate"),
                      (DMA + ["--args", "wel2.usb.dmatype=noncoherent"], "--args dmatype")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and not any(x in names(t) for x in ("malloc", "writemem", "kboot_set_chosen", "kboot_boot")), "G3 bundle: %s refused" % why)
    t = Fake()
    t.ps_values = {addr("atc0_usb"): 0x44}
    rc, out = run(EDK + DMA, t, tmp)
    check(rc == 2 and "not ACTIVE" in out and "kboot_boot" not in names(t), "G3 bundle, unpowered block: refused")
    t = Fake()
    rc, out = run(["--rung", "L3", "--go"] + DMA, t, tmp)
    check(rc == 2 and t.calls == [], "dma without --edk2 is refused")
    rd = os.path.join(tmp, "winram.img")
    with open(rd, "wb") as f:
        f.write(b"\0" * (1 << 20))
    with open(rd + ".sha256", "w") as f:
        f.write(hashlib.sha256(b"\0" * (1 << 20)).hexdigest() + "  winram.img\n")
    t = Fake()
    rc, out = run(EDK + DMA + ["--ramdisk", rd], t, tmp)
    check(rc == 2 and "RAM disk" in out and "kboot_boot" not in names(t), "dma with --ramdisk is refused")
    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd"] + DMA, t, tmp)
    check(rc == 0 and "kboot_set_chosen" not in names(t) and "kboot_boot" not in names(t), "D0 preview with dma: checks only, no jump")

# the pure helpers
check(wl.build_bootargs(None, None, None, "", usb=(1, 5)) == "wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x5", "build_bootargs formats the usb arguments")
check(wl.build_bootargs(None, None, None, "", usb=(1, 5, "host", "G2")) == "wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb.powered=0x5", "build_bootargs formats host+G2")
check(wl.build_bootargs(None, None, None, "") == "", "build_bootargs without usb is unchanged")
check(wl.build_bootargs(None, None, None, "", usb=(0, 7, "dma", "G3", None)) == "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=0 wel2.usb.powered=0x7", "build_bootargs formats dma+G3")
check(wl.usb_arg_tokens("a wel2.usb=probe b wel2.usb.ctl=0 wel2.us=3") == ["wel2.usb=probe", "wel2.usb.ctl=0"], "usb_arg_tokens finds the wel2.usb* tokens")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
