# SPDX-License-Identifier: MIT
"""Host tests (no QEMU) of variants.py, checks.py, report.py, conform_check.py, park.S and dtb-fixup.sh (TEST-STRATEGY 2)."""
import io
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from contextlib import redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
M1B = os.path.dirname(HERE)
ROOT = os.path.normpath(os.path.join(M1B, "..", ".."))
sys.path.insert(0, M1B)
import checks  # noqa: E402
import conform_check  # noqa: E402
import report  # noqa: E402
import variants  # noqa: E402

LLVM = "/opt/homebrew/opt/llvm/bin"


# ---------------------------------------------------------------- variants.py
class VariantsGrammar(unittest.TestCase):
    def test_real_file_parses_against_the_ledger(self):
        led = variants.ledger_variant_map(os.path.join(ROOT, "docs/design/m1-like-bench/HARDWARE-FACTS.md"))
        with open(os.path.join(M1B, "variants.conf"), encoding="utf-8") as f:
            sc = variants.parse(f.read(), led)
        self.assertIn("P1-smoke-trap", sc)
        self.assertEqual(sc["P1-smoke-notc"].cpuif, "trap-notc")
        self.assertEqual(sc["P1-smoke-notc"].declared["G7"], "PASS")          # inherited from the base
        self.assertEqual(sc["P1-hf17-ignored"].declared["B4"], "DIAG-FAIL(spurious=[1-9])")
        self.assertEqual(sc["P1-hf17-ignored"].wm1_var(), "HF-17=gate-ignored")

    def bad(self, text, frag, led=None):
        with self.assertRaises(variants.ConfError) as cm:
            variants.parse(text, led)
        self.assertIn(frag, str(cm.exception))

    def test_scenario_without_declared_outcome(self):
        self.bad("P1-x smp=1\n", "declares no outcome")

    def test_bad_scenario_id(self):
        self.bad("smoke G1=PASS\n", "bad scenario id")

    def test_duplicate_scenario(self):
        self.bad("P1-x G1=PASS\nP1-x G1=PASS\n", "duplicate")

    def test_same_needs_a_base(self):
        self.bad("P1-x B3=SAME\n", "needs base")

    def test_unknown_base(self):
        self.bad("P1-x base=P1-y G1=PASS\n", "not defined above")

    def test_bad_outcome(self):
        self.bad("P1-x G1=MAYBE\n", "bad outcome")

    def test_unknown_key(self):
        self.bad("P1-x colour=red G1=PASS\n", "unknown key or check")

    def test_unknown_variant_name_against_the_ledger(self):
        led = {"HF-17": ["gate-closed-masks", "gate-ignored", "gate-inverted"]}
        self.bad("P1-x var=HF-17=gate-sideways G1=PASS\n", "no variant 'gate-sideways'", led)
        self.bad("P1-x var=HF-01=x G1=PASS\n", "no variants in the ledger", led)

    def test_empty_lines_and_comments(self):
        sc = variants.parse("\n# nothing\nP1-a G1=PASS   # trailing\n\n")
        self.assertEqual(list(sc), ["P1-a"])

    def test_step_key(self):
        scen = variants.parse("P1-a smp=1 step=3 G1=PASS\nP1-b base=P1-a G1=PASS\nP1-c smp=1 G1=PASS\n")
        self.assertEqual(scen["P1-a"].step, 3)
        self.assertEqual(scen["P1-b"].step, 3)      # inherited from the base
        self.assertIsNone(scen["P1-c"].step)        # absent = the harness default
        for bad in ("step=0", "step=6", "step=x"):
            with self.assertRaises(variants.ConfError):
                variants.parse("P1-a %s G1=PASS\n" % bad)

    def test_no_baseline_outcome_parses(self):
        self.assertEqual(variants.parse("P1-a T1=NO-BASELINE\n")["P1-a"].declared["T1"], "NO-BASELINE")

    def test_real_file_step_plumbing(self):
        text = open(os.path.join(M1B, "variants.conf")).read()
        scen = variants.parse(text)
        self.assertEqual((scen["P1-smoke-trap-s3"].step, scen["P1-smoke-notc-s3"].step, scen["P1-smoke-trap"].step), (3, 3, None))
        self.assertEqual(scen["P1-smoke-trap-s3"].declared["T1"], "PASS")
        self.assertEqual(scen["P1-smoke-trap"].declared["T1"], "NO-BASELINE")
        self.assertEqual(scen["P1-smoke-notc"].declared["T1"], "NO-BASELINE")

    def test_cli_shell_prints_the_step(self):
        for sid, want in (("P1-smoke-trap-s3", "STEP=3\n"), ("P1-smoke-trap", "STEP=\n")):
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(variants.main([os.path.join(M1B, "variants.conf"), "--shell", sid]), 0)
            self.assertIn(want, out.getvalue())

    def test_run_script_passes_one_step_argument(self):
        sh = open(os.path.join(M1B, "run-m1like.sh")).read()
        self.assertEqual(sh.count("wel2.step="), 2)   # one comment and the one argument built from $STEP
        self.assertIn('wel2.step=$STEP', sh)
        self.assertNotIn('wel2.step=4"', sh)
        self.assertIn('echo "step=$STEP"', sh)

    def test_cli_shell_output(self):
        out = io.StringIO()
        with redirect_stdout(out):
            rc = variants.main([os.path.join(M1B, "variants.conf"), "--shell", "P1-hf17-ignored"])
        self.assertEqual(rc, 0)
        self.assertIn("VAR=HF-17=gate-ignored", out.getvalue())
        self.assertIn("CPUIF=trap", out.getvalue())


# ---------------------------------------------------------------- checks.py + report.py
GOOD_UART = """\
Watari EL2: platform m1 (apple,aic found)
Watari EL2: AIC at 0x000000023b100000
Watari EL2: cores (redistributors) = 0x0000000000000008
Watari EL2: HCR_EL2.E2H = 0x1
Watari EL1: G1 PASS a
Watari EL1: G2 PASS a
Watari EL1: G3 PASS a
Watari EL1: G4 PASS a
Watari EL1: G5a PASS a
Watari EL1: G5b PASS a
Watari EL1: G6 PASS a
Watari EL1: G7 PASS TICKS 5
Watari EL1: G8 PASS a
Watari EL1: G9 SKIP one core
Watari EL1: G10 SKIP one core
Watari EL1: G11 PASS a
Watari EL1: G12 SKIP no framebuffer
Watari EL1: SUMMARY
Watari EL2: stats: M1 FIQs = 0x0000000000000005
Watari EL2: stats: OTHER TRAPPED ICC ACCESSES = 0x000000000000000e
Watari EL2: stats: SPURIOUS = 0x0000000000000000
Watari EL2: stats: STORMS = 0x0000000000000000
"""
GOOD_ERR = "WM1-HYP HF-17 gate-closed-masks\nWM1-TRACE counters timer_fiq0=5 timer_fiq=5 gic_ppi_timer=0\n"


def make_run(root, scenario, uart, err, cpuif="trap", kind="layer", timed_out=0, stamp="20261128T000000Z", smp=1, step=4):
    d = os.path.join(root, "%s-%s" % (scenario, stamp))
    os.makedirs(d)
    with open(os.path.join(d, "meta.txt"), "w") as f:
        f.write("scenario=%s\nkind=%s\ncpuif=%s\nsmp=%d\ntimed_out=%d\n" % (scenario, kind, cpuif, smp, timed_out))
        if step is not None:
            f.write("step=%s\n" % step)
    with open(os.path.join(d, "uart.txt"), "w") as f:
        f.write(uart)
    with open(os.path.join(d, "qemu.err"), "w") as f:
        f.write(err)
    return d


def run_report(logs, only=None):
    out = io.StringIO()
    argv = ["--logs", logs]
    if only:
        argv += ["--only", only]
    with redirect_stdout(out):
        rc = report.main(argv)
    return rc, out.getvalue()


class Judges(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def judge(self, uart, err, **kw):
        d = make_run(self.tmp, "P1-smoke-trap", uart, err, **kw)
        return checks.judge_run(d)

    def test_good_run(self):
        res, meta, hyp = self.judge(GOOD_UART, GOOD_ERR)
        for k in ("G1", "G7", "G11", "B1", "B2", "B3", "B4"):
            self.assertEqual(res[k][0], "PASS", (k, res[k]))
        self.assertEqual(res["T1"][0], "NO-BASELINE")   # default make_run step is 4: no hardware value
        self.assertEqual(res["G9"][0], "SKIP")
        self.assertEqual(hyp, [("HF-17", "gate-closed-masks")])

    def test_trap_count_calibration(self):
        res, _, _ = self.judge(GOOD_UART.replace("0x000000000000000e", "0x0000000000000006"), GOOD_ERR, step=3)
        self.assertEqual(res["T1"][0], "FAIL")
        res, _, _ = self.judge(GOOD_UART, GOOD_ERR, step=3, stamp="20261128T000001Z")
        self.assertEqual(res["T1"][0], "PASS")
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-smoke-notc", GOOD_UART.replace("0x000000000000000e", "0x0000000000000006"), GOOD_ERR, cpuif="trap-notc", step=3))
        self.assertEqual(res["T1"][0], "PASS")

    def test_step3_trap_with_the_step4_count_fails(self):
        res, _, _ = self.judge(GOOD_UART.replace("0x000000000000000e", "0x0000000000000018"), GOOD_ERR, step=3)
        self.assertEqual(res["T1"][0], "FAIL")
        self.assertIn("0x18", res["T1"][1])

    def test_step4_has_no_baseline(self):
        res, _, _ = self.judge(GOOD_UART.replace("0x000000000000000e", "0x0000000000000018"), GOOD_ERR, step=4)
        self.assertEqual(res["T1"][0], "NO-BASELINE")
        self.assertIn("0x18", res["T1"][1])
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-smoke-notc", GOOD_UART.replace("0x000000000000000e", "0x0000000000000006"), GOOD_ERR, cpuif="trap-notc", step=4))
        self.assertEqual(res["T1"][0], "NO-BASELINE")

    def test_step4_value_0xe_is_still_no_baseline(self):
        res, _, _ = self.judge(GOOD_UART, GOOD_ERR, step=4)
        self.assertEqual(res["T1"][0], "NO-BASELINE")

    def test_old_meta_without_step_defaults_to_4_with_one_core(self):
        res, _, _ = self.judge(GOOD_UART, GOOD_ERR, step=None)
        self.assertEqual(res["T1"][0], "NO-BASELINE")
        self.assertEqual(checks.effective_step({"smp": "8", "kind": "layer"}), None)
        self.assertEqual(checks.effective_step({"smp": "8", "step": "5"}), 5)

    def test_timer_reached_the_gic_fails_b3(self):
        res, _, _ = self.judge(GOOD_UART, GOOD_ERR.replace("gic_ppi_timer=0", "gic_ppi_timer=2"))
        self.assertEqual(res["B3"][0], "FAIL")

    def test_spurious_fiq_fails_b4(self):
        res, _, _ = self.judge(GOOD_UART.replace("SPURIOUS = 0x0000000000000000", "SPURIOUS = 0x0000000000000003"), GOOD_ERR)
        self.assertEqual(res["B4"][0], "FAIL")

    def test_missing_line_is_skip_never_pass(self):
        res, _, _ = self.judge(GOOD_UART.replace("HCR_EL2.E2H = 0x1\n", ""), GOOD_ERR)
        self.assertEqual(res["B2"][0], "SKIP")

    def test_hang_run(self):
        res, _, _ = self.judge("Watari EL2: platform m1 (apple,aic found)\nWatari EL2: AIC at 0x23b100000\n", "", timed_out=1)
        self.assertEqual(res["G7"][0], "HANG")
        self.assertEqual(res["B3"][0], "HANG")

    def test_truncated_log(self):
        res, _, _ = self.judge(GOOD_UART[:200], GOOD_ERR)
        self.assertIn(res["B3"][0], ("SKIP", "FAIL"))

    def test_g1_does_not_match_g10(self):
        res, _, _ = self.judge("Watari EL1: G10 PASS x\n", GOOD_ERR)
        self.assertNotIn("G1", res)


class Report(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def test_baseline_only_is_bench_consistent(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        rc, out = run_report(self.tmp, "P1-smoke-trap")
        self.assertEqual(rc, 0, out)
        self.assertIn("bench-consistent: every declared outcome", out)
        self.assertIn("WM1-HYP lines of the run: 1", out)
        self.assertIn("not **verified**", out)

    def test_run_option_judges_only_that_run_directory(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART.replace("G7 PASS", "G7 FAIL"), GOOD_ERR, stamp="20261128T000000Z")
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR, stamp="20261129T000000Z")
        # the pooled report judges the latest run and flags the disagreement between the two
        rc, out = run_report(self.tmp, "P1-smoke-trap")
        self.assertEqual(rc, 1)
        self.assertIn("**DIFFER**", out)
        for sel in ("20261129T000000Z", "P1-smoke-trap-20261129T000000Z", os.path.join(self.tmp, "P1-smoke-trap-20261129T000000Z")):
            o = io.StringIO()
            with redirect_stdout(o):
                rc = report.main(["--logs", self.tmp, "--run", sel])
            self.assertEqual(rc, 0, o.getvalue())
            self.assertIn("1 run only", o.getvalue())
            self.assertNotIn("DIFFER", o.getvalue())
        o = io.StringIO()
        with redirect_stdout(o):
            rc = report.main(["--logs", self.tmp, "--run", "20261128T000000Z"])
        self.assertEqual(rc, 1)
        o = io.StringIO()
        with redirect_stdout(o):
            rc = report.main(["--logs", self.tmp, "--run", "nope"])
        self.assertEqual(rc, 2)

    def test_step3_scenario_is_judged_against_the_m1_value(self):
        s3 = GOOD_UART.replace("G7 PASS TICKS 5", "G7 NOT RUN").replace("G8 PASS a", "G8 NOT RUN").replace("G9 SKIP one core", "G9 NOT RUN") \
                      .replace("G10 SKIP one core", "G10 NOT RUN").replace("G12 SKIP no framebuffer", "G12 NOT RUN")
        make_run(self.tmp, "P1-smoke-trap-s3", s3, GOOD_ERR, step=3)
        rc, out = run_report(self.tmp, "P1-smoke-trap-s3")
        self.assertEqual(rc, 0, out)
        shutil.rmtree(self.tmp); os.makedirs(self.tmp)
        make_run(self.tmp, "P1-smoke-trap-s3", s3.replace("0x000000000000000e", "0x0000000000000018"), GOOD_ERR, step=3)
        rc, out = run_report(self.tmp, "P1-smoke-trap-s3")
        self.assertEqual(rc, 1, out)
        self.assertIn("T1: declared PASS, observed FAIL", out)

    def test_declared_outcome_not_met_is_a_finding(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART.replace("G7 PASS", "G7 FAIL"), GOOD_ERR)
        rc, out = run_report(self.tmp, "P1-smoke-trap")
        self.assertEqual(rc, 1)
        self.assertIn("**DIFF**", out)
        self.assertIn("NOT bench-consistent", out)

    def test_variant_with_declared_diag_fail(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        bad = GOOD_UART.replace("SPURIOUS = 0x0000000000000000", "SPURIOUS = 0x0000000000000009")
        make_run(self.tmp, "P1-hf17-ignored", bad, GOOD_ERR.replace("gate-closed-masks", "gate-ignored"))
        rc, out = run_report(self.tmp, "P1-hf17-ignored")
        self.assertEqual(rc, 0, out)
        self.assertIn("| B4 | DIAG-FAIL(spurious=[1-9]) | FAIL | ok |", out)
        self.assertIn("| B3 | SAME | PASS | ok |", out)

    def test_same_without_a_base_run_is_a_diff(self):
        make_run(self.tmp, "P1-hf17-ignored", GOOD_UART, GOOD_ERR)
        rc, out = run_report(self.tmp, "P1-hf17-ignored")
        self.assertEqual(rc, 1)
        self.assertIn("no base run", out)

    def test_inverted_gate_hang_is_recorded_as_finding(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        make_run(self.tmp, "P1-hf17-inverted", "Watari EL2: platform m1 (apple,aic found)\n", "", timed_out=1)
        rc, out = run_report(self.tmp, "P1-hf17-inverted")
        self.assertIn("finding: HANG", out)

    def test_sensitivity_counts_changed_checks(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        bad = GOOD_UART.replace("SPURIOUS = 0x0000000000000000", "SPURIOUS = 0x0000000000000009")
        make_run(self.tmp, "P1-hf17-ignored", bad, GOOD_ERR)
        rc, out = run_report(self.tmp)
        self.assertRegex(out, r"\| HF-17 \| 1 \| our software depends on this assumption \|")

    def test_dead_fact(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        make_run(self.tmp, "P1-hf19-gated", GOOD_UART, GOOD_ERR)
        rc, out = run_report(self.tmp)
        self.assertRegex(out, r"\| HF-19 \| 0 \| dead fact")

    def test_reproducibility(self):
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR, stamp="20261128T000000Z")
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR, stamp="20261128T000100Z")
        rc, out = run_report(self.tmp, "P1-smoke-trap")
        self.assertIn("2 runs, verdicts identical", out)
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART.replace("G8 PASS", "G8 FAIL"), GOOD_ERR, stamp="20261128T000200Z")
        rc, out = run_report(self.tmp, "P1-smoke-trap")
        self.assertIn("**DIFFER**", out)
        self.assertEqual(rc, 1)

    def test_same_with_a_skipping_or_failing_base_is_a_diff(self):
        # item 9: SKIP/SKIP must not read as "same"
        no_e2h = GOOD_UART.replace("HCR_EL2.E2H = 0x1\n", "")
        make_run(self.tmp, "P1-smoke-trap", no_e2h, GOOD_ERR)
        make_run(self.tmp, "P1-hf08-writable", no_e2h, GOOD_ERR)
        rc, out = run_report(self.tmp, "P1-hf08-writable")
        self.assertEqual(rc, 1)
        self.assertIn("SAME needs a PASSing base", out)

    def test_diag_fail_does_not_match_the_zero_statistic(self):
        # item 10: the always-printed "SPURIOUS = 0" line must not satisfy DIAG-FAIL(spurious=[1-9])
        make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR)
        storm = GOOD_UART.replace("STORMS = 0x0000000000000000", "STORMS = 0x0000000000000004")
        make_run(self.tmp, "P1-hf17-ignored", storm, GOOD_ERR)
        rc, out = run_report(self.tmp, "P1-hf17-ignored")
        self.assertEqual(rc, 1)
        self.assertIn("| B4 | DIAG-FAIL(spurious=[1-9]) | FAIL | **DIFF** |", out)

    def test_timed_out_run_is_all_hang(self):
        # item 11: a run that never reached SUMMARY keeps no earlier PASS
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-smoke-trap", GOOD_UART.replace("Watari EL1: SUMMARY\n", ""), GOOD_ERR, timed_out=1))
        self.assertTrue(all(v[0] == "HANG" for v in res.values()), res)

    def test_b1_core_count_is_the_fdt_core_count(self):
        # item 12 (recalibrated 2026-11-29): the layer counts the 8 redistributors of the j293 FDT whatever -smp is
        one = GOOD_UART.replace("0x0000000000000008\nWatari EL2: HCR", "0x0000000000000001\nWatari EL2: HCR")
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-smoke-trap", GOOD_UART, GOOD_ERR))
        self.assertEqual(res["B1"][0], "PASS")
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-smoke-notc", GOOD_UART, GOOD_ERR, smp=1))
        self.assertEqual(res["B1"][0], "PASS")
        res, _, _ = checks.judge_run(make_run(self.tmp, "P1-conf2", one, GOOD_ERR, smp=1))
        self.assertEqual(res["B1"][0], "FAIL")

    def test_empty_logs_dir(self):
        rc, out = run_report(self.tmp)
        self.assertEqual(rc, 1)
        self.assertIn("No scenario", out)


# ---------------------------------------------------------------- conform_check.py
def conf_log(missing=(), override=None, end=True, timeout=False):
    gold = conform_check.parse_golden(os.path.join(M1B, "conform-golden.txt"))
    lines = ["WM1-CONF BEGIN"]
    for hid, name, val, _ in gold:
        if (hid, name) in missing:
            continue
        v = (override or {}).get((hid, name), val)
        lines.append("WM1-CONF %s %s=%s" % (hid, name, v))
    if timeout:
        lines.append("WM1-CONF TIMEOUT core=3")
    if end:
        lines.append("WM1-CONF END")
    return "\n".join(lines) + "\n"


class Conform(unittest.TestCase):
    def check(self, text):
        gold = conform_check.parse_golden(os.path.join(M1B, "conform-golden.txt"))
        return conform_check.check(text, gold)

    def test_golden_file_parses_and_covers_the_hw_rows(self):
        gold = conform_check.parse_golden(os.path.join(M1B, "conform-golden.txt"))
        ids = {g[0] for g in gold}
        for need in ("HF-01", "HF-02", "HF-03", "HF-04", "HF-05", "HF-06", "HF-07", "HF-08", "HF-10", "HF-11", "HF-12"):
            self.assertIn(need, ids)

    def test_all_ok(self):
        ok, out = self.check(conf_log())
        self.assertTrue(ok)
        self.assertTrue(any(l == "conform ok HF-01 core4.midr" for l in out))
        self.assertTrue(any(l.startswith("conform ok (asm) HF-16") for l in out))

    def test_wrong_value_midr_on_cpu_max(self):
        ok, out = self.check(conf_log(override={("HF-01", "core0.midr"): "00000000411fd0b1"}))
        self.assertFalse(ok)
        self.assertTrue(any(l.startswith("conform FAIL HF-01 core0.midr: got 00000000411fd0b1") for l in out))

    def test_missing_row(self):
        ok, out = self.check(conf_log(missing={("HF-07", "ich_vtr")}))
        self.assertFalse(ok)
        self.assertIn("conform MISSING HF-07 ich_vtr", out)

    def test_not_finished_and_timeout(self):
        ok, out = self.check(conf_log(end=False))
        self.assertFalse(ok)
        ok, out = self.check(conf_log(timeout=True))
        self.assertFalse(ok)

    def test_cr_tolerance(self):
        ok, _ = self.check(conf_log().replace("\n", "\r\n"))
        self.assertTrue(ok)

    def test_bad_golden_line(self):
        with tempfile.NamedTemporaryFile("w", suffix=".txt", delete=False) as f:
            f.write("HF-01 core0.midr=12 hw\n")
        try:
            with self.assertRaises(ValueError):
                conform_check.parse_golden(f.name)
        finally:
            os.unlink(f.name)


# ---------------------------------------------------------------- park.S, interpreted
@unittest.skipUnless(os.path.exists(LLVM + "/llvm-objdump") and shutil.which("ld.lld"), "LLVM toolchain not installed")
class ParkStub(unittest.TestCase):
    """The stub is assembled for real; its disassembly is then executed by a 12-instruction interpreter, once per core."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.mkdtemp()
        subprocess.run([os.path.join(M1B, "build-park.sh"), cls.tmp], check=True, capture_output=True)
        dis = subprocess.run([LLVM + "/llvm-objdump", "-d", "--no-show-raw-insn", os.path.join(cls.tmp, "park.elf")],
                             check=True, capture_output=True, text=True).stdout
        cls.prog = []
        for l in dis.splitlines():
            m = re.match(r"\s*([0-9a-f]+):\s+(\w+)\s*(.*?)\s*(?://.*)?$", l)
            if m:
                cls.prog.append((int(m.group(1), 16), m.group(2), m.group(3)))

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp)

    def run_core(self, mpidr, base, mem):
        """Execute until br; return (slot address read, branch target)."""
        reg = {"xzr": 0}
        pcs = {a: i for i, (a, _, _) in enumerate(self.prog)}
        pc = self.prog[0][0]
        read = []
        for _ in range(200):
            i = pcs[pc]
            _, op, args = self.prog[i]
            a = [x.strip() for x in re.split(r",\s*(?![^\[]*\])", args)] if args else []
            nxt = pc + 4
            def val(s):
                if s.startswith("#"):
                    return int(s[1:], 0)
                return reg[s] if s in reg else int(s, 0)
            if op == "mrs":
                reg[a[0]] = mpidr
            elif op == "ubfx":
                lsb, w = int(a[2][1:]), int(a[3][1:])
                reg[a[0]] = (reg[a[1]] >> lsb) & ((1 << w) - 1)
            elif op == "cbz":
                if reg[a[0]] == 0:
                    nxt = int(a[1].split()[0], 0)
            elif op == "cbnz":
                if reg[a[0]] != 0:
                    nxt = int(a[1].split()[0], 0)
            elif op == "b":
                nxt = int(a[0].split()[0], 0)
            elif op == "add":
                if len(a) == 4:      # add x3, x3, x1, lsl #3
                    reg[a[0]] = reg[a[1]] + (reg[a[2]] << int(a[3].split("#")[1]))
                else:
                    reg[a[0]] = reg[a[1]] + val(a[2])
            elif op == "sub":
                imm = val(a[2].split(",")[0]) if "lsl" not in args else 0x1000
                reg[a[0]] = reg[a[1]] - (0x1000 if "lsl #12" in args else imm)
            elif op == "adr":
                reg[a[0]] = int(a[1].split()[0], 0) - 0x200000 + base
            elif op == "wfe":
                pass
            elif op == "ldr":
                addr = reg[a[1].strip("[]")]
                read.append(addr)
                reg[a[0]] = mem.get(addr, 0)
            elif op == "mov":
                reg[a[0]] = val(a[1]) if a[1] != "xzr" else 0
            elif op == "br":
                return read[-1], reg[a[0]]
            else:
                self.fail("interpreter: unexpected instruction %s %s" % (op, args))
            pc = nxt
            if pc not in pcs and pc - self.prog[0][0] >= 4 * len(self.prog):
                self.fail("ran off the end")
        self.fail("did not release (the spin loop spins while its slot is zero)")

    def test_core_index_and_slot_for_all_eight_cores(self):
        base = 0x800002000                      # the bench loads the stub at ram-base + 0x2000
        spin = base - 0x1000                    # SPIN_BASE = ram-base + 0x1000
        mpidr = [0x80000000, 0x80000001, 0x80000002, 0x80000003, 0x80010100, 0x80010101, 0x80010102, 0x80010103]
        for idx, m in enumerate(mpidr):
            slot_addr = spin + 8 * idx
            got_slot, target = self.run_core(m, base, {slot_addr: 0xdead0000 + idx})
            self.assertEqual(got_slot, slot_addr, "core %d polls the wrong slot" % idx)
            self.assertEqual(target, 0xdead0000 + idx)

    def test_slot_zero_keeps_spinning(self):
        with self.assertRaises(AssertionError):
            self.run_core(0x80000001, 0x800002000, {})


# ---------------------------------------------------------------- dtb-fixup.sh
@unittest.skipUnless(shutil.which("dtc") and shutil.which("fdtput") and shutil.which("fdtget"), "dtc not installed")
class DtbFixup(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()

    def tearDown(self):
        shutil.rmtree(self.tmp)

    def run_fixup(self, *extra):
        return subprocess.run([os.path.join(M1B, "dtb-fixup.sh"), "--out", self.tmp, *extra], capture_output=True, text=True)

    def get(self, node, prop, t="x"):
        return subprocess.run(["fdtget", "-t", t, os.path.join(self.tmp, "j293-bench.dtb"), node, prop],
                              capture_output=True, text=True, check=True).stdout.split()

    def test_memory_cpu_release_and_reserved(self):
        r = self.run_fixup("--ram-base", "0x800000000", "--ram-size", "0x40000000")
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.get("/memory@800000000", "reg"), ["8", "0", "0", "40000000"])
        spin = 0x800001000
        self.assertEqual(self.get("/cpus/cpu@0", "cpu-release-addr"), ["0", "0"])      # the boot core is not released
        for node, idx in (("cpu@1", 1), ("cpu@3", 3), ("cpu@10100", 4), ("cpu@10103", 7)):
            want = spin + 8 * idx
            self.assertEqual(self.get("/cpus/" + node, "cpu-release-addr"), ["%x" % (want >> 32), "%x" % (want & 0xffffffff)], node)
        self.assertEqual(self.get("/reserved-memory/spin-table@800001000", "reg"), ["8", "1000", "0", "2000"])
        self.assertEqual(subprocess.run(["fdtget", os.path.join(self.tmp, "j293-bench.dtb"), "/chosen/framebuffer@0", "status"],
                                        capture_output=True, text=True).stdout.strip(), "disabled")

    def test_layer_region(self):
        layer = os.path.join(self.tmp, "layer.bin")
        with open(layer, "wb") as f:
            f.write(b"\0" * 40000)
        r = self.run_fixup("--layer", layer)
        self.assertEqual(r.returncode, 0, r.stderr)
        self.assertEqual(self.get("/reserved-memory/watari-layer@800080000", "reg"), ["8", "80000", "0", "c000"])

    def test_ram_base_must_be_1gib_aligned(self):
        r = self.run_fixup("--ram-base", "0x800100000")
        self.assertEqual(r.returncode, 2)
        self.assertIn("multiple of 1 GiB", r.stderr)

    def test_missing_out_is_a_usage_error(self):
        r = subprocess.run([os.path.join(M1B, "dtb-fixup.sh")], capture_output=True, text=True)
        self.assertEqual(r.returncode, 2)

    def test_deterministic(self):
        self.run_fixup()
        a = open(os.path.join(self.tmp, "j293-bench.dtb"), "rb").read()
        self.run_fixup()
        b = open(os.path.join(self.tmp, "j293-bench.dtb"), "rb").read()
        self.assertEqual(a, b)


if __name__ == "__main__":
    unittest.main()
