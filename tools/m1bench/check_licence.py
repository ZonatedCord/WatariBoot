#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""check_licence.py: keep the GPL island and the MIT tree apart (M1-like bench, ADR draft-m1-bench-qemu-patch-licence).

Checks, on the repository tree (or a tree given with --root):
  1. no C/assembly file under el2/ or tools/m1bench/ includes a QEMU header (qemu/, qapi/, qom/, hw/core|arm|intc|char|misc|
     usb, target/arm, exec/, system/, migration/, chardev/) outside a comment;
  2. every file under tools/m1bench/ (except test fixtures marked as such) starts with an SPDX tag MIT in its first 5
     lines, and none carries a GPL tag;
  3. every file added by a patch of tools/qemu-watari/patches/ carries SPDX-License-Identifier: GPL-2.0-or-later in its
     added text;
  4. every file of tools/qemu-watari/ outside patches/ that has a comment syntax carries the GPL-2.0-or-later tag in its
     first 5 lines (build.sh, README.md, check-patches.sh).

Exit: 0 ok, 1 a check failed ("FAIL <path>: <reason>"), 2 usage error. Standard library only.
"""
import argparse
import os
import re
import sys

QEMU_INCLUDE = re.compile(
    r'^\s*#\s*include\s*[<"]((?:qemu|qapi|qom|exec|system|migration|chardev)/|'
    r'hw/(?:core|arm|intc|char|misc|usb|watchdog)/|target/arm/)')
SRC_EXT = (".c", ".h", ".S", ".s", ".cc", ".cpp")
MIT_TAG = re.compile(r"SPDX-License-Identifier:\s*MIT\b")
GPL_TAG = re.compile(r"SPDX-License-Identifier:\s*GPL-2\.0-or-later")
ANY_GPL = re.compile(r"SPDX-License-Identifier:[^\n]*GPL")


def strip_comments(text):
    """Blank out /* ... */ and // comments, keeping line numbers."""
    out, i, n = [], 0, len(text)
    in_block = False
    while i < n:
        if in_block:
            j = text.find("*/", i)
            if j < 0:
                out.append(re.sub(r"[^\n]", " ", text[i:]))
                break
            out.append(re.sub(r"[^\n]", " ", text[i:j + 2]))
            i = j + 2
            in_block = False
        elif text.startswith("/*", i):
            in_block = True
        elif text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            out.append(" " * (j - i))
            i = j
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def walk(root, sub):
    base = os.path.join(root, sub)
    for d, dirs, files in os.walk(base):
        dirs[:] = [x for x in dirs if x not in (".git", "build", "build-chain", "__pycache__", "golden")]   # golden: dtc text goldens of the bench, data without a licence tag
        for f in files:
            yield os.path.join(d, f)


def head(path, n=5):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return "".join(f.readline() for _ in range(n))
    except OSError:
        return ""


def check_includes(root, fails):
    for sub in ("el2", "tools/m1bench"):
        for p in walk(root, sub):
            if not p.endswith(SRC_EXT):
                continue
            with open(p, encoding="utf-8", errors="replace") as f:
                text = strip_comments(f.read())
            for no, line in enumerate(text.splitlines(), 1):
                if QEMU_INCLUDE.match(line):
                    fails.append("FAIL %s:%d: includes a QEMU header (%s)" % (os.path.relpath(p, root), no, line.strip()))


def check_mit(root, fails):
    for p in walk(root, "tools/m1bench"):
        rel = os.path.relpath(p, root)
        if "/tests/fixtures/" in rel or rel.endswith(".pyc"):
            continue
        h = head(p)
        if not h:
            continue
        if ANY_GPL.search(h):
            fails.append("FAIL %s: GPL tag inside the MIT tree" % rel)
        elif not MIT_TAG.search(h):
            fails.append("FAIL %s: no SPDX-License-Identifier: MIT in the first 5 lines" % rel)


def check_patches(root, fails):
    pdir = os.path.join(root, "tools/qemu-watari/patches")
    if not os.path.isdir(pdir):
        return
    for name in sorted(os.listdir(pdir)):
        if not name.endswith(".patch"):
            continue
        with open(os.path.join(pdir, name), encoding="utf-8", errors="replace") as f:
            lines = f.read().splitlines()
        cur, is_new, added = None, False, []

        def close():
            if cur and is_new and not GPL_TAG.search("\n".join(added)):
                fails.append("FAIL %s: new file %s has no GPL-2.0-or-later tag" % (name, cur))

        for i, l in enumerate(lines):
            if l.startswith("--- "):
                close()
                cur, is_new, added = None, False, []
                nxt = lines[i + 1] if i + 1 < len(lines) else ""
                if nxt.startswith("+++ "):
                    cur = nxt[4:].strip().split("\t")[0]
            elif l.startswith("@@ ") and cur and re.match(r"@@ -0,0 ", l):
                is_new = True
            elif cur and l.startswith("+") and not l.startswith("+++"):
                added.append(l[1:])
        close()


def check_gpl_island(root, fails):
    for p in walk(root, "tools/qemu-watari"):
        rel = os.path.relpath(p, root)
        if "/patches/" in rel:
            continue
        if not p.endswith((".sh", ".md", ".py", ".c", ".h")):
            continue
        if not GPL_TAG.search(head(p)):
            fails.append("FAIL %s: no SPDX-License-Identifier: GPL-2.0-or-later in the first 5 lines" % rel)


def run(root):
    fails = []
    check_includes(root, fails)
    check_mit(root, fails)
    check_patches(root, fails)
    check_gpl_island(root, fails)
    return fails


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.normpath(os.path.join(here, "..", "..")))
    a = ap.parse_args(argv)
    if not os.path.isdir(a.root):
        print("ERROR: %s is not a directory" % a.root, file=sys.stderr)
        return 2
    fails = run(a.root)
    for f in fails:
        print(f)
    if fails:
        print("check_licence: %d problem(s)" % len(fails))
        return 1
    print("check_licence: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
