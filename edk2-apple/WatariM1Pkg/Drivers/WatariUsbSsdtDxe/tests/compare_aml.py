#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""U-40: the core's AML == iasl's output of the filled template, for every (CID, CCA). Usage: compare_aml.py <aml dir> <scratch dir>.
Masked: checksum (byte 9) and the compiler id/revision (bytes 28..35); everything else must be equal. Without iasl it FAILS, unless WUS_ALLOW_NO_IASL=1."""
import importlib.util, os, shutil, subprocess, sys
HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.abspath(os.path.join(HERE, "..", "..", "..", "..", ".."))
spec = importlib.util.spec_from_file_location("fill", os.path.join(REPO, "tools", "fill-usb-ssdt.py"))
fill = importlib.util.module_from_spec(spec); spec.loader.exec_module(fill)
aml_dir, scratch = sys.argv[1], sys.argv[2]
if not shutil.which("iasl"):
    if os.environ.get("WUS_ALLOW_NO_IASL") == "1":
        print("compare_aml: iasl not found, SKIPPED (WUS_ALLOW_NO_IASL=1)"); sys.exit(0)
    print("FAIL compare_aml: iasl not found: the byte-for-byte check cannot run (WUS_ALLOW_NO_IASL=1 only on a machine that never builds usbboot)"); sys.exit(1)
os.makedirs(scratch, exist_ok=True)
bad = 0
for ctl, cid, byte in [(n, i, b) for n in (0, 1) for i, b in (("PNP0D10", 0x10), ("PNP0D15", 0x15))]:
    for cca in (0, 1):
        asl = os.path.join(scratch, "%d_%02x_%d.asl" % (ctl, byte, cca))
        with open(asl, "w") as fh:
            fh.write(fill.fill_template(cid, cca, ctl))
        r = subprocess.run(["iasl", "-p", os.path.join(scratch, "ref_%d_%02x_%d" % (ctl, byte, cca)), asl], capture_output=True, text=True)
        if r.returncode != 0:
            print("FAIL iasl:", r.stdout[-300:]); bad += 1; continue
        ref = bytearray(open(os.path.join(scratch, "ref_%d_%02x_%d.aml" % (ctl, byte, cca)), "rb").read())
        got = bytearray(open(os.path.join(aml_dir, "%d_%x_%d.aml" % (ctl, byte, cca)), "rb").read())
        for b in (ref, got):
            b[9] = 0
            for i in range(28, 36): b[i] = 0
        if ref != got:
            print("FAIL ctl=%d %s cca=%d: differs at %s" % (ctl, cid, cca, [i for i in range(min(len(ref), len(got))) if ref[i] != got[i]][:8])); bad += 1
        else:
            print("ok   ctl=%d %s cca=%d: %d bytes equal to iasl" % (ctl, cid, cca, len(got)))
sys.exit(1 if bad else 0)
