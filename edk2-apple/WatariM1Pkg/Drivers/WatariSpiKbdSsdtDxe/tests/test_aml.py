#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Cross-check of the AML builder (WatariSpiKbdSsdtCore.c) against iasl and the checker. Run by `make test` after `test_ssdt --dump <dir>`.

For every table the builder wrote:
  1. tools/check-dsdt-spikbd.py (through `iasl -d`) passes with the values of the node the table was built from;
  2. the filled template (AcpiTables/WatariSpiKbdSsdt.asl.template), compiled by iasl, is BYTE-IDENTICAL to the builder's output except the
     checksum (offset 9) and the creator ID and revision (offsets 28..35, which iasl stamps with its own).
Without iasl installed the test says so and skips (exit 0): the structure is still checked by hand in test_ssdt.c.
"""
import importlib.util
import os
import re
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, "..", "..", "..", "..", "..", "tools")
spec = importlib.util.spec_from_file_location("chk", os.path.join(TOOLS, "check-dsdt-spikbd.py"))
chk = importlib.util.module_from_spec(spec)
spec.loader.exec_module(chk)
TEMPLATE = os.path.join(HERE, "..", "..", "..", "AcpiTables", "WatariSpiKbdSsdt.asl.template")

WINS = [(0x23510C000, 0x4000), (0x23C100000, 0x4000), (0x23D1F0000, 0x4000)]
# name, interrupts, layout   (the same table as Dump () in test_ssdt.c)
CASES = [("poll", [], None), ("poll-layout", [], 0x2A), ("gsiv1-layout", [649], 0x2A), ("gsiv2", [649, 650], None)]


def filled(irqs, layout):
    t = re.sub(r"/\*.*?\*/", "", open(TEMPLATE, encoding="utf-8").read(), count=1, flags=re.S)
    vals = {"REGMAP": "v1", "ENABLE_PIN": "195", "READY_PIN": "13",
            "REF_CLK_HZ": "120000000", "BUS_HZ": "8000000", "ENABLE_RES": "1", "READY_RES": "2",
            "INTERRUPTS": "\n".join("        Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { %d }" % n for n in irqs),
            "LAYOUT_PROP": '          Package () { "wsh,layout", 0x%X },' % layout if layout is not None else ""}
    for tag, (b, l) in zip(("SPI3", "AP", "NUB"), WINS):
        vals[tag + "_BASE"], vals[tag + "_END"], vals[tag + "_LEN"] = "0x%X" % b, "0x%X" % (b + l - 1), "0x%X" % l
    for k, v in vals.items():
        t = t.replace("@@%s@@" % k, v)
    return t


def main(argv):
    if len(argv) != 2:
        print("usage: test_aml.py <dir with the .aml files>", file=sys.stderr)
        return 2
    if not shutil.which("iasl"):
        print("SKIP: iasl is not installed (the AML bytes are checked by hand in test_ssdt only)")
        return 0
    fails = 0
    for name, irqs, layout in CASES:
        path = os.path.join(argv[1], name + ".aml")
        mine = open(path, "rb").read()
        found = chk.check(chk.load(path), wins=WINS, gsivs=irqs, pins=(195, 13), regmap="v1", layout=layout)
        with tempfile.TemporaryDirectory() as d:
            src = os.path.join(d, "t.asl")
            open(src, "w", encoding="utf-8").write(filled(irqs, layout))
            r = subprocess.run(["iasl", src], capture_output=True, text=True, cwd=d)
            amls = [x for x in os.listdir(d) if x.endswith(".aml")]
            if r.returncode != 0 or len(amls) != 1:
                print("FAIL %s: iasl could not compile the filled template: %s" % (name, (r.stdout + r.stderr)[-300:]))
                fails += 1
                continue
            ref = open(os.path.join(d, amls[0]), "rb").read()
        same = len(ref) == len(mine) and all(a == b for i, (a, b) in enumerate(zip(ref, mine)) if i != 9 and not 28 <= i < 36)
        ok = not found and same
        print("%s  %s (%d bytes)%s%s" % ("ok  " if ok else "FAIL", name, len(mine), "" if not found else "  checker: %s" % found,
                                        "" if same else "  differs from the iasl-compiled template"))
        fails += 0 if ok else 1
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
