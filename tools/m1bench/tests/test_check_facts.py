# SPDX-License-Identifier: MIT
"""Host tests of check_facts.py: one positive case and one negative fixture per rule (TEST-STRATEGY 2)."""
import os
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.dirname(HERE))
import check_facts  # noqa: E402

HEADER = ("| Id | Area | Fact | Evidence | Grade | Variants (assumed first) | Consumer | Sensitivity |\n"
          "|---|---|---|---|---|---|---|---|\n")


def row(i, grade="HW", variants="single", consumer="wm1-cpu", fact="a fact", evidence="e", sens="n/a"):
    return "| %s | cpu | %s | %s | %s | %s | %s | %s |\n" % (i, fact, evidence, grade, variants, consumer, sens)


def patch(added):
    body = "".join("+%s\n" % l for l in added.splitlines())
    return ("Subject: t\n---\ndiff -urN a/x.c b/x.c\n--- a/x.c\n+++ b/x.c\n@@ -0,0 +1,%d @@\n%s"
            % (len(added.splitlines()), body))


class Fixture:
    def __init__(self, ledger, patches, pending=""):
        self.d = tempfile.TemporaryDirectory()
        base = self.d.name
        self.ledger = os.path.join(base, "ledger.md")
        self.pdir = os.path.join(base, "patches")
        self.pending = os.path.join(base, "pending.txt")
        os.makedirs(self.pdir)
        with open(self.ledger, "w", newline="") as f:
            f.write(ledger)
        for n, t in enumerate(patches):
            with open(os.path.join(self.pdir, "%04d-x.patch" % n), "w") as f:
                f.write(t)
        with open(self.pending, "w") as f:
            f.write(pending)

    def run(self):
        _, fails = check_facts.check(self.ledger, self.pdir, self.pending)
        self.d.cleanup()
        return fails

    def main(self):
        rc = check_facts.main(["--ledger", self.ledger, "--patches", self.pdir, "--pending", self.pending])
        self.d.cleanup()
        return rc


class CheckFacts(unittest.TestCase):
    def test_ok(self):
        f = Fixture(HEADER + row("HF-01") + row("HF-17", "ASM", "gate-closed-masks / gate-ignored / gate-inverted"),
                    [patch('WM1_FACT("HF-01");\n{ "HF-17", true, { "gate-closed-masks", "gate-ignored", "gate-inverted", NULL } },')])
        self.assertEqual(f.run(), [])
        g = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");')])
        self.assertEqual(g.main(), 0)

    def test_cited_id_missing(self):
        f = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");\nWM1_FACT("HF-99");')])
        self.assertTrue(any("HF-99" in x and "missing from the ledger" in x for x in f.run()))
        g = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");\nWM1_FACT("HF-99");')])
        self.assertEqual(g.main(), 1)

    def test_row_unused(self):
        f = Fixture(HEADER + row("HF-01") + row("HF-02"), [patch('WM1_FACT("HF-01");')])
        self.assertTrue(any(x.startswith("FAIL HF-02") and "not cited" in x for x in f.run()))

    def test_row_pending_is_not_unused(self):
        f = Fixture(HEADER + row("HF-01") + row("HF-02"), [patch('WM1_FACT("HF-01");')], pending="HF-02  # part 2\n")
        self.assertEqual(f.run(), [])

    def test_stale_pending(self):
        f = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");')], pending="HF-01\n")
        self.assertTrue(any("stale pending" in x for x in f.run()))

    def test_pending_id_unknown(self):
        f = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");')], pending="HF-42\n")
        self.assertTrue(any("HF-42" in x and "pending" in x for x in f.run()))

    def test_asm_without_variant(self):
        f = Fixture(HEADER + row("HF-14", "ASM", "single"), [patch('WM1_FACT("HF-14");')])
        self.assertTrue(any(x.startswith("FAIL HF-14") and "without a variant" in x for x in f.run()))

    def test_asm_with_empty_variant(self):
        f = Fixture(HEADER + row("HF-14", "ASM", ""), [patch('WM1_FACT("HF-14");')])
        self.assertTrue(any("without a variant" in x for x in f.run()))

    def test_hw_row_may_have_empty_variants(self):
        f = Fixture(HEADER + row("HF-01", "HW", ""), [patch('WM1_FACT("HF-01");')])
        self.assertEqual(f.run(), [])

    def test_ungraded_row(self):
        f = Fixture(HEADER + row("HF-01", ""), [patch('WM1_FACT("HF-01");')])
        self.assertTrue(any("no grade" in x for x in f.run()))

    def test_row_without_consumer(self):
        f = Fixture(HEADER + row("HF-01", consumer=""), [patch('WM1_FACT("HF-01");')])
        self.assertTrue(any("no consumer" in x for x in f.run()))

    def test_duplicate_id(self):
        f = Fixture(HEADER + row("HF-01") + row("HF-01"), [patch('WM1_FACT("HF-01");')])
        self.assertTrue(any("duplicate" in x for x in f.run()))

    def test_variant_in_ledger_absent_in_code(self):
        f = Fixture(HEADER + row("HF-17", "ASM", "a / b / c"), [patch('{ "HF-17", true, { "a", "b", NULL } },')])
        self.assertTrue(any("HF-17" in x and "differ" in x for x in f.run()))

    def test_variant_in_code_absent_in_ledger(self):
        f = Fixture(HEADER + row("HF-17", "ASM", "a / b"), [patch('{ "HF-17", true, { "a", "b", "z", NULL } },')])
        self.assertTrue(any("HF-17" in x and "differ" in x for x in f.run()))

    def test_parenthesis_in_variant_cell_is_a_note(self):
        f = Fixture(HEADER + row("HF-05", "HW (EL2) / ASM (EL1)", "undef-at-el1 / raz-wi (unknown IMPLEMENTATION DEFINED registers)"),
                    [patch('{ "HF-05", true, { "undef-at-el1", "raz-wi", NULL } },')])
        self.assertEqual(f.run(), [])

    def test_escaped_pipe_in_a_cell(self):
        f = Fixture(HEADER + "| HF-01 | cpu | a \\| b | e | HW | single | wm1-cpu | n/a |\n", [patch('WM1_FACT("HF-01");')])
        self.assertEqual(f.run(), [])

    def test_crlf_ledger(self):
        f = Fixture((HEADER + row("HF-01")).replace("\n", "\r\n"), [patch('WM1_FACT("HF-01");')])
        self.assertEqual(f.run(), [])

    def test_register_without_citation(self):
        f = Fixture(HEADER + row("HF-01"), [patch('WM1_FACT("HF-01");\n' + "\n" * 25 + '{ .name = "X", .opc0 = 3 },')])
        self.assertTrue(any("without an HF-nn" in x for x in f.run()))

    def test_register_with_citation_in_range(self):
        f = Fixture(HEADER + row("HF-16"), [patch('/* HF-16: the gates */\n{ .name = "X", .opc0 = 3 },')])
        self.assertEqual(f.run(), [])

    def test_id_reused_after_deletion_is_a_duplicate_only_if_present_twice(self):
        # ids are never reused: a gap in the numbering is fine
        f = Fixture(HEADER + row("HF-01") + row("HF-03"), [patch('WM1_FACT("HF-01");\nWM1_FACT("HF-03");')])
        self.assertEqual(f.run(), [])

    def test_missing_ledger_is_a_usage_error(self):
        self.assertEqual(check_facts.main(["--ledger", "/nonexistent/x.md"]), 2)


class RealTree(unittest.TestCase):
    """The real ledger and patches of this repository."""

    def test_repository_is_consistent(self):
        rc = check_facts.main([])
        self.assertEqual(rc, 0)


if __name__ == "__main__":
    unittest.main()
