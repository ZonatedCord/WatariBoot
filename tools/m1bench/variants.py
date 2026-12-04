#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""variants.py: the grammar of variants.conf and its parser (M1-like bench, TASKS P1-5/P1-7).

One scenario per line, whitespace separated tokens, '#' starts a comment:

    <scenario-id> [kind=layer|conform|probe] [probe=bypass|translate] [cpuif=hw|trap|trap-notc] [smp=N] [step=N] [base=<scenario-id>] [var=HF-nn=name[,HF-nn=name...]|-]
                  <Check>=<outcome> ...

* scenario id: P<part>-<name>, e.g. P1-smoke-trap.
* kind=probe (part 3) runs the USB probe (el2/guest/bench/usbprobe.c) against the DART/DWC3 model, bare EL2 with wm1-usb=on; probe=bypass|translate picks its build (default bypass);
* a check is a guest check G1..G12, a bench check B1..B12, the trap-count calibration T1, a USB check U4..U8 (part 3) or CONFORM; an outcome is the DECLARED result, written before the
  run (TEST-STRATEGY 5): PASS, FAIL, SKIP, SAME (as the base scenario), NO-BASELINE (the check observes a value but no hardware baseline exists for this scenario: neither PASS nor FAIL), DIAG-FAIL(<regex>) (the layer notices and says so),
  DIAG-OR-HANG (either of the two, recorded as a finding), HANG (no diagnostic, recorded as a finding), NOT-CLAIMED.
* step=N (1..5): the boot-ladder step passed to the layer as the single wel2.step= argument. Absent = the harness default
  (4 when smp=1, none otherwise). The M1 trap-count baseline (T1) exists only for step 3 (rungs L3-trap, L3-trap-notc).
* base=<id>: inherit kind, cpuif, smp and the declared outcomes of an earlier scenario; own tokens override.
* a scenario without any declared outcome is an error (an undeclared outcome cannot be judged).

CLI:  variants.py FILE [--ledger HARDWARE-FACTS.md] [--list | --shell <scenario-id>]
  --shell prints KIND=.. CPUIF=.. SMP=.. STEP=.. VAR=.. (STEP empty = harness default) (VAR = the +joined -M wm1-var value) for run-m1like.sh.
Exit: 0 ok, 1 invalid file ("variants.conf:<line>: <reason>"), 2 usage.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_facts  # noqa: E402

ID_RE = re.compile(r"P\d-[a-z0-9][a-z0-9-]*")
CHECK_RE = re.compile(r"(?:G(?:[1-9]|1[0-2])|G5[ab]|B(?:[1-9]|1[0-2])|T1|U[4-8]|CONFORM)")
OUTCOME_RE = re.compile(r"(?:PASS|FAIL|SKIP|SAME|HANG|NO-BASELINE|NOT-CLAIMED|DIAG-OR-HANG|DIAG-FAIL\(.+\))")
KEYS = ("kind", "cpuif", "smp", "step", "var", "base", "probe")


class ConfError(Exception):
    pass


class Scenario:
    def __init__(self, sid, line):
        self.id = sid
        self.line = line
        self.kind = "layer"
        self.cpuif = "trap"
        self.smp = 1
        self.step = None         # boot-ladder step, None = harness default
        self.probe = "bypass"    # kind=probe: which build of the USB probe
        self.var = []            # [(HF-id, name)]
        self.base = None
        self.declared = {}       # check -> outcome

    def wm1_var(self):
        return "+".join("%s=%s" % v for v in self.var)


def parse(text, ledger_variants=None):
    """Return {id: Scenario} in file order. ledger_variants: {HF-id: [names]} to validate var= against, or None."""
    scen = {}
    for no, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        toks = line.split()
        sid = toks[0]
        if not ID_RE.fullmatch(sid):
            raise ConfError("variants.conf:%d: bad scenario id %r (want P<part>-<name>)" % (no, sid))
        if sid in scen:
            raise ConfError("variants.conf:%d: duplicate scenario %s" % (no, sid))
        s = Scenario(sid, no)
        own = {}
        own_var = None
        for t in toks[1:]:
            if "=" not in t:
                raise ConfError("variants.conf:%d: token %r is not key=value" % (no, t))
            k, v = t.split("=", 1)
            if k in KEYS:
                if k == "var":
                    own_var = v
                else:
                    own[k] = v
            elif CHECK_RE.fullmatch(k):
                if not OUTCOME_RE.fullmatch(v):
                    raise ConfError("variants.conf:%d: bad outcome %r for %s" % (no, v, k))
                if k in s.declared:
                    raise ConfError("variants.conf:%d: %s declared twice" % (no, k))
                s.declared[k] = v
            else:
                raise ConfError("variants.conf:%d: unknown key or check %r" % (no, k))
        if "base" in own:
            b = scen.get(own["base"])
            if b is None:
                raise ConfError("variants.conf:%d: base %s is not defined above" % (no, own["base"]))
            s.base = b.id
            s.kind, s.cpuif, s.smp, s.step, s.probe = b.kind, b.cpuif, b.smp, b.step, b.probe
            s.var = list(b.var)
            inherited = dict(b.declared)
            inherited.update(s.declared)
            s.declared = inherited
        if "kind" in own:
            if own["kind"] not in ("layer", "conform", "probe"):
                raise ConfError("variants.conf:%d: kind must be layer, conform or probe" % no)
            s.kind = own["kind"]
        if "probe" in own:
            if own["probe"] not in ("bypass", "translate"):
                raise ConfError("variants.conf:%d: probe must be bypass or translate" % no)
            s.probe = own["probe"]
        if "cpuif" in own:
            if own["cpuif"] not in ("hw", "trap", "trap-notc"):
                raise ConfError("variants.conf:%d: cpuif must be hw, trap or trap-notc" % no)
            s.cpuif = own["cpuif"]
        if "smp" in own:
            if not own["smp"].isdigit() or not 1 <= int(own["smp"]) <= 8:
                raise ConfError("variants.conf:%d: smp must be 1..8" % no)
            s.smp = int(own["smp"])
        if "step" in own:
            if not own["step"].isdigit() or not 1 <= int(own["step"]) <= 5:
                raise ConfError("variants.conf:%d: step must be 1..5" % no)
            s.step = int(own["step"])
        if own_var is not None:
            s.var = []
            if own_var != "-":
                for item in own_var.split(","):
                    m = re.fullmatch(r"(HF-\d+)=([a-z0-9-]+)", item)
                    if not m:
                        raise ConfError("variants.conf:%d: bad var %r (want HF-nn=name)" % (no, item))
                    s.var.append((m.group(1), m.group(2)))
        for hid, name in s.var:
            if ledger_variants is not None:
                names = ledger_variants.get(hid)
                if not names:
                    raise ConfError("variants.conf:%d: %s has no variants in the ledger" % (no, hid))
                if name not in names:
                    raise ConfError("variants.conf:%d: %s has no variant %r (ledger: %s)" % (no, hid, name, ", ".join(names)))
        if not s.declared:
            raise ConfError("variants.conf:%d: scenario %s declares no outcome" % (no, sid))
        if s.kind == "probe" and s.smp != 1:
            raise ConfError("variants.conf:%d: a probe scenario runs on one core (smp=1)" % no)
        for chk, out in s.declared.items():
            if out == "SAME" and not s.base:
                raise ConfError("variants.conf:%d: %s=SAME needs base=<scenario>" % (no, chk))
        scen[sid] = s
    return scen


def ledger_variant_map(path):
    rows, _ = check_facts.parse_ledger(path)
    return {r["id"]: check_facts.variant_names(r["variants"]) for r in rows}


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.normpath(os.path.join(here, "..", ".."))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("file", nargs="?", default=os.path.join(here, "variants.conf"))
    ap.add_argument("--ledger", default=os.path.join(root, "docs/design/m1-like-bench/HARDWARE-FACTS.md"))
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--shell", metavar="ID")
    a = ap.parse_args(argv)
    try:
        with open(a.file, encoding="utf-8") as f:
            text = f.read()
        scen = parse(text, ledger_variant_map(a.ledger))
    except OSError as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 2
    except ConfError as e:
        print(e)
        return 1
    if a.shell:
        s = scen.get(a.shell)
        if not s:
            print("ERROR: no scenario %s" % a.shell, file=sys.stderr)
            return 2
        print("KIND=%s\nCPUIF=%s\nSMP=%d\nSTEP=%s\nVAR=%s\nPROBE=%s" % (s.kind, s.cpuif, s.smp, "" if s.step is None else s.step, s.wm1_var(), s.probe))
        return 0
    if a.list:
        for s in scen.values():
            print("%s kind=%s cpuif=%s smp=%d step=%s var=%s declared=%d" % (s.id, s.kind, s.cpuif, s.smp, s.step or "-", s.wm1_var() or "-", len(s.declared)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
