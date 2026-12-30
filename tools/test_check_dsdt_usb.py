#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Tests of tools/check-dsdt-usb.py. Run: python3 -I tools/test_check_dsdt_usb.py"""
import importlib.util
import os
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("chk", os.path.join(HERE, "check-dsdt-usb.py"))
chk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(chk)

TEMPLATE = os.path.join(HERE, "..", "edk2-apple", "WatariM1Pkg", "AcpiTables", "WatariUsbSsdt.asl.template")


def template():
    with open(TEMPLATE, encoding="utf-8") as fh:
        return fh.read()


def fill(text, cid='EISAID ("PNP0D10")', cca="1"):
    for k, v in (("CTL", "0"), ("BASE", "0x382280000"), ("END", "0x382287FFF"), ("LEN", "0x8000"),
                 ("GSIV", "809"), ("CID_Q3", cid), ("CCA_Q4", cca)):
        text = text.replace("@@%s@@" % k, v)
    return text


def run(text, filled=False, base=None, length=None, gsiv=None, uid=None):
    return chk.check(text, filled, base, length, gsiv, uid)


class TestCheckDsdtUsb(unittest.TestCase):
    def has(self, findings, needle):
        self.assertTrue(any(needle in x for x in findings), "%r not in %r" % (needle, findings))

    def test_template_passes(self):
        self.assertEqual(run(template()), [])

    def test_filled_passes_with_all_expectations(self):
        self.assertEqual(run(fill(template()), True, 0x382280000, 0x8000, 809, 0), [])

    def test_filled_pnp0d15_and_cca0_pass(self):
        self.assertEqual(run(fill(template(), 'EISAID ("PNP0D15")', "0"), True), [])

    def test_template_in_filled_mode_fails_with_q3_q4(self):
        f = run(template(), True)
        self.has(f, "leftover placeholder @@CID_Q3@@")
        self.has(f, "open decision Q-3")
        self.has(f, "open decision Q-4")

    def test_unknown_placeholder(self):
        self.has(run(template().replace("0x0F", "@@WHAT@@")), "unknown placeholder @@WHAT@@")

    def test_two_interrupts(self):
        t = fill(template()).replace("{ 809 }\n", "{ 809 }\n        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { 810 }\n")
        self.has(run(t, True), "exactly one Interrupt, found 2")

    def test_wrong_gsiv(self):
        self.has(run(fill(template()), True, gsiv=810), "differs from --gsiv 810")

    def test_edge_interrupt(self):
        t = fill(template()).replace("Level, ActiveHigh", "Edge, ActiveHigh")
        self.has(run(t, True), "Interrupt must be Level")

    def test_forbidden_dma(self):
        t = fill(template()).replace("Name (_CCA, 1)", "Name (_CCA, 1)\n      Name (_DMA, ResourceTemplate () { })")
        self.has(run(t, True), "forbidden object _DMA")

    def test_forbidden_ps0_and_prw(self):
        t = fill(template()).replace("Method (_STA", "Method (_PS0, 0) { }\n      Name (_PRW, Package () { 0, 0 })\n      Method (_STA")
        f = run(t, True)
        self.has(f, "forbidden object _PS0")
        self.has(f, "forbidden object _PRW")

    def test_forbidden_name_in_comment_is_ignored(self):
        self.assertEqual(run(fill(template()) + "\n// _DMA _PRW\n/* _PS3 */", True), [])

    def test_bad_hid(self):
        t = fill(template(), '"ACPI0007"')
        self.has(run(t, True), "_HID")

    def test_private_hid_with_standard_cid_is_refused(self):
        # F-60: the table of 2026-12-29; Windows listed the device and bound no driver
        t = fill(template(), '"WTRI0001"').replace('Name (_HID, "WTRI0001")', 'Name (_HID, "WTRI0001")\n      Name (_CID, EISAID ("PNP0D10"))')
        self.has(run(t, True), "_HID")

    def test_bad_cid(self):
        t = fill(template()).replace("Name (_UID, 0)", 'Name (_UID, 0)\n      Name (_CID, EISAID ("PNP0A08"))')
        self.has(run(t, True), "_CID")

    def test_bad_cca(self):
        self.has(run(fill(template(), cca="2"), True), "_CCA 2 is not 0 or 1")

    def test_missing_cca(self):
        t = fill(template()).replace("Name (_CCA, 1)", "")
        self.has(run(t, True), "_CCA missing")

    def test_two_controller_devices(self):
        t = fill(template()).replace("Device (RHUB)", "Device (XHC1)")
        self.has(run(t, True), "exactly one controller device")

    def test_unexpected_device(self):
        t = fill(template()).replace("Device (RHUB)", "Device (HUB1)")
        self.has(run(t, True), "unexpected Device (HUB1)")

    def test_base_mismatch_and_alignment(self):
        t = fill(template()).replace("0x382280000", "0x382281000")
        f = run(t, True, base=0x382280000)
        self.has(f, "not 16 KB aligned")
        self.has(f, "differs from --base")

    def test_base_outside_dwc3(self):
        t = fill(template()).replace("0x382280000", "0x382300000").replace("0x382287FFF", "0x382307FFF")
        self.has(run(t, True), "not a controller window start")

    def test_length_too_big_exposes_globals(self):
        t = fill(template()).replace("0x8000,", "0x10000,").replace("0x382287FFF", "0x38228FFFF")
        self.has(run(t, True), "must be in 1..0x8000")

    def test_end_inconsistent(self):
        t = fill(template()).replace("0x382287FFF", "0x382287FFE")
        self.has(run(t, True), "!= base + length - 1")

    def test_length_mismatch_with_arg(self):
        self.has(run(fill(template()), True, length=0x4000), "differs from --len")

    def test_two_memory_windows(self):
        t = fill(template()).replace("Interrupt (", "Memory32Fixed (ReadWrite, 0x1000, 0x1000)\n        Interrupt (", 1)
        self.has(run(t, True), "exactly one memory window, found 2")

    def test_cacheable_window(self):
        t = fill(template()).replace("NonCacheable", "Cacheable")
        self.has(run(t, True), "NonCacheable")

    def test_uid_mismatch(self):
        self.has(run(fill(template()), True, uid=1), "differs from --uid 1")

    def test_window_not_at_start_covers_globals(self):
        # a window 0x8000 long starting at +0x8000 is aligned and inside the DWC3 mapping but is not the xHCI start
        t = fill(template()).replace("0x382280000", "0x382288000").replace("0x382287FFF", "0x38228FFFF")
        self.has(run(t, True), "not a controller window start")

    def test_atc1_map_passes_and_atc0_gsiv_on_atc1_fails(self):
        t = fill(template()).replace("0x382280000", "0x502280000").replace("0x382287FFF", "0x502287FFF")
        t1 = t.replace("Name (_UID, 0)", "Name (_UID, 1)").replace("{ 809 }", "{ 889 }")
        self.assertEqual(run(t1, True), [])
        f = run(t.replace("Name (_UID, 0)", "Name (_UID, 1)"), True)   # GSIV 809 with ATC1
        self.has(f, "controller map says GSIV 889")
        self.has(run(t.replace("{ 809 }", "{ 889 }"), True), "controller map says _UID 1")

    def test_atc0_with_gsiv_889_fails_without_args(self):
        self.has(run(fill(template()).replace("{ 809 }", "{ 889 }"), True), "controller map says GSIV 809")

    def test_second_crs_method(self):
        t = fill(template()).replace("Method (_STA", "Method (_CRS, 0) { Return (0) }\n      Method (_STA")
        self.has(run(t, True), "_CRS declared 2 times")

    def test_shared_interrupt_fails(self):
        self.has(run(fill(template()).replace("Exclusive", "Shared"), True), "Interrupt must be Exclusive")


class TestCli(unittest.TestCase):
    def test_exit_codes(self):
        self.assertEqual(chk.main([TEMPLATE]), 0)
        self.assertEqual(chk.main([TEMPLATE, "--filled"]), 1)
        self.assertEqual(chk.main(["/nonexistent/x.asl"]), 2)
        with self.assertRaises(SystemExit) as c:
            chk.main([TEMPLATE, "--bogus"])
        self.assertEqual(c.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
