#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_facts.py: keep the hardware-fact ledger and the QEMU patches consistent (M1-like bench, P1-0).

The ledger (docs/design/m1-like-bench/HARDWARE-FACTS.md, section 2) is the only input of the QEMU model.
This tool reads the ledger table and the patch series (read only) and fails when:
  * a patch cites an id (WM1_FACT("HF-nn"), wm1_var/wm1_hyp, a variant table row, or a bare HF-nn in the
    patch text) that the ledger does not have;
  * a ledger id appears twice, a row has no grade, or a row has no consumer module;
  * a row is cited by no patch although its id is not listed as pending (pending.txt: ids of rows that
    arrive with a later part of the bench);  a pending id that IS cited is stale and also fails;
  * a row whose primary grade is ASM has no variant (column "Variants" empty, "single" or "n/a");
  * the variant table of the code (a line  { "HF-nn", true|false, { "name", ... } } ) differs from the
    names of the ledger column, in either direction;
  * a patch hunk adds a system register (an ARMCPRegInfo with .opc0) without an HF-nn within the 20 lines before it.

Exit: 0 ok, 1 a check failed ("FAIL <id>: <reason>"), 2 usage or environment error.
Standard library only.
"""
import argparse
import os
import re
import sys

GRADE_TOKENS = ("HW", "PUB", "ASM")
ID_RE = re.compile(r"HF-\d{2,3}")
NO_VARIANT = ("", "n/a", "single")


def split_row(line):
    """Split a markdown table row on unescaped pipes."""
    line = line.rstrip("\r\n")
    cells, cur, i = [], [], 0
    body = line.strip()
    if body.startswith("|"):
        body = body[1:]
    if body.endswith("|") and not body.endswith("\\|"):
        body = body[:-1]
    while i < len(body):
        c = body[i]
        if c == "\\" and i + 1 < len(body) and body[i + 1] == "|":
            cur.append("|")
            i += 2
            continue
        if c == "|":
            cells.append("".join(cur).strip())
            cur = []
        else:
            cur.append(c)
        i += 1
    cells.append("".join(cur).strip())
    return cells


def parse_ledger(path):
    """Return (rows, problems). rows: list of dicts in file order."""
    rows, problems = [], []
    with open(path, encoding="utf-8", newline="") as f:
        text = f.read()
    for line in text.splitlines():
        if not re.match(r"^\|\s*HF-\d+\s*\|", line):
            continue
        c = split_row(line)
        if len(c) != 8:
            problems.append("FAIL %s: ledger row has %d cells, expected 8" % (c[0] if c else "?", len(c)))
            continue
        rows.append({"id": c[0], "area": c[1], "fact": c[2], "evidence": c[3], "grade": c[4],
                     "variants": c[5], "consumer": c[6], "sens": c[7]})
    return rows, problems


def primary_grade(grade):
    m = re.match(r"\s*(HW|PUB|ASM)", grade)
    return m.group(1) if m else None


def variant_names(cell):
    """'a / b (note) / c' -> ['a', 'b', 'c']; empty for single / n/a / ''."""
    cell = cell.strip()
    if cell.lower() in NO_VARIANT or cell.lower().startswith("single"):
        return []
    cell = re.sub(r"\([^)]*\)", "", cell)
    names = [n.strip().strip("`") for n in cell.split(" / ")]
    return [n for n in names if n and re.fullmatch(r"[a-z0-9][a-z0-9-]*", n)]


def added_text(path):
    """Concatenate the added lines ('+' lines, without the marker) of a patch, remembering hunk boundaries."""
    out = []
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("+++") or line.startswith("---"):
                out.append("")
                continue
            if line.startswith("+"):
                out.append(line[1:])
            elif line.startswith("@@") or line.startswith("diff "):
                out.append("")
    return out


CITE_RES = [re.compile(p) for p in (
    r'WM1_FACT\(\s*"(HF-\d+)"\s*\)',
    r'wm1_var\(\s*"(HF-\d+)"\s*\)',
    r'wm1_hyp\(\s*"(HF-\d+)"\s*\)',
)]
TABLE_RE = re.compile(r'\{\s*"(HF-\d+)"\s*,\s*(?:true|false)\s*,\s*\{([^}]*)\}')


def scan_patches(patch_dir):
    cites = {}      # id -> set(patch file)
    bare = {}       # id -> set(patch file) any HF-nn text
    code_variants = {}   # id -> [names]
    uncited_regs = []    # (patch, line index)
    for name in sorted(os.listdir(patch_dir)):
        if not name.endswith(".patch"):
            continue
        p = os.path.join(patch_dir, name)
        lines = added_text(p)
        for i, l in enumerate(lines):
            for r in CITE_RES:
                for m in r.finditer(l):
                    cites.setdefault(m.group(1), set()).add(name)
            m = TABLE_RE.search(l)
            if m:
                names = re.findall(r'"([^"]*)"', m.group(2))
                code_variants[m.group(1)] = names
                cites.setdefault(m.group(1), set()).add(name)
            for m in ID_RE.finditer(l):
                bare.setdefault(m.group(0), set()).add(name)
            if re.search(r"\.opc0\s*=", l):
                window = "\n".join(lines[max(0, i - 20):i + 1])
                if not ID_RE.search(window):
                    uncited_regs.append((name, i))
    return cites, bare, code_variants, uncited_regs


def read_pending(path):
    ids = set()
    if path and os.path.exists(path):
        with open(path, encoding="utf-8") as f:
            for line in f:
                line = line.split("#", 1)[0].strip()
                ids.update(ID_RE.findall(line))
    return ids


def check(ledger, patches, pending_path):
    rows, fails = parse_ledger(ledger)
    ids = {}
    for r in rows:
        if r["id"] in ids:
            fails.append("FAIL %s: duplicate ledger id" % r["id"])
        ids[r["id"]] = r
    cites, bare, code_variants, uncited = scan_patches(patches)
    pending = read_pending(pending_path)

    for r in rows:
        i = r["id"]
        pg = primary_grade(r["grade"])
        if pg is None:
            fails.append("FAIL %s: no grade (HW, PUB or ASM)" % i)
        if not r["consumer"].strip():
            fails.append("FAIL %s: no consumer module" % i)
        v = r["variants"].strip().lower()
        if pg == "ASM" and (v in NO_VARIANT or v.startswith("single")):
            fails.append("FAIL %s: ASM row without a variant" % i)
        cited = i in cites or i in bare
        if not cited and i not in pending:
            fails.append("FAIL %s: row is not cited by any patch and is not pending" % i)
        if cited and i in pending:
            fails.append("FAIL %s: row is cited but still listed as pending (stale pending entry)" % i)
    for i, where in sorted(bare.items()):
        if i not in ids:
            fails.append("FAIL %s: cited in %s but missing from the ledger" % (i, ", ".join(sorted(where))))
    for i in sorted(pending):
        if i not in ids:
            fails.append("FAIL %s: listed as pending but missing from the ledger" % i)
    for i, names in sorted(code_variants.items()):
        if i not in ids:
            continue
        want = variant_names(ids[i]["variants"])
        if names != want:
            fails.append("FAIL %s: variants in the code %s differ from the ledger %s" % (i, names, want))
    for patch, idx in uncited:
        fails.append("FAIL %s: a register is added without an HF-nn within 20 lines (added line %d)" % (patch, idx))
    return rows, fails


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    root = os.path.normpath(os.path.join(here, "..", ".."))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--ledger", default=os.path.join(root, "docs/design/m1-like-bench/HARDWARE-FACTS.md"))
    ap.add_argument("--patches", default=os.path.join(root, "tools/qemu-watari/patches"))
    ap.add_argument("--pending", default=os.path.join(here, "facts-pending.txt"))
    a = ap.parse_args(argv)
    for p in (a.ledger, a.patches):
        if not os.path.exists(p):
            print("ERROR: %s does not exist" % p, file=sys.stderr)
            return 2
    rows, fails = check(a.ledger, a.patches, a.pending)
    for f in fails:
        print(f)
    if fails:
        print("check_facts: %d problem(s) in %d ledger rows" % (len(fails), len(rows)))
        return 1
    print("check_facts: ok (%d ledger rows)" % len(rows))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
