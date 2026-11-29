#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""report.py: turn the run directories of the M1-like bench into the Markdown report (TEST-STRATEGY 5, DESIGN-IN-THE-SMALL 4.6).

    report.py --logs DIR [--conf variants.conf] [--facts HARDWARE-FACTS.md]

DIR holds run directories <scenario>-<stamp>/ written by run-m1like.sh (meta.txt, uart.txt, qemu.err). For every scenario
of variants.conf that has at least one run the report prints the table  check | declared | observed | verdict , where the
verdict is "ok" when the observed result equals the DECLARED outcome and "DIFF" otherwise (a DIFF is a finding for the night
log). It also prints the WM1-HYP lines of each run, the reproducibility of repeated runs, and the mutation sensitivity of
each ledger row (number of checks whose observed result differs from the base scenario).

Claim vocabulary (never stronger): a result that rests on WM1-HYP lines is "bench-consistent". Nothing here is "verified"
on the hardware: the bench copies our own assumptions (ADR draft-m1-bench-independence). Exit: 0 every declared outcome held
and every repeated run agreed, 1 otherwise, 2 usage or environment error. Standard library only.
"""
import argparse
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import checks  # noqa: E402
import conform_check  # noqa: E402
import variants  # noqa: E402

CLAIM = ("Claim vocabulary: every PASS below is **bench-consistent** (our model and our layer agree on assumptions that are "
         "written in the ledger), not **verified** on the Apple M1. Rows graded ASM stay open until an M1 day measures them.")

CLAIM_P3 = ("Part 3 (DART and DWC3/xHCI): this matrix shows how our software reacts to each assumption. It does not answer Q-U1 "
            "(HF-32, the width of the DART bypass, stays ASM). QEMU has no cache model: coherency (`_CCA`) is not tested. "
            "The model's xHCI block is QEMU's 0x4000-byte layout (CAPLENGTH 0x40, RTSOFF 0x1000), not the real 0x8000 one. "
            "The checks U4-U8 and tools/m1bench/tests/test_usb_bench.py prove only self-consistency (the judge, the expectation table "
            "and our emulation agree); real evidence comes only from a run of the patched QEMU.")


def run_dirs(logs):
    out = []
    for name in sorted(os.listdir(logs)):
        d = os.path.join(logs, name)
        if os.path.isfile(os.path.join(d, "meta.txt")):
            out.append(d)
    return out


def conform_adapter(golden):
    def f(uart):
        ok, lines = conform_check.check(uart, golden)
        return ok, lines
    return f


def evaluate(declared, observed, base_observed, text):
    """Compare one declared outcome with one observed verdict. Returns (ok, note)."""
    v = observed[0]
    if declared in ("PASS", "FAIL", "SKIP", "HANG", "NO-BASELINE"):
        return v == declared, ""
    if declared == "NOT-CLAIMED":
        return True, "not claimed"
    if declared == "SAME":
        if base_observed is None:
            return False, "no base run to compare with"
        if base_observed[0] != "PASS":
            return False, "base verdict is %s: SAME needs a PASSing base" % base_observed[0]
        return v == "PASS", "base: PASS"
    if declared == "DIAG-OR-HANG":
        return v in ("FAIL", "HANG"), "finding: %s" % v
    m = re.fullmatch(r"DIAG-FAIL\((.+)\)", declared)
    if m:
        return v == "FAIL" and re.search(m.group(1), text + "\n" + observed[1], flags=re.I) is not None, "diag /%s/" % m.group(1)
    return False, "unknown declared outcome"


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--logs", required=True)
    ap.add_argument("--conf", default=os.path.join(HERE, "variants.conf"))
    ap.add_argument("--facts", default=os.path.normpath(os.path.join(HERE, "..", "..", "docs/design/m1-like-bench/HARDWARE-FACTS.md")))
    ap.add_argument("--golden", default=os.path.join(HERE, "conform-golden.txt"))
    ap.add_argument("--only", help="comma list of scenario ids to print and judge (their base runs are still read)")
    ap.add_argument("--run", help="judge ONLY this run directory (path, or its name inside --logs) or run stamp (e.g. 20261129T101500Z): "
                                  "older runs of the same scenario are not pooled; base scenarios are still read from the latest run")
    a = ap.parse_args(argv)
    only = set(a.only.split(",")) if a.only else None
    try:
        with open(a.conf, encoding="utf-8") as f:
            scen = variants.parse(f.read(), variants.ledger_variant_map(a.facts) if os.path.exists(a.facts) else None)
        golden = conform_check.parse_golden(a.golden)
        dirs = run_dirs(a.logs)
    except (OSError, ValueError) as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 2
    except variants.ConfError as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 2

    runs = {}   # scenario -> list of (dir, results, meta, hyp)
    for d in dirs:
        res, meta, hyp = checks.judge_run(d, conform_adapter(golden))
        runs.setdefault(meta.get("scenario", "?"), []).append((d, res, meta, hyp))

    if a.run:
        want = os.path.normpath(a.run if os.path.isabs(a.run) else os.path.join(a.logs, a.run))
        sel = [d for d in dirs if os.path.normpath(d) == want or os.path.basename(d).endswith("-" + a.run)]
        if len(sel) != 1:
            print("ERROR: --run %s matches %d run directories in %s" % (a.run, len(sel), a.logs), file=sys.stderr)
            return 2
        sid = next(m for (m, rl) in runs.items() if any(r[0] == sel[0] for r in rl))
        runs[sid] = [r for r in runs[sid] if r[0] == sel[0]]
        only = {sid}

    lines = ["# M1-like bench report", "", CLAIM, ""]
    if any(s.kind == "probe" and sid in runs for sid, s in scen.items()):
        lines += [CLAIM_P3, ""]
    all_ok, diffs, observed_by = True, [], {}
    for sid, s in scen.items():
        rl = runs.get(sid)
        if not rl:
            continue
        d, res, meta, hyp = rl[-1]
        observed_by[sid] = res
        if only is not None and sid not in only:
            continue
        text = ""
        for fn in ("uart.txt", "qemu.err"):
            p = os.path.join(d, fn)
            if os.path.exists(p):
                text += open(p, encoding="utf-8", errors="replace").read()
        base_res = observed_by.get(s.base) if s.base else None
        lines += ["## %s  (kind %s, cpuif %s, smp %d, var %s)" % (sid, s.kind, s.cpuif, s.smp, s.wm1_var() or "-"), "",
                  "| check | declared | observed | verdict | detail |", "|---|---|---|---|---|"]
        for chk, decl in s.declared.items():
            obs = res.get(chk, ("MISSING", "no result for this check"))
            ok, note = evaluate(decl, obs, base_res.get(chk) if base_res else None, text)
            if not ok:
                all_ok = False
                diffs.append("%s %s: declared %s, observed %s (%s)" % (sid, chk, decl, obs[0], obs[1]))
            lines.append("| %s | %s | %s | %s | %s |" % (chk, decl, obs[0], "ok" if ok else "**DIFF**", (note + " " + obs[1]).strip()))
        if s.kind == "conform":
            ok, rows = conform_check.check(text, golden)
            lines += ["", "Conformance rows (%d):" % len(rows), ""] + ["- " + r for r in rows]
        hl = ", ".join("%s=%s" % h for h in hyp) or "none"
        lines += ["", "WM1-HYP lines of the run: %d (%s). Run: `%s`." % (len(hyp), hl, os.path.basename(d))]
        if len(rl) > 1:
            same = all({k: v[0] for k, v in r[1].items()} == {k: v[0] for k, v in rl[0][1].items()} for r in rl[1:])
            lines.append("Reproducibility: %d runs, verdicts %s." % (len(rl), "identical" if same else "**DIFFER**"))
            if not same:
                all_ok = False
                diffs.append("%s: repeated runs gave different verdicts" % sid)
        else:
            lines.append("Reproducibility: 1 run only (the PASS criteria want two).")
        lines.append("")

    # mutation sensitivity: checks whose observed verdict differs from the base scenario
    sens = {}
    for sid, s in scen.items():
        if not s.var or not s.base or sid not in observed_by or s.base not in observed_by:
            continue
        n = sum(1 for k, v in observed_by[sid].items() if observed_by[s.base].get(k, ("?",))[0] != v[0])
        for hid, _ in s.var:
            sens[hid] = sens.get(hid, 0) + n
    lines += ["## Mutation sensitivity (checks whose result changes when the row's variant is switched)", ""]
    if sens:
        lines += ["| row | sensitivity | reading |", "|---|---|---|"]
        for hid, n in sorted(sens.items()):
            lines.append("| %s | %d | %s |" % (hid, n, "dead fact: no check depends on it" if n == 0 else "our software depends on this assumption"))
    else:
        lines.append("No variant run yet.")
    lines += ["", "## Verdict", ""]
    if diffs:
        lines += ["NOT bench-consistent: %d declared outcome(s) not met (findings):" % len(diffs), ""] + ["- " + d for d in diffs]
    elif not observed_by:
        lines.append("No scenario of variants.conf has a run in %s." % a.logs)
        all_ok = False
    else:
        lines.append("bench-consistent: every declared outcome of the %d scenario(s) with a run held." % len(observed_by))
    print("\n".join(lines))
    return 0 if all_ok else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
