#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of tools/check-dsdt-spikbd.py. Run: python3 -I tools/test_check_dsdt_spikbd.py

The good table is the template of edk2-apple/WatariM1Pkg/AcpiTables/WatariSpiKbdSsdt.asl.template filled with the values of the layer's node
for `wel2.spi=poll` (windows of el2/boot/spi_windows.c, pins 195 and 13). Each broken variant changes one thing."""
import importlib.util
import os
import re
import shutil
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("chk", os.path.join(HERE, "check-dsdt-spikbd.py"))
chk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(chk)

TEMPLATE = os.path.join(HERE, "..", "edk2-apple", "WatariM1Pkg", "AcpiTables", "WatariSpiKbdSsdt.asl.template")
WINS = [(0x23510C000, 0x4000), (0x23C100000, 0x4000), (0x23D1F0000, 0x4000)]
IRQ = "        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { %d }"
LAYOUT = '          Package () { "wsh,layout", 0x2A },'


def template():
    with open(TEMPLATE, encoding="utf-8") as fh:
        return fh.read()


def fill(irqs=(), layout=False, wins=WINS, regmap="v1", enable=195, ready=13, ref=120000000, bus=8000000, enres=1, rdyres=2):
    t = re.sub(r"/\*.*?\*/", "", template(), count=1, flags=re.S)       # without the header comment: the variants edit the table only
    vals = {"REGMAP": regmap, "ENABLE_PIN": str(enable), "READY_PIN": str(ready),
            "REF_CLK_HZ": str(ref), "BUS_HZ": str(bus), "ENABLE_RES": str(enres), "READY_RES": str(rdyres),
            "INTERRUPTS": "\n".join(IRQ % n for n in irqs), "LAYOUT_PROP": LAYOUT if layout else ""}
    for tag, (b, l) in zip(("SPI3", "AP", "NUB"), wins):
        vals[tag + "_BASE"] = "0x%X" % b
        vals[tag + "_END"] = "0x%X" % (b + l - 1)
        vals[tag + "_LEN"] = "0x%X" % l
    for k, v in vals.items():
        t = t.replace("@@%s@@" % k, v)
    return t


def run(text, **kw):
    return chk.check(text, **kw)


class TestGood(unittest.TestCase):
    def test_filled_template_passes_with_all_expectations(self):
        self.assertEqual(run(fill(), wins=WINS, gsivs=[], pins=(195, 13), regmap="v1", layout=None), [])

    def test_with_layout_and_two_interrupts(self):
        t = fill(irqs=(649, 650), layout=True)
        self.assertEqual(run(t, wins=WINS, gsivs=[649, 650], pins=(195, 13), regmap="v1", layout=0x2A), [])

    def test_one_interrupt(self):
        self.assertEqual(run(fill(irqs=(649,)), gsivs=[649]), [])

    def test_structural_only(self):
        self.assertEqual(run(fill()), [])

    def test_comments_are_ignored(self):
        self.assertEqual(run(fill() + "\n// Device (XXXX) _DMA\n/* Memory32Fixed (ReadWrite, 0x23510C000, 0x4000) */"), [])


class TestBroken(unittest.TestCase):
    def has(self, findings, needle):
        self.assertTrue(any(needle in x for x in findings), "%r not in %r" % (needle, findings))

    # the four rules of the task
    def test_memory32fixed_above_4gb(self):
        t = re.sub(r"QWordMemory \(ResourceConsumer.*?, , , \)", "Memory32Fixed (ReadWrite, 0x23510C000, 0x4000)", fill(), count=1, flags=re.S)
        f = run(t)
        self.has(f, "Memory32Fixed cannot hold a base above 4 GB")
        self.has(f, "Memory32Fixed is not allowed")

    def test_missing_hid(self):
        self.has(run(fill().replace('Name (_HID, "WBHI0001")', "")), "_HID missing")

    def test_wrong_hid(self):
        self.has(run(fill().replace("WBHI0001", "PNP0D10")), "_HID")

    def test_second_device(self):
        t = fill().replace("    Device (SKBD)", "    Device (XXXX)\n    {\n      Name (_HID, \"WBHI0001\")\n    }\n    Device (SKBD)")
        self.has(run(t), "exactly one Device, found 2")

    def test_resource_not_in_fdt_node(self):
        other = [WINS[0], (0x23C108000, 0x4000), WINS[2]]
        f = run(fill(wins=other), wins=WINS)
        self.has(f, "window 0x23c108000+0x4000 is not in the FDT node")
        self.has(f, "FDT window 0x23c100000+0x4000 is missing")

    def test_interrupt_not_in_fdt_node(self):
        self.has(run(fill(irqs=(649,)), gsivs=[]), "differ from the FDT node's watari,gsiv")
        self.has(run(fill(irqs=()), gsivs=[649]), "differ")
        self.has(run(fill(irqs=(650,)), gsivs=[649]), "differ")

    def test_pins_regmap_layout_not_in_fdt_node(self):
        self.has(run(fill(), pins=(13, 195)), "pins")
        self.has(run(fill(regmap="v1"), regmap="v2"), "differs from the FDT node")
        self.has(run(fill(), layout=7), "wsh,layout")
        self.has(run(fill(layout=True), layout=None), "no layout")

    # window rules
    def test_two_windows_or_four(self):
        t = fill()
        a = t.index("        QWordMemory")
        b = t.index("        QWordMemory", a + 5)
        self.has(run(t[:a] + t[b:]), "exactly 3 memory windows, found 2")
        four = t[:a] + t[a:b] * 2 + t[b:]
        self.has(run(four), "found 4")
        self.has(run(four), "overlaps")

    def test_window_fields(self):
        self.has(run(fill(wins=[(0x23510C000, 0x8000), WINS[1], WINS[2]])), "length 0x8000")
        self.has(run(fill(wins=[(0x23510C100, 0x4000), WINS[1], WINS[2]])), "16 KB aligned")
        self.has(run(fill(wins=[(0x10000, 0x4000), WINS[1], WINS[2]])), "below 4 GB")
        self.has(run(fill().replace("NonCacheable", "Cacheable")), "type flags")
        self.has(run(fill().replace("ReadWrite", "ReadOnly", 1)), "type flags")
        self.has(run(fill().replace("PosDecode", "SubDecode", 1)), "window flags")
        self.has(run(fill().replace("ResourceConsumer", "ResourceProducer", 1)), "window flags")
        self.has(run(fill().replace("0x23510FFFF", "0x23510FFFE")), "end")
        self.has(run(fill().replace("0x0, 0x23510C000", "0x1, 0x23510C000")), "granularity")

    def test_overlap(self):
        self.has(run(fill(wins=[WINS[0], WINS[0], WINS[2]])), "overlaps")

    # interrupts
    def test_interrupt_rules(self):
        self.has(run(fill(irqs=(649,)).replace("Level", "Edge")), "Interrupt flags")
        self.has(run(fill(irqs=(649,)).replace("ActiveHigh", "ActiveLow")), "Interrupt flags")
        self.has(run(fill(irqs=(649,)).replace("Exclusive", "Shared")), "Interrupt flags")
        self.has(run(fill(irqs=(649,)).replace("ResourceConsumer, Level", "ResourceProducer, Level")), "Interrupt flags")
        self.has(run(fill(irqs=(649, 649))), "listed twice")
        self.has(run(fill(irqs=(649, 650, 651))), "at most 2")
        self.has(run(fill(irqs=(31,))), "outside the GIC SPI range")
        self.has(run(fill(irqs=(1020,))), "outside the GIC SPI range")
        self.has(run(fill(irqs=(649,)).replace("{ 649 }", "{ 649, 650 }")), "exactly one number")

    # device objects
    def test_forbidden_and_unknown_objects(self):
        for obj in ("_DMA", "_CCA", "_PRW", "_PS0", "_PS3", "_PSC", "_PR0", "_DSM", "_CID", "_ADR"):
            t = fill().replace('      Name (_UID, 0)', '      Name (_UID, 0)\n      Name (%s, 0)' % obj)
            f = run(t)
            self.has(f, "forbidden object %s" % obj)
            self.has(f, "unexpected object %s" % obj)
        self.has(run(fill().replace('      Name (_UID, 0)', '      Name (_UID, 0)\n      Name (_XYZ, 0)')), "unexpected object _XYZ")

    def test_uid_sta_crs(self):
        self.has(run(fill().replace("Name (_UID, 0)", "Name (_UID, 1)")), "_UID must be 0")
        self.has(run(fill().replace("Return (0x0F)", "Return (0x0B)")), "_STA must return 0x0F")
        self.has(run(fill().replace("Return (0x0F)", "Return (0x00)")), "_STA must return 0x0F")
        t = fill()
        self.has(run(t.replace('      Name (_DSD', '      Name (_CRS, ResourceTemplate () { })\n      Name (_DSD')), "exactly one _CRS")

    def test_unexpected_descriptor(self):
        t = fill(irqs=(649,)).replace(IRQ % 649, (IRQ % 649) + "\n        GpioInt (Level, ActiveHigh, Exclusive, PullNone, 0, \"\\\\_SB.GPIO\") { 0 }")
        t = t.replace("GpioInt", "Register (SystemMemory, 32, 0, 0x1000)")
        self.has(run(t), "unexpected")

    # _DSD
    def test_dsd_rules(self):
        self.has(run(fill().replace("daffd814-6eba-4d8c-8a91-bc9bbf4aa301", "11111111-6eba-4d8c-8a91-bc9bbf4aa301")), "UUID")
        self.has(run(fill().replace('"wsh,regmap"', '"wsh,regmop"')), "unknown _DSD property")
        self.has(run(fill().replace('"wsh,regmap"', '"wsh,regmop"')), "'wsh,regmap' missing")
        dup = fill().replace('          Package () { "wsh,ready-pin"', '          Package () { "wsh,enable-pin", 5 },\n          Package () { "wsh,ready-pin"')
        self.has(run(dup), "listed twice")
        self.has(run(fill(regmap="v2")), "wsh,regmap")
        self.has(run(fill(enable=512)), "below 512")
        self.has(run(fill(ready=195)), "same")
        self.has(run(fill(layout=True).replace("0x2A", '"x"')), "wsh,layout")
        self.has(run(fill().replace('"wsh,enable-pin", 195', '"wsh,enable-pin", "195"')), "enable-pin")
        self.has(run(fill().replace("Name (_DSD", "Name (_DSX")), "_DSD missing")

    def test_driver_properties(self):
        for n in ("wsh,mode", "wsh,ref-clk-hz", "wsh,bus-hz", "wsh,enable-res", "wsh,ready-res"):
            self.has(run(fill().replace('"%s"' % n, '"wsh,x"')), "%r missing" % n)
        for bad in ('"irq"', '"probe"', '1'):
            self.has(run(fill().replace('"wsh,mode", "poll"', '"wsh,mode", %s' % bad)), "wsh,mode")
        self.has(run(fill(ref=0)), "wsh,ref-clk-hz")
        self.has(run(fill(bus=0)), "wsh,bus-hz")
        self.has(run(fill(ref=1 << 32)), "wsh,ref-clk-hz")
        self.has(run(fill(enres=0)), "wsh,enable-res")
        self.has(run(fill(rdyres=3)), "wsh,ready-res")
        self.has(run(fill(enres=2)), "same memory resource")

    def test_names_are_those_the_driver_reads(self):
        with open(os.path.join(HERE, "..", "drivers", "windows", "WatariSpiHid", "wshdrv_glue.c"), encoding="utf-8") as fh:
            read = re.findall(r's_eq\(name, "(wsh,[^"]+)"\)', fh.read())
        self.assertEqual(sorted(read), sorted(chk.PROPS_ALLOWED))

    def test_leftover_placeholder(self):
        self.has(run(template()), "leftover placeholder")
        self.has(run(fill().replace("0x0F", "@@STA@@")), "leftover placeholder @@STA@@")


class TestBufferForm(unittest.TestCase):
    """The decompiled shape: _CRS as a Buffer of bytes (the form iasl -d prints), decoded descriptor by descriptor."""

    def qword(self, base, ln=0x4000, gen=0x0D, tf=0x01):
        return bytes([0x8A, 43, 0, 0, gen, tf]) + (0).to_bytes(8, "little") + base.to_bytes(8, "little") + (base + ln - 1).to_bytes(8, "little") + \
            (0).to_bytes(8, "little") + ln.to_bytes(8, "little")

    def irq(self, n, flags=0x01):
        return bytes([0x89, 6, 0, flags, 1]) + n.to_bytes(4, "little")

    def table(self, data, size=None):
        body = ", ".join("0x%02X" % b for b in data)
        t = fill()
        a = t.index("Name (_CRS")
        b = t.index("Name (_DSD")
        crs = 'Name (_CRS, Buffer (0x%X)\n{\n /* 0000 */ %s\n})\n' % (len(data) if size is None else size, body)
        return t[:a] + crs + t[b:]

    def good(self, irqs=()):
        return b"".join(self.qword(w[0]) for w in WINS) + b"".join(self.irq(n) for n in irqs) + bytes([0x79, 0x00])

    def test_good_buffer(self):
        self.assertEqual(run(self.table(self.good((649,))), wins=WINS, gsivs=[649]), [])
        self.assertEqual(run(self.table(self.good()), wins=WINS, gsivs=[]), [])

    def test_buffer_size_lies(self):
        self.assertTrue(any("Buffer says" in x for x in run(self.table(self.good(), size=0x20))))

    def test_missing_end_tag(self):
        self.assertTrue(any("no end tag" in x for x in run(self.table(self.good()[:-2]))))

    def test_bytes_after_end_tag(self):
        self.assertTrue(any("after the end tag" in x for x in run(self.table(self.good() + b"\x00"))))

    def test_truncated_descriptor(self):
        self.assertTrue(any("runs past" in x for x in run(self.table(self.good()[:60]))))

    def test_memory32fixed_bytes(self):
        m32 = bytes([0x86, 9, 0, 1]) + (0x3510C000).to_bytes(4, "little") + (0x4000).to_bytes(4, "little")
        data = m32 + self.qword(WINS[1][0]) + self.qword(WINS[2][0]) + bytes([0x79, 0])
        f = run(self.table(data))
        self.assertTrue(any("Memory32Fixed is not allowed" in x for x in f), f)

    def test_dword_descriptor_is_unexpected(self):
        dw = bytes([0x87, 23, 0]) + bytes(23)
        f = run(self.table(self.good() [:-2] + dw + bytes([0x79, 0])))
        self.assertTrue(any("unexpected resource descriptor" in x for x in f), f)

    def test_buffer_flag_and_range_failures(self):
        f = run(self.table(self.qword(WINS[0][0], gen=0x0F) + self.qword(WINS[1][0], tf=0x03) + self.qword(WINS[2][0]) + bytes([0x79, 0])))
        self.assertTrue(any("window flags" in x for x in f) and any("type flags" in x for x in f), f)
        f = run(self.table(self.good() [:-2] + self.irq(649, flags=0x03) + bytes([0x79, 0])))
        self.assertTrue(any("Interrupt flags" in x for x in f), f)

    def test_zero_one_words(self):
        t = fill().replace("Name (_UID, 0)", "Name (_UID, Zero)")
        self.assertEqual(run(t), [])
        t = fill().replace('"wsh,ready-pin", 13', '"wsh,ready-pin", One')
        self.assertEqual(run(t), [])


@unittest.skipUnless(shutil.which("iasl"), "iasl is not installed")
class TestIasl(unittest.TestCase):
    def test_filled_template_compiles(self):
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "t.asl")
            with open(src, "w", encoding="utf-8") as fh:
                fh.write(fill(irqs=(649, 650), layout=True))
            r = subprocess.run(["iasl", src], capture_output=True, text=True, cwd=d)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            aml = [x for x in os.listdir(d) if x.endswith(".aml")]
            self.assertEqual(len(aml), 1)
            # the compiled table, decompiled by the checker's own loader, passes the same expectations
            text = chk.load(os.path.join(d, aml[0]))
            self.assertEqual(run(text, wins=WINS, gsivs=[649, 650], pins=(195, 13), regmap="v1", layout=0x2A), [])

    def test_cli_exit_codes(self):
        with tempfile.TemporaryDirectory() as d:
            good = os.path.join(d, "good.asl")
            bad = os.path.join(d, "bad.asl")
            with open(good, "w") as fh:
                fh.write(fill())
            with open(bad, "w") as fh:
                fh.write(fill().replace("WBHI0001", "XXXX0001"))
            tool = os.path.join(HERE, "check-dsdt-spikbd.py")
            self.assertEqual(subprocess.run(["python3", "-I", tool, good, "--win", "0x23510C000:0x4000", "--win", "0x23C100000:0x4000",
                                             "--win", "0x23D1F0000:0x4000", "--gsiv", "649"], capture_output=True).returncode, 1)  # gsiv 649 not in table
            self.assertEqual(subprocess.run(["python3", "-I", tool, good, "--pins", "195:13", "--layout", "none"], capture_output=True).returncode, 0)
            self.assertEqual(subprocess.run(["python3", "-I", tool, bad], capture_output=True).returncode, 1)
            self.assertEqual(subprocess.run(["python3", "-I", tool, os.path.join(d, "missing.asl")], capture_output=True).returncode, 2)


if __name__ == "__main__":
    unittest.main()
