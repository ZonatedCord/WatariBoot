#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""conform_check.py: compare the log of the conformance payload with the golden vectors (TEST-STRATEGY 3, L1).

    conform_check.py LOG [--golden tools/m1bench/conform-golden.txt]

The payload (el2/guest/bench/conform.S) prints  WM1-CONF <HF-id> <name>=<hex>.  Every golden row gets one verdict line:
    conform ok <HF-id> <name>             the value equals the golden vector (kind hw: a measured value of the M1)
    conform ok (asm) <HF-id> <name>       equals the model's assumed value (kind asm: not a hardware fact)
    conform FAIL <HF-id> <name>: got <x> want <y>
    conform MISSING <HF-id> <name>
The log must contain "WM1-CONF BEGIN" and "WM1-CONF END" and no "WM1-CONF TIMEOUT". Exit 0 when every row is ok.
Standard library only.
"""
import argparse
import os
import re
import sys

LINE = re.compile(r"WM1-CONF (HF-\d+) ([A-Za-z0-9_.]+)=([0-9a-fA-F]+)")


def parse_golden(path):
    rows = []
    with open(path, encoding="utf-8") as f:
        for n, line in enumerate(f, 1):
            line = line.split("#", 1)[0].strip()
            if not line:
                continue
            m = re.fullmatch(r"(HF-\d+) ([A-Za-z0-9_.]+)=([0-9a-fA-F]{16}) (hw|asm)", line)
            if not m:
                raise ValueError("%s:%d: bad golden line: %r" % (path, n, line))
            rows.append(m.groups())
    return rows


def parse_log(text):
    seen = {}
    for m in LINE.finditer(text.replace("\r", "")):
        seen.setdefault((m.group(1), m.group(2)), m.group(3).lower())
    return seen


def check(text, golden):
    out, ok = [], True
    if "WM1-CONF BEGIN" not in text:
        out.append("conform FAIL: no WM1-CONF BEGIN in the log")
        ok = False
    if "WM1-CONF END" not in text:
        out.append("conform FAIL: no WM1-CONF END in the log (the payload did not finish)")
        ok = False
    if "WM1-CONF TIMEOUT" in text:
        out.append("conform FAIL: a secondary core did not report (WM1-CONF TIMEOUT)")
        ok = False
    seen = parse_log(text)
    for hid, name, want, kind in golden:
        got = seen.get((hid, name))
        if got is None:
            out.append("conform MISSING %s %s" % (hid, name))
            ok = False
        elif got != want.lower():
            out.append("conform FAIL %s %s: got %s want %s" % (hid, name, got, want.lower()))
            ok = False
        else:
            out.append("conform ok%s %s %s" % (" (asm)" if kind == "asm" else "", hid, name))
    return ok, out


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("log")
    ap.add_argument("--golden", default=os.path.join(here, "conform-golden.txt"))
    a = ap.parse_args(argv)
    try:
        golden = parse_golden(a.golden)
        with open(a.log, encoding="utf-8", errors="replace") as f:
            text = f.read()
    except (OSError, ValueError) as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 2
    ok, lines = check(text, golden)
    print("\n".join(lines))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
