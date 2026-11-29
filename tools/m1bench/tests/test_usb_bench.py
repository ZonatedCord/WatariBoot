# SPDX-License-Identifier: MIT
"""Host tests (no QEMU) of part 3 of the M1-like bench: the USB checks of checks.py, the probe scenarios of variants.conf and
the probe build. The central test replays an EMULATION of the probe and of the DART/DWC3 model (written here from the ledger rows,
following el2/guest/bench/usbprobe.c step by step) through the judge and compares the verdicts with the outcomes DECLARED in
variants.conf for every part-3 scenario: it ties the declarations to the expectation table of checks.py. It cannot prove that the
real QEMU device behaves like the emulation: that is the job of the build window W3."""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
M1B = os.path.dirname(HERE)
ROOT = os.path.normpath(os.path.join(M1B, "..", ".."))
sys.path.insert(0, M1B)
import checks  # noqa: E402
import report  # noqa: E402
import variants  # noqa: E402

LLVM = "/opt/homebrew/opt/llvm/bin"
FLAG = 0x80000000


def h(v):
    return "0x%016x" % v


class Emu:
    """The probe (usbprobe.c) running against the model (watari_m1_dart.c, watari_m1_dwc3.c), by variants."""

    def __init__(self, var, mode):
        self.var, self.mode = var, mode
        self.lines = []
        st = var.get("HF-33", "unlocked-bypass")
        self.state = st
        self.locked = st.startswith("locked")
        self.bypass_ok = st != "no-bypass-support"
        self.tcr_bypass = [st in ("unlocked-bypass", "locked-bypass", "error-pending")] * 2
        self.stream_on = [True, var.get("HF-61") != "stream-disabled"]
        if not self.stream_on[1] and st not in ("error-pending", "no-bypass-support"):
            self.tcr_bypass[1] = st in ("unlocked-bypass", "locked-bypass")
        self.err = [0, 0]
        self.erradr = [0, 0]
        self.writes = [0, 0]
        self.rises = [0, 0]
        if st == "error-pending":
            for i in (0, 1):
                self.err[i] = FLAG | (i << 24) | 0x14
                self.erradr[i] = 0x1000
                self.rises[i] = 1
        self.irq781 = lambda: int(any(e & FLAG for e in self.err))

    def p(self, s):
        self.lines.append("WM1-USB " + s)

    def fault(self, inst, addr, code=0x11):
        if not self.err[inst] & FLAG:
            self.rises[inst] += 1
        if not self.err[inst] & FLAG or self.var.get("HF-45") == "latch-last":
            self.err[inst] = FLAG | (inst << 24) | code
            self.erradr[inst] = addr

    def dump(self, tag):
        shift = 12 if self.var.get("HF-44") == "shift12" else 14
        for i in (0, 1):
            self.p("%s%d params1=%s params2=%s config=%s streams=%s tcr0=%s tcr1=%s ttbr0=%s error=%s erroraddr=%s" % (
                tag, i, h(shift << 24), h(1 if self.bypass_ok else 0), h(0x8000 if self.locked else 0),
                h((1 << i) if self.stream_on[i] else 0), h(0), h(0), h(0), h(self.err[i]), h(self.erradr[i])))

    def verdict(self, i):
        if self.err[i] & FLAG:
            return "ErrorPending"
        if not self.bypass_ok:
            return "NoBypassSupport"
        if self.tcr_bypass[i] and self.stream_on[i]:
            return "AlreadyBypass"
        return "LockedTranslating" if self.locked else "CanSetBypass"

    def init(self):
        v = self.var
        if v.get("HF-51") == "unsupported-id":
            return "unsupported"
        if v.get("HF-55") == "core-reset-stuck":
            return "timeout dwc3-reset"
        ac = 0 if v.get("HF-53") == "ac64-off" else 1
        self.p("xhci caplength=0x40 hciversion=0x100 hccparams1=%s ac64=%s" % (h(0x80000 | ac), h(ac)))
        if v.get("HF-55") == "hch-never-set":
            return "timeout xhci-halt"
        if v.get("HF-55") == "cnr-stuck":
            return "timeout xhci-ready"
        return None

    def dma(self, mode, bus, arrived, reason=None):
        if reason:
            self.p("dma mode=%s result=skipped reason=%s" % (mode, reason))
            return
        self.p("dma mode=%s bus=%s above4g=%d result=%s cc=%s irq777=%s irq777_ack=0x0 irq781=%s" % (
            mode, h(bus), 1 if bus >= 1 << 32 else 0, "arrived" if arrived else "lost", h(1 if arrived else (1 << 64) - 1),
            h(1 if arrived else 0), h(self.irq781())))

    def dart1_blocks(self, addr):
        """The second DART blocks an access when its stream is not enabled (HF-57), if both DARTs are consulted (HF-54)."""
        v = self.var
        if self.stream_on[1] or v.get("HF-57") == "stream-disabled-passes" or v.get("HF-54") == "dart0-only":
            return False
        self.fault(1, addr)
        return True

    def run(self):
        v, mode = self.var, self.mode
        self.p("BEGIN mode=%s" % mode)
        self.dump("dart")
        verd = [self.verdict(0), self.verdict(1)]
        self.p("verdict dart0 " + verd[0])
        self.p("verdict dart1 " + verd[1])
        pre = 0x40 if (v.get("HF-56") == "xhci-always-visible" or v.get("HF-50") == "host-at-handover") else 0
        self.p("dwc3 gsnpsid=%s gctl=%s ghwparams0=%s xhci_pre_caplen=%s" % (h(0x5533330a), h(0x2000), h(36 << 24), h(pre)))
        bad = self.init()
        if bad:
            self.p("init FAIL " + bad)
            self.dma("bypass", 0, False, "init-failed")
            self.p("END")
            return
        self.p("init ok")
        if mode == "bypass":
            self.run_bypass(verd)
        else:
            self.run_translate()
        self.dump("dart-after")
        self.p("END")

    def run_bypass(self, verd):
        v = self.var
        okv = [x in ("AlreadyBypass", "CanSetBypass") for x in verd]
        if not all(okv):
            self.dma("bypass", 0, False, verd[0] if not okv[0] else verd[1])
            return
        busy_ok = True
        for i in (0, 1):
            if verd[i] == "CanSetBypass":
                if self.stream_on[i]:
                    self.writes[i] += 1
                    self.tcr_bypass[i] = True
                ok = v.get("HF-46") != "stuck-busy"
                self.p("invalidate dart%d %s" % (i, "ok" if ok else "timeout"))
                busy_ok = busy_ok and ok
        self.dump("dart-set")
        if not busy_ok:
            self.dma("bypass", 0, False, "timeout-dart-busy")
        elif v.get("HF-53") == "ac64-off":
            self.dma("bypass", 0, False, "ac64-0-fail-early")
        elif v.get("HF-52") == "aw32":
            self.dma("bypass", 0, False, "axi-32-fail-early")
        else:
            w = v.get("HF-32", "full36")
            addr = 0x801000000
            ok = w != "fault"
            if w == "fault":
                self.fault(0, addr)
            elif self.dart1_blocks(addr):
                ok = False
            self.dma("bypass", addr, ok and w == "full36")

    def run_translate(self):
        v = self.var
        if v.get("HF-44") == "shift12":
            self.dma("translate", 0, False, "page-shift-mismatch")
            return
        ok = True
        before = any(e & FLAG for e in self.err)
        for i in (0, 1):
            if self.locked:
                if v.get("HF-47") == "write-raises-error":
                    self.fault(i, 0x100 + 4 * i, 0x19)
                ok = False
            else:
                self.writes[i] += 2
        self.dump("dart-set")
        if not ok:
            raised = any(e & FLAG for e in self.err) and not before
            self.dma("translate", 0, False, "dart-error-after-write" if raised else "tables-not-programmed")
            return
        busy = v.get("HF-46") != "stuck-busy"
        for i in (0, 1):
            self.p("invalidate dart%d %s" % (i, "ok" if busy else "timeout"))
        if not busy:
            self.dma("translate", 0, False, "timeout-dart-busy")
            return
        none = v.get("HF-34") == "no-translate"
        arrived = True
        if none:
            self.fault(0, 0x10002000)                  # the first DMA of the command: the ERST read
            arrived = False
        elif self.dart1_blocks(0x10002000):
            arrived = False
        self.dma("translate", 0x10000000, arrived)
        self.p("xhci caplength=0x40 hciversion=0x100 hccparams1=%s ac64=%s" % (h(0x80001), h(1)))
        if none:
            self.fault(0, 0x10002000, 0x11)            # second ERST read, same address
        self.fault(0, 0x18000000, 0x12)                # the command ring fetch at the unmapped IOVA
        self.dma("unmapped", 0x18000000, False)

    def logs(self):
        self.run()
        err = "WM1-HYP HF-33 %s\n" % self.state
        for i in (0, 1):
            err += "WM1-DART inst=%d writes=%d blocked=0 faults=0 irq_rises=%d ok=0 error=0x%x\n" % (i, self.writes[i], self.rises[i], self.err[i])
        return "\n".join(self.lines) + "\n", err


def meta_of(sc):
    return {"scenario": sc.id, "kind": "probe", "probe": sc.probe, "var": sc.wm1_var(), "timed_out": "0", "smp": "1", "cpuif": "trap"}


def judge(uart, err, meta):
    d = tempfile.mkdtemp()
    try:
        for name, text in (("meta.txt", "".join("%s=%s\n" % kv for kv in meta.items())), ("uart.txt", uart), ("qemu.err", err)):
            with open(os.path.join(d, name), "w") as f:
                f.write(text)
        return checks.judge_run(d)[0]
    finally:
        shutil.rmtree(d)


def load_conf():
    led = variants.ledger_variant_map(os.path.join(ROOT, "docs/design/m1-like-bench/HARDWARE-FACTS.md"))
    with open(os.path.join(M1B, "variants.conf"), encoding="utf-8") as f:
        return variants.parse(f.read(), led)


class DeclaredOutcomes(unittest.TestCase):
    def test_every_part3_scenario_matches_its_declaration(self):
        scen = load_conf()
        p3 = [s for s in scen.values() if s.kind == "probe"]
        self.assertGreaterEqual(len(p3), 28)
        observed = {}
        for s in p3:
            uart, err = Emu(dict(s.var), s.probe).logs()
            res = judge(uart, err, meta_of(s))
            observed[s.id] = res
            for chk, decl in s.declared.items():
                obs = res.get(chk, ("MISSING", ""))
                ok, note = report.evaluate(decl, obs, None, uart + err)
                self.assertTrue(ok, "%s %s: declared %s, observed %s (%s)" % (s.id, chk, decl, obs, note))
            self.assertEqual(set(res), set(checks.USB_CHECKS))
        # the bases are PASS on every check the build can judge
        self.assertEqual({k: v[0] for k, v in observed["P3-bypass-base"].items()},
                         {"U4": "PASS", "U5": "PASS", "U6": "PASS", "U7": "PASS", "U8": "PASS", "B10": "SKIP", "B11": "PASS"})

    def test_dead_and_live_rows(self):
        """Switching each of these rows changes a verdict in some scenario (a row nobody can see is a dead fact). HF-58, HF-59 and HF-60 are not exercised by the probe: listed in variants.conf."""
        scen = load_conf()
        live = {}
        for s in scen.values():
            if s.kind != "probe" or not s.base or not s.var:
                continue
            res = judge(*Emu(dict(s.var), s.probe).logs(), meta_of(s))
            base = scen[s.base]
            bres = judge(*Emu(dict(base.var), base.probe).logs(), meta_of(base))
            n = sum(1 for k in res if res[k][0] != bres[k][0])
            for hid, _ in s.var:
                live[hid] = live.get(hid, 0) + n
        for hid in ("HF-32", "HF-33", "HF-34", "HF-44", "HF-45", "HF-46", "HF-47", "HF-51", "HF-52", "HF-53", "HF-54", "HF-55", "HF-57", "HF-61"):
            self.assertGreater(live[hid], 0, hid)


class JudgeRules(unittest.TestCase):
    def run_one(self, var, mode="bypass", edit=None, err_edit=None, **meta_kw):
        uart, err = Emu(var, mode).logs()
        if edit:
            uart = edit(uart)
        if err_edit:
            err = err_edit(err)
        meta = {"scenario": "t", "kind": "probe", "probe": mode, "var": "+".join("%s=%s" % kv for kv in var.items()), "timed_out": "0"}
        meta.update(meta_kw)
        return judge(uart, err, meta)

    def test_good_run(self):
        res = self.run_one({})
        self.assertTrue(all(res[k][0] == "PASS" for k in ("U4", "U5", "U6", "U7", "U8", "B11")), res)

    def test_u4_wrong_verdict_fails(self):
        res = self.run_one({}, edit=lambda u: u.replace("verdict dart1 AlreadyBypass", "verdict dart1 CanSetBypass"))
        self.assertEqual(res["U4"][0], "FAIL")

    def test_u4_a_write_when_nothing_was_to_be_written_fails(self):
        res = self.run_one({}, err_edit=lambda e: e.replace("inst=0 writes=0", "inst=0 writes=1"))
        self.assertEqual(res["U4"][0], "FAIL")
        self.assertIn("else 0", res["U4"][1])

    def test_u4_can_set_bypass_needs_writes(self):
        res = self.run_one({"HF-33": "unlocked-translate-empty"}, err_edit=lambda e: e.replace("writes=1", "writes=0"))
        self.assertEqual(res["U4"][0], "FAIL")

    def test_u4_without_counters_is_skip_not_pass(self):
        res = self.run_one({}, err_edit=lambda e: "")
        self.assertEqual(res["U4"][0], "SKIP")

    def test_u4_invalidate_timeout_expected_only_with_the_variant(self):
        res = self.run_one({"HF-33": "unlocked-translate-empty"}, edit=lambda u: u.replace("invalidate dart0 ok", "invalidate dart0 timeout"))
        self.assertEqual(res["U4"][0], "FAIL")

    def test_u5_strings(self):
        for var, want in (({"HF-51": "unsupported-id"}, "unsupported"), ({"HF-55": "core-reset-stuck"}, "timeout dwc3-reset"),
                          ({"HF-55": "hch-never-set"}, "timeout xhci-halt"), ({"HF-55": "cnr-stuck"}, "timeout xhci-ready")):
            res = self.run_one(var)
            self.assertEqual(res["U5"][0], "PASS", (var, res["U5"]))
            self.assertIn(want, res["U5"][1])
        res = self.run_one({"HF-55": "hch-never-set"}, edit=lambda u: u.replace("timeout xhci-halt", "timeout dwc3-reset"))
        self.assertEqual(res["U5"][0], "FAIL")

    def test_u5_a_run_that_never_ends_fails(self):
        res = self.run_one({}, edit=lambda u: u.replace("WM1-USB END\n", ""))
        self.assertEqual(res["U5"][0], "FAIL")

    def test_u6_trunc32_and_fault(self):
        for w in ("trunc32", "fault"):
            res = self.run_one({"HF-32": w})
            self.assertEqual(res["U6"][0], "PASS", (w, res["U6"]))
            self.assertEqual(res["B11"][0], "FAIL")
            self.assertEqual(res["U8"][0], "PASS", (w, res["U8"]))
        # a model that lets the fault pass silently is caught
        res = self.run_one({"HF-32": "fault"}, edit=lambda u: u.replace("error=0x0000000080000011", "error=0x0000000000000000"))
        self.assertEqual(res["U6"][0], "FAIL")

    def test_u7_ac64(self):
        res = self.run_one({"HF-53": "ac64-off"})
        self.assertEqual((res["U7"][0], res["U6"][0], res["B11"][0]), ("PASS", "PASS", "SKIP"))
        res = self.run_one({"HF-53": "ac64-off"}, edit=lambda u: u.replace("ac64=0x0000000000000000", "ac64=0x0000000000000001"))
        self.assertEqual(res["U7"][0], "FAIL")

    def test_u8_storm_and_levels(self):
        res = self.run_one({"HF-32": "fault"}, err_edit=lambda e: e.replace("irq_rises=1", "irq_rises=9"))
        self.assertEqual(res["U8"][0], "FAIL")
        self.assertIn("storm", res["U8"][1])
        res = self.run_one({}, edit=lambda u: u.replace("irq777=0x0000000000000001", "irq777=0x0000000000000000"))
        self.assertEqual(res["U8"][0], "FAIL")
        res = self.run_one({"HF-33": "error-pending"})
        self.assertEqual(res["U8"][0], "SKIP")

    def test_translate_build(self):
        res = self.run_one({}, "translate")
        self.assertEqual((res["B10"][0], res["B11"][0], res["U6"][0], res["U8"][0]), ("PASS", "SKIP", "PASS", "PASS"))
        res = self.run_one({"HF-34": "no-translate"}, "translate")
        self.assertEqual((res["B10"][0], res["U6"][0]), ("FAIL", "PASS"))

    def test_abort_hang_and_missing_run(self):
        res = self.run_one({}, edit=lambda u: "WM1-USB ABORT esr=0x0000000096000010 elr=0x0000000800081000\n")
        self.assertTrue(all(v[0] == "FAIL" for v in res.values()))
        self.assertIn("wm1-usb=on", res["U4"][1])
        res = self.run_one({}, edit=lambda u: u[:200].split("WM1-USB BEGIN")[0] + "WM1-USB BEGIN mode=bypass\n", timed_out="1")
        self.assertTrue(all(v[0] == "HANG" for v in res.values()))
        res = self.run_one({}, edit=lambda u: "")
        self.assertTrue(all(v[0] == "SKIP" for v in res.values()))


class Grammar(unittest.TestCase):
    def test_probe_key_and_checks(self):
        sc = variants.parse("P3-a kind=probe probe=translate U4=PASS B10=PASS\nP3-b base=P3-a U6=PASS\n")
        self.assertEqual((sc["P3-a"].kind, sc["P3-a"].probe, sc["P3-b"].probe), ("probe", "translate", "translate"))
        self.assertEqual(variants.parse("P3-c kind=probe U7=PASS\n")["P3-c"].probe, "bypass")
        for bad, frag in (("P3-a kind=probe probe=sideways U4=PASS\n", "probe must be"), ("P3-a kind=probe smp=2 U4=PASS\n", "one core"),
                          ("P3-a kind=probe U9=PASS\n", "unknown key or check"), ("P3-a kind=usb U4=PASS\n", "kind must be")):
            with self.assertRaises(variants.ConfError) as cm:
                variants.parse(bad)
            self.assertIn(frag, str(cm.exception))

    def test_shell_prints_the_probe(self):
        import io
        from contextlib import redirect_stdout
        out = io.StringIO()
        with redirect_stdout(out):
            self.assertEqual(variants.main([os.path.join(M1B, "variants.conf"), "--shell", "P3-translate-base"]), 0)
        self.assertIn("KIND=probe", out.getvalue())
        self.assertIn("PROBE=translate", out.getvalue())

    def test_run_script_enables_the_model_for_probes(self):
        with open(os.path.join(M1B, "run-m1like.sh")) as f:
            sh = f.read()
        self.assertIn("wm1-usb=on", sh)
        self.assertIn("build-usbprobe.sh", sh)
        self.assertIn('echo "probe=$PROBE"', sh)


@unittest.skipUnless(os.path.exists(LLVM + "/clang"), "Homebrew LLVM not installed")
class ProbeBuild(unittest.TestCase):
    def test_both_builds_compile_and_start_with_the_image_header(self):
        d = tempfile.mkdtemp()
        try:
            for mode in ("bypass", "translate"):
                r = subprocess.run([os.path.join(ROOT, "el2/guest/bench/build-usbprobe.sh"), d, mode], capture_output=True, text=True,
                                   env={"PATH": "/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin"})
                self.assertEqual(r.returncode, 0, r.stderr)
                self.assertEqual(r.stderr.strip(), "", "the probe must compile without warnings: " + r.stderr)
                with open(os.path.join(d, "usbprobe.bin"), "rb") as f:
                    data = f.read()
                self.assertEqual(data[0x38:0x3c], b"ARM\x64")
                self.assertLess(len(data), 0x10000)
            self.assertIn(b"WM1-USB ", data)
        finally:
            shutil.rmtree(d)


if __name__ == "__main__":
    unittest.main()
