#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""U-40: fill the USB SSDT template (controller 0, ATC0) with the two REQUIRED build inputs and print the ASL.

    python3 -I tools/fill-usb-ssdt.py --cid PNP0D10|PNP0D15 --cca 0|1 [-o out.asl]

No defaults: a missing or invalid --cid/--cca is a usage error (exit 2), so a build that forgot Q-3/Q-4 fails. The other tokens are the j293
ATC0 constants of tools/check-dsdt-usb.py (base 0x382280000, window 0x8000, GSIV 809)."""
import argparse, os, sys

TEMPLATE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "edk2-apple", "WatariM1Pkg", "AcpiTables", "WatariUsbSsdt.asl.template")


def fill_template(cid, cca):
    if cid not in ("PNP0D10", "PNP0D15") or int(cca) not in (0, 1):
        raise ValueError("cid must be PNP0D10 or PNP0D15 and cca 0 or 1")
    with open(TEMPLATE, encoding="utf-8") as fh:
        text = fh.read()
    for k, v in (("CTL", "0"), ("BASE", "0x382280000"), ("END", "0x382287FFF"), ("LEN", "0x8000"), ("GSIV", "809"),
                 ("CID_Q3", 'EISAID ("%s")' % cid), ("CCA_Q4", str(int(cca)))):
        text = text.replace("@@%s@@" % k, v)
    return text


def main():
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--cid", required=True, choices=["PNP0D10", "PNP0D15"])
    p.add_argument("--cca", required=True, choices=["0", "1"])
    p.add_argument("-o")
    a = p.parse_args()
    out = fill_template(a.cid, a.cca)
    if a.o:
        with open(a.o, "w", encoding="utf-8") as fh:
            fh.write(out)
    else:
        sys.stdout.write(out)


if __name__ == "__main__":
    main()
