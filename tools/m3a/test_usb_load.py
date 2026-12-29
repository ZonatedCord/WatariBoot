#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Host test of the watari-usb G1b loader side: tools/m3a/usb_power.py and `watari-load.py --usb probe` and `--usb host --gate G2` (U-8).
Run: python3 -I tools/m3a/test_usb_load.py   (no device, no m1n1 checkout, nothing downloaded)
Asserts: the power check reads and never writes; the mask; every refusal happens before the first proxy write; the boot arguments are
exactly `wel2.usb=probe wel2.usb.ctl=N wel2.usb.powered=0x7` (probe) or `wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=N wel2.usb.powered=0x7` (host + --gate G2); wel2.usb* in --args and host|dma|gate tokens are refused unless the loader generated them (host needs --gate G2, dma only from a G3 test bundle with --gate G3, or --gate G5 when the firmware manifest says usbboot=1; --repeat N needs --gate G5); D0 sends no wel2
argument; the argument-length guard."""
import contextlib
import hashlib
import importlib.util
import io
import os
import struct
import sys
import tempfile

os.environ.pop("WATARI_HOST_TOOLS", None)      # set on the board by env.sh; the fake bundles here have their own tools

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


def run(argv, target, tmp, ctl="0"):
    # the loader requires --usb-ctl whenever the guest gets the controller; the older cases mean controller 0 (ctl=None: as typed)
    if ctl is not None and "--usb" in argv and argv[argv.index("--usb") + 1] in ("host", "dma") and "--usb-ctl" not in argv:
        argv = argv + ["--usb-ctl", ctl]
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

# ---- gate G5 (U-36): a G3/G5 TEST bundle whose firmware manifest says usbboot=1; --repeat N ------------------------------------
def add_manifest(tmp, text):
    """Write WATARI_M1_EFI.fd.build.txt into the bundle and list it in SHA256SUMS (build-m1-payload.sh does the same)."""
    data = text.encode()
    with open(os.path.join(tmp, "WATARI_M1_EFI.fd.build.txt"), "wb") as f:
        f.write(data)
    lines = [l for l in open(os.path.join(tmp, "SHA256SUMS")) if not l.rstrip().endswith("WATARI_M1_EFI.fd.build.txt")]
    lines.append("%s  WATARI_M1_EFI.fd.build.txt\n" % hashlib.sha256(data).hexdigest())
    with open(os.path.join(tmp, "SHA256SUMS"), "w") as f:
        f.writelines(sorted(lines, key=lambda l: l.split()[1]))


check(wl.manifest_usbboot(b"tag=x\nusbboot=1\n") and not wl.manifest_usbboot(b"tag=x\n") and not wl.manifest_usbboot(b"usbboot=0\n")
      and not wl.manifest_usbboot(b"usbboot=11\n") and not wl.manifest_usbboot(b"usbboot=1\nusbboot=0\n") and not wl.manifest_usbboot(b"# usbboot=1\n"),
      "manifest_usbboot: strictly one line usbboot=1")
# issue 125: the plan output says which DWC3 init order the --usbboot firmware was built with
check("u-boot" in wl.usb_order_line(b"usbboot=1\nusb_order=uboot\n") and " g2 " in wl.usb_order_line(b"usb_order=g2\n"),
      "usb_order_line: uboot and g2")
check("no usb_order" in wl.usb_order_line(b"usbboot=1\n") and "unknown" in wl.usb_order_line(b"usb_order=uboot\nusb_order=g2\n")
      and "unknown" in wl.usb_order_line(b"usb_order=x\n"), "usb_order_line: old manifest, conflicting and bad values say so")
with tempfile.TemporaryDirectory() as tmp:
    files = make_bundle(tmp, chain=b"CHAIN " + wl.USB_G3_MARKER)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]
    G5 = ["--usb", "dma", "--gate", "G5"]

    def sent(t):
        return not (set(names(t)) & {"malloc", "writemem", "kboot_set_chosen", "kboot_boot"})

    # no manifest in the bundle: refused before anything is sent
    t = Fake()
    rc, out = run(EDK + G5, t, tmp)
    check(rc == 2 and "build.txt" in out and sent(t), "G5: no manifest in the bundle: refused")
    for text, why in (("tag=old\n", "manifest without the field (old build)"), ("usbboot=0\n", "usbboot=0"), ("usbboot=true\n", "usbboot=true"),
                      ("usbboot=1\nusbboot=0\n", "conflicting fields")):
        add_manifest(tmp, text)
        t = Fake()
        rc, out = run(EDK + G5, t, tmp)
        check(rc == 2 and "usbboot=1" in out and sent(t), "G5 refused: %s" % why)
    add_manifest(tmp, "tag=u36\nusbboot=1\nusbwrite=0\nusb_order=uboot\n")
    t = Fake()
    rc, out = run(EDK + G5, t, tmp)
    ba = [c for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and len(ba) == 1 and "wel2.usb=dma wel2.usb.gate=G5 wel2.usb.ctl=0 wel2.usb.powered=0x7" in ba[0][2],
          "G5 + usbboot=1 manifest: exit 0, tokens: %r" % (ba[0][2] if ba else None))
    check("USB init order: u-boot" in out, "G5 plan output names the DWC3 init order of the firmware")
    # the controller is never a default when the guest gets it, and never the one the m1n1 proxy is on
    for argv in (G5, ["--usb", "host", "--gate", "G2"]):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp, ctl=None)
        check(rc == 2 and "--usb-ctl" in out and not t.calls, "%s without --usb-ctl: refused, nothing sent" % argv[1])
    for ctl, proxy, ok in (("0", 0, False), ("1", 1, False), ("1", 0, True), ("0", None, True)):
        t = Fake()
        t.proxy_ctl = proxy
        rc, out = run(EDK + G5 + ["--usb-ctl", ctl], t, tmp)
        check((rc == 0 and "kboot_boot" in names(t)) if ok else (rc == 2 and "proxy" in out and sent(t)),
              "--usb-ctl %s with the proxy on %s: %s" % (ctl, proxy, "accepted" if ok else "refused, nothing sent"))
    check(names(t).count("ps_read") == 3 and max(i for i, x in enumerate(names(t)) if x == "ps_read") < names(t).index("malloc"),
          "G5: power reads before the first write")
    t = Fake()
    rc, out = run(EDK + ["--usb", "dma", "--gate", "G3"], t, tmp)
    check(rc == 2 and "usbboot=1" in out and not t.calls, "G3 with the same usbboot=1 bundle: refused, nothing sent")
    for argv, why in ((["--usb", "dma"], "no --gate"), (["--usb", "host", "--gate", "G5"], "host + G5"), (["--usb", "probe", "--gate", "G5"], "probe + G5"),
                      (["--gate", "G5"], "G5 alone"), (G5 + ["--args", "wel2.usb.gate=G5"], "--args token"),
                      (G5 + ["--spi", "poll"], "G5 with --spi")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and sent(t), "G5 bundle: %s refused" % why)
    t = Fake()
    rc, out = run(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd"] + G5, t, tmp)
    check(rc == 0 and "kboot_boot" not in names(t) and "kboot_set_chosen" not in names(t), "G5 D0 preview: checks only, no jump")
    # a production bundle (no test marker) with a usbboot=1 manifest is still refused
    with tempfile.TemporaryDirectory() as tmp2:
        make_bundle(tmp2, chain=b"CHAIN")
        add_manifest(tmp2, "usbboot=1\nusbwrite=0\n")
        t = Fake()
        rc, out = run(EDK + G5, t, tmp2)
        check(rc == 2 and "test build" in out and sent(t), "G5: production layer refused even with usbboot=1")

    # --- --repeat N --------------------------------------------------------------------------------------------------
    def run_rep(argv, factory):
        out = io.StringIO()
        if "--usb" in argv and "--usb-ctl" not in argv:
            argv = argv + ["--usb-ctl", "0"]
        with contextlib.redirect_stdout(out):
            rc = wl.main(["--bundle", tmp, "--out", os.path.join(tmp, "out"), "--fdt-dump", os.path.join(tmp, "fdt_m1_dump"),
                          "--gfdt-dump", os.path.join(tmp, "gfdt_dump")] + argv, target=Fake(), target_factory=factory)
        return rc, out.getvalue()

    made = []

    def factory(i):
        t = Fake()
        made.append(t)
        return t

    rc, out = run_rep(EDK + G5 + ["--repeat", "3"], factory)
    sets = [c[2] for t in made for c in t.calls if c[0] == "kboot_set_chosen"]
    check(rc == 0 and len(made) == 3 and all(names(t).count("kboot_boot") == 1 for t in made) and "3 identical pushes" in out, "repeat 3: three pushes, three jumps, exit 0")
    strip = lambda b: [x for x in b.split() if x.startswith("wel2.usb")]
    check(len(sets) == 3 and strip(sets[0]) == strip(sets[1]) == strip(sets[2]), "repeat 3: identical wel2.usb tokens on every push")
    writes = [[c for c in t.calls if c[0] == "writemem" or c[0] == "write"] for t in made]
    check(len({tuple(c[1:] for c in w) for w in writes}) == 1,
          "repeat 3: the same data written on every push")
    # bounds
    for n in ("0", "-1", str(wl.REPEAT_MAX + 1), "100"):
        made.clear()
        rc, out = run_rep(EDK + G5 + ["--repeat", n], factory)
        check(rc == 2 and not made and "--repeat must be" in out, "repeat %s: refused, no target used" % n)
    rc, out = run_rep(EDK + G5 + ["--repeat", str(wl.REPEAT_MAX)], factory)
    check(rc == 0 and len(made) == wl.REPEAT_MAX, "repeat %d (the maximum) is allowed" % wl.REPEAT_MAX)
    # gate required
    for argv, why in ((["--usb", "dma", "--gate", "G3"], "G3"), (["--usb", "host", "--gate", "G2"], "G2"), ([], "no gate"), (["--usb", "dma"], "dma, no gate")):
        made.clear()
        rc, out = run_rep(EDK + argv + ["--repeat", "2"], factory)
        check(rc == 2 and not made and "--gate G5" in out, "repeat 2 without G5 (%s): refused before any push" % why)
    made.clear()
    rc, out = run_rep(["--rung", "D0", "--edk2", "WATARI_M1_EFI.fd"] + G5 + ["--repeat", "2"], factory)
    check(rc == 2 and not made, "repeat 2 on the D0 preview: refused")
    # repeat 1 is the old single run
    made.clear()
    rc, out = run_rep(EDK + G5 + ["--repeat", "1"], factory)
    check(rc == 0 and len(made) == 0, "repeat 1 does not use the factory (single run on the given target)")
    # stop on the first failure
    class Failing(Fake):
        def prepare_dt(self, addr):
            self.calls.append(("kboot_prepare_dt", addr))
            return 1

    made.clear()

    def factory_fail(i):
        t = Failing() if i == 2 else Fake()
        made.append(t)
        return t

    rc, out = run_rep(EDK + G5 + ["--repeat", "4"], factory_fail)
    check(rc == 1 and len(made) == 2 and "push 2 of 4 failed" in out and "kboot_boot" not in names(made[1]), "repeat 4: stops at the first failure (push 2), no push 3")
    # a refusal inside the second push stops too (not ACTIVE block)
    made.clear()

    def factory_unpowered(i):
        t = Fake()
        if i == 2:
            t.ps_values = {addr("atc0_usb"): 0x44}
        made.append(t)
        return t

    rc, out = run_rep(EDK + G5 + ["--repeat", "3"], factory_unpowered)
    check(rc == 2 and len(made) == 2 and "kboot_boot" not in names(made[1]), "repeat 3: a refusal on push 2 stops the run")
    # a different payload on push 2 stops the run
    made.clear()

    def factory_changed(i):
        t = Fake()
        if i == 2:
            new = image(0x300000, b"EDK2-CHANGED")
            with open(os.path.join(tmp, "WATARI_M1_EFI.fd"), "wb") as f:
                f.write(new)
            lines = [l for l in open(os.path.join(tmp, "SHA256SUMS")) if not l.rstrip().endswith(" WATARI_M1_EFI.fd")]
            lines.append("%s  WATARI_M1_EFI.fd\n" % hashlib.sha256(new).hexdigest())
            with open(os.path.join(tmp, "SHA256SUMS"), "w") as f:
                f.writelines(lines)
        made.append(t)
        return t

    rc, out = run_rep(EDK + G5 + ["--repeat", "3"], factory_changed)
    check(rc == 1 and len(made) == 2 and "different payload" in out, "repeat 3: a payload that differs from push 1 stops the run")
    check(not ({"malloc", "writemem", "kboot_set_chosen", "kboot_prepare_dt", "kboot_boot"} & set(names(made[1]))),
          "repeat 3: the differing push 2 wrote nothing and did not jump")
    # G3 must never run a usbboot firmware
    G3 = ["--usb", "dma", "--gate", "G3"]
    for text, why in (("tag=x\nusbboot=1\n", "usbboot=1"), ("usbboot=0\nusbboot=1\n", "conflicting fields")):
        add_manifest(tmp, text)
        t = Fake()
        rc, out = run(EDK + G3, t, tmp)
        check(rc == 2 and "usbboot=1" in out and not t.calls, "G3 refused, nothing sent: %s" % why)
        try:
            wl.prevalidate(wl.parse_args(["--bundle", tmp] + EDK + G3))
            check(False, "prevalidate: G3 + %s refused" % why)
        except wl.LoadError as e:
            check(e.code == 2 and "usbboot=1" in str(e), "prevalidate: G3 + %s refused before connect" % why)
    for text, why in (("tag=usbg3\nusbboot=0\n", "usbboot=0"), ("tag=old\n", "manifest without the field")):
        add_manifest(tmp, text)
        t = Fake()
        rc, out = run(EDK + G3, t, tmp)
        check(rc == 0 and "kboot_boot" in names(t), "G3 still accepted: %s" % why)

    # U-38: the --usbwrite firmware (it WRITES to the disk) needs --gate G5 AND --allow-usb-write; the flag runs with no other firmware
    FLAG = ["--allow-usb-write"]
    add_manifest(tmp, "usbboot=1\nusbwrite=1\n")
    t = Fake()
    rc, out = run(EDK + G5 + FLAG, t, tmp)
    check(rc == 0 and "kboot_boot" in names(t), "usbwrite=1 with G5 + --allow-usb-write: accepted")
    for argv, why in ((G5, "G5 without the flag"), (["--usb", "dma", "--gate", "G3"], "G3"), (["--usb", "dma", "--gate", "G3"] + FLAG, "G3 with the flag"),
                      (["--usb", "host", "--gate", "G2"], "G2"), (["--usb", "host", "--gate", "G2"] + FLAG, "G2 with the flag"),
                      ([], "no --usb (the G4 plain boot)"), (FLAG, "no --usb with the flag"), (["--usb", "probe", "--gate", "G1b"], "G1b"),
                      (G5 + FLAG + ["--repeat", "2"], "--repeat 2")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and sent(t), "usbwrite=1 refused: %s" % why)
    for argv, why in ((G5, "G5"), ([], "no --usb")):
        try:
            wl.prevalidate(wl.parse_args(["--bundle", tmp] + EDK + argv))
            check(False, "prevalidate: usbwrite=1 without the flag refused (%s)" % why)
        except wl.LoadError as e:
            check(e.code == 2 and "usbwrite=1" in str(e), "prevalidate: usbwrite=1 without the flag refused before connect (%s)" % why)
    for text, why in (("usbboot=1\n", "usbwrite line missing"), ("usbboot=1\nusbwrite=0\n", "usbwrite=0"),
                      ("usbboot=1\nusbwrite=1\nusbwrite=0\n", "conflicting fields")):
        add_manifest(tmp, text)
        t = Fake()
        rc, out = run(EDK + G5 + FLAG, t, tmp)
        check(rc == 2 and sent(t), "--allow-usb-write refused: %s" % why)
    for text, why in (("usbboot=1\n", "missing"), ("usbboot=1\nusbwrite=0\nusbwrite=0\n", "duplicate"), ("usbboot=1\nusbwrite=yes\n", "garbage"),
                      ("usbboot=1\nusbwrite=\n", "empty")):
        add_manifest(tmp, text)
        t = Fake()
        rc, out = run(EDK + G5, t, tmp)
        check(rc == 2 and "exactly one usbwrite" in out and sent(t), "G5 refused, nothing sent: usbwrite %s" % why)
        try:
            wl.prevalidate(wl.parse_args(["--bundle", tmp] + EDK + G5))
            check(False, "prevalidate: usbwrite %s refused" % why)
        except wl.LoadError as e:
            check(e.code == 2 and "exactly one usbwrite" in str(e), "prevalidate: usbwrite %s refused before connect" % why)
    add_manifest(tmp, "usbboot=1\nusbwrite=1\nusbwrite=0\n")
    t = Fake()
    rc, out = run(EDK + G5, t, tmp)
    check(rc == 2 and sent(t), "conflicting usbwrite fields without the flag: refused (fail closed)")
    add_manifest(tmp, "usbboot=1\nusbwrite=0\n")
    t = Fake()
    rc, out = run(EDK + G5, t, tmp)
    check(rc == 0, "usbwrite=0: G5 unchanged")
    os.remove(os.path.join(tmp, "WATARI_M1_EFI.fd.build.txt"))
    lines = [l for l in open(os.path.join(tmp, "SHA256SUMS")) if not l.rstrip().endswith("build.txt")]
    open(os.path.join(tmp, "SHA256SUMS"), "w").writelines(lines)
    t = Fake()
    rc, out = run(EDK + FLAG, t, tmp)
    check(rc == 2 and sent(t), "--allow-usb-write with no manifest: refused")
    add_manifest(tmp, "usbboot=1\nusbwrite=0\n")
    # prevalidate (before connect): the G5 manifest is checked without a device
    add_manifest(tmp, "usbboot=0\n")
    pa = wl.parse_args(["--bundle", tmp] + EDK + G5)
    try:
        wl.prevalidate(pa)
        check(False, "prevalidate: usbboot=0 manifest refused")
    except wl.LoadError as e:
        check(e.code == 2 and "usbboot=1" in str(e), "prevalidate: usbboot=0 manifest refused before connect")
    add_manifest(tmp, "usbboot=1\nusbwrite=0\n")
    try:
        wl.prevalidate(pa)
        check(True, "prevalidate: usbboot=1 manifest passes")
    except wl.LoadError as e:
        check(False, "prevalidate: usbboot=1 manifest passes (%s)" % e)

# ---- the G3 ladder firmware (usbg3_ladder=1): controller 1 given explicitly, rung and PHY options --------------------------------
class LadderAdt:
    """usb-drd1 with its reg list (reg[3] = the pipehandler) and atc-phy1 covering the USB2 PHY; gates resolve to nothing extra."""
    class Node:
        def __init__(self, regs):
            self.regs = regs
            self._properties = {"reg": regs, "clock-gates": [1]}

        def get_reg(self, i):
            return self.regs[i]

    def __init__(self, pipe=0x502a84000, pipe_size=0x4000, phy=(0x502a90000, 0x4000)):
        self.nodes = {"/arm-io/usb-drd1": self.Node([(0x502280000, 0xcd00), (0, 4), (0, 4), (pipe, pipe_size)]),
                      "/arm-io/atc-phy1": self.Node([phy] if phy else []), "/arm-io/dart-usb1": self.Node([])}

    def __getitem__(self, k):
        return self.nodes[k]


chain = b"CHAIN " + wl.USB_G3_MARKER + b" " + wl.USB_LADDER_MARKER
with tempfile.TemporaryDirectory() as tmp:
    files = make_bundle(tmp, chain=chain)
    EDK = ["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp"]
    G3 = ["--usb", "dma", "--gate", "G3"]
    C1 = G3 + ["--usb-ctl", "1"]
    PHY = ["--usb-phy-host", "--confirm-usb-phy-write"]
    BASE = "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=1 wel2.usb.powered=0x7"
    add_manifest(tmp, "usbg3=1\nusbg3_ladder=1\nusbboot=0\n")

    def bootarg(t):
        return [c for c in t.calls if c[0] == "kboot_set_chosen"][0][2]

    for argv, want in ((C1, BASE + " wel2.usb.rung=all"), (C1 + ["--usb-rung", "A"], BASE + " wel2.usb.rung=A"),
                       (C1 + ["--usb-rung", "B"], BASE + " wel2.usb.rung=B")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 0 and want in bootarg(t) and "wel2.usb.phy" not in bootarg(t) and "LADDER BUILD" in out,
              "ladder %r: exit 0, %r, no PHY token, the plan says ladder build" % (argv[4:], want))
    for argv, why in ((G3, "no --usb-ctl"), (G3 + ["--usb-ctl", "0"], "--usb-ctl 0"), (["--usb", "dma", "--gate", "G5", "--usb-ctl", "1"], "G5"),
                      (C1 + ["--usb-phy-host"], "PHY without its confirmation"), (C1 + ["--confirm-usb-phy-write"], "confirmation alone"),
                      (C1 + ["--usb-rung", "C"], "rung C without the PHY option"), (C1 + ["--usb-rung", "A"] + PHY, "PHY with rung A"),
                      (C1 + ["--usb-rung", "B"] + PHY, "PHY with rung B"), (C1 + ["--args", "wel2.usb.phy=host"], "token in --args"),
                      (C1 + ["--args", "wel2.usb.rung=C"], "rung token in --args")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "ladder: %s refused, no proxy call (rc=%d)" % (why, rc))
    # rung C: the PHY power check, on a dry-run target without an ADT it is the static gates; on a real target it needs the ADT
    t = Fake()
    rc, out = run(EDK + C1 + PHY, t, tmp)
    check(rc == 2 and "no ADT" in out and not (set(names(t)) & {"malloc", "writemem", "kboot_set_chosen", "kboot_boot"}),
          "PHY on a real target without an ADT: refused before the first write")
    real = up.load_ehw2
    for kw, ok, why in (({}, True, "good ADT"), ({"pipe": 0x502a80000}, False, "wrong pipehandler address"),
                        ({"pipe_size": 0x20}, False, "pipehandler too small"), ({"phy": None}, False, "PHY not covered")):
        t = Fake()
        t.adt = LadderAdt(**kw)
        logs = []
        e2 = up.load_ehw2()
        e2.pmgr_devices = lambda adt, say=None: {}
        e2.resolve_node_gates = lambda devs, ids, skipped=None: ([], "")
        try:
            up.require_phy(t, logs.append, e2)
            check(ok, "require_phy: %s passes" % why)
        except up.PowerError as e:
            check(not ok, "require_phy: %s refused (%s)" % (why, str(e)[:90]))
        check(all(c[0] == "ps_read" for c in t.calls), "require_phy (%s) only reads" % why)
    for name in ("atc1_common", "atc1_usb", "atc1_usb_aon"):
        t = Fake()
        t.adt = LadderAdt()
        t.ps_values = {addr(name): 0x44}
        try:
            up.require_phy(t, [].append, e2)
            check(False, "require_phy: %s not ACTIVE refused" % name)
        except up.PowerError as e:
            check(name in str(e), "require_phy: %s not ACTIVE refused" % name)
    t = Fake()
    t.dry_run = True
    rc, out = run(EDK + C1 + PHY + ["--usb-rung", "C"], t, tmp)
    check(rc == 0 and BASE + " wel2.usb.rung=C wel2.usb.phy=host" in bootarg(t), "rung C with PHY + confirmation: the two tokens (rc=%d)" % rc)
    for bad, why in (("usbg3=1\nusbg3_ladder=1\nusbg3_ladder=0\n", "conflicting ladder lines"), ("usbg3_ladder=1\n", "no usbg3=1"),
                     ("usbg3=1\nusbg3_ladder=1\nusbboot=1\n", "usbboot=1")):
        add_manifest(tmp, bad)
        t = Fake()
        rc, out = run(EDK + C1, t, tmp)
        check(rc == 2 and not (set(names(t)) & {"malloc", "writemem", "kboot_set_chosen", "kboot_boot"}), "manifest with %s: refused" % why)
    add_manifest(tmp, "usbg3=1\nusbg3_ladder=0\n")
    for argv in (["--usb-rung", "A"], PHY):
        t = Fake()
        rc, out = run(EDK + C1 + argv, t, tmp)
        check(rc == 2 and t.calls == [], "plain G3 firmware: %r refused" % argv)
    t = Fake()
    rc, out = run(EDK + G3, t, tmp)
    check(rc == 0 and "wel2.usb.ctl=0 wel2.usb.powered=0x7" in bootarg(t) and "rung" not in bootarg(t), "plain G3 firmware: tokens as before")
    add_manifest(tmp, "usbg3=1\nusbg3_ladder=1\nusbboot=0\n")
    for argv, why in (([], "no --usb"), (["--usb", "probe"], "--usb probe"), (["--usb", "host", "--gate", "G2"], "--usb host G2"),
                      (["--usb", "dma", "--gate", "G5", "--usb-ctl", "1"], "--usb dma G5")):
        t = Fake()
        rc, out = run(EDK + argv, t, tmp)
        check(rc == 2 and t.calls == [], "ladder firmware under %s: refused, no proxy call (rc=%d)" % (why, rc))
        try:
            wl.prevalidate(wl.parse_args(["--bundle", tmp] + EDK + argv))
            check(False, "prevalidate: ladder firmware under %s refused" % why)
        except wl.LoadError as e:
            check(e.code == 2 and ("ladder" in str(e) or "usbboot" in str(e)), "prevalidate: ladder firmware under %s refused" % why)
    pa = wl.parse_args(["--bundle", tmp] + EDK + G3)
    add_manifest(tmp, "usbg3=1\nusbg3_ladder=1\n")
    try:
        wl.prevalidate(pa)
        check(False, "prevalidate: ladder firmware without --usb-ctl 1 refused")
    except wl.LoadError as e:
        check(e.code == 2 and "--usb-ctl 1" in str(e), "prevalidate: ladder firmware without --usb-ctl 1 refused before connect")

with tempfile.TemporaryDirectory() as tmp:
    make_bundle(tmp, chain=b"CHAIN " + wl.USB_G3_MARKER)              # a G3 layer that predates the ladder
    add_manifest(tmp, "usbg3=1\nusbg3_ladder=1\n")
    t = Fake()
    rc, out = run(["--rung", "D2", "--edk2", "WATARI_M1_EFI.fd", "--go", "--no-smp", "--usb", "dma", "--gate", "G3", "--usb-ctl", "1"], t, tmp)
    check(rc == 2 and "older" in out and not (set(names(t)) & {"malloc", "writemem", "kboot_boot"}), "a layer without the ladder tokens: refused")

# the pure helpers
check(wl.build_bootargs(None, None, None, "", usb=(1, 5)) == "wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x5", "build_bootargs formats the usb arguments")
check(wl.build_bootargs(None, None, None, "", usb=(1, 5, "host", "G2")) == "wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb.powered=0x5", "build_bootargs formats host+G2")
check(wl.build_bootargs(None, None, None, "") == "", "build_bootargs without usb is unchanged")
check(wl.build_bootargs(None, None, None, "", usb=(0, 7, "dma", "G3", None)) == "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=0 wel2.usb.powered=0x7", "build_bootargs formats dma+G3")
check(wl.usb_arg_tokens("a wel2.usb=probe b wel2.usb.ctl=0 wel2.us=3") == ["wel2.usb=probe", "wel2.usb.ctl=0"], "usb_arg_tokens finds the wel2.usb* tokens")

print("\n%s" % ("ALL PASSED" if not FAILED else "%d FAILED" % len(FAILED)))
sys.exit(1 if FAILED else 0)
