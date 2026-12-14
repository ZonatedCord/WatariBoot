#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""checks.py: judge one bench run from its logs (M1-like bench, P1-5).

Inputs of one run directory (written by run-m1like.sh):
    meta.txt   key=value lines: scenario, kind, cpuif, smp, var, timed_out (0|1), qemu_rc, commit, command
    uart.txt   the S5L UART log (layer output and the EL1 guest's "Watari EL1:" lines), CR removed or not
    qemu.err   QEMU's stderr: "WM1-HYP <id> <variant>" and "WM1-TRACE counters ..." lines

Verdicts per check: PASS, FAIL, SKIP, HANG, plus a short detail. The guest checks G1..G12 are read from the guest's own lines
(the same pattern as el2/boot/run-m1guest.sh). The bench checks are LOG JUDGES: they read lines the layer and the model
already print, so the layer and the guest stay untouched. The line patterns below are [hypothesis] taken from the layer's
documented statistics (re/m3a-day2-results.md); the first bench run calibrates them. A missing line gives SKIP with a
detail, never PASS.

    B1 identity     the layer chose the M1 platform, found the AIC at 0x23b100000 and 8 cores in the FDT
    B2 E2H view     the layer reports HCR_EL2.E2H = 1
    B3 timer FIQ    the guest timer reached the guest (G7 PASS), the layer counts M1 FIQs >= 3 and the model counted timer
                    FIQs >= 3 with 0 timer assertions on the GIC
    B4 gate closed  no spurious FIQ and no storm in the layer's statistics (a closed gate must keep a firing timer silent)
    T1 trap count   "OTHER TRAPPED ICC ACCESSES" = 0xE with cpuif trap, 0x6 with trap-notc, measured on the M1 at boot step 3
                    (rungs L3-trap, L3-trap-notc). The baseline is keyed by (cpuif, step): at any other step (step 4 counts more
                    accesses) no hardware value exists, T1 reports NO-BASELINE (neither PASS nor FAIL) and prints the observed value.
Standard library only.
"""
import os
import re

G_NAMES = ["G1", "G2", "G3", "G4", "G5a", "G5b", "G6", "G7", "G8", "G9", "G10", "G11", "G12"]
TRAPS_EXPECTED = {("trap", 3): 0xE, ("trap-notc", 3): 0x6}   # (cpuif, boot step) -> M1 value, re/m3a-day2-results.md L3 rows


def effective_step(meta):
    """Boot step of a run: meta step=, else the harness default of older runs (4 with one core, none otherwise)."""
    st = meta.get("step", "")
    if st.isdigit():
        return int(st)
    return 4 if meta.get("smp") == "1" and meta.get("kind", "layer") == "layer" else None


def read_kv(path):
    d = {}
    with open(path, encoding="utf-8", errors="replace") as f:
        for line in f:
            if "=" in line:
                k, v = line.rstrip("\n").split("=", 1)
                d[k.strip()] = v.strip()
    return d


def stat(text, name):
    """Value of a statistic line '<name> = <num>' (case-insensitive, last occurrence), or None."""
    vals = re.findall(r"%s\s*=\s*(0x[0-9a-fA-F]+|\d+)" % re.escape(name), text, flags=re.I)
    if not vals:
        return None
    return int(vals[-1], 0)


def counters(qemu_err):
    """The model's counters line: {'timer_fiq': n, 'gic_ppi_timer': n, ...} or None."""
    m = None
    for m in re.finditer(r"WM1-TRACE counters(.*)", qemu_err):
        pass
    if not m:
        return None
    return {k: int(v) for k, v in re.findall(r"(\w+)=(\d+)", m.group(1))}


def hyp_lines(qemu_err):
    return re.findall(r"^WM1-HYP (HF-\d+) (\S+)", qemu_err, flags=re.M)


def judge_guest(uart):
    out = {}
    for g in G_NAMES:
        m = re.search(r"(?:^|[: ])%s (PASS|FAIL|SKIP|NOT RUN) ?(.*)" % g, uart, flags=re.M)
        if m:
            # calibrated on the run of 2026-11-29: a check the boot ladder step does not reach is printed "Gn NOT RUN"
            out[g] = ("SKIP" if m.group(1) == "NOT RUN" else m.group(1), m.group(2).strip()[:60])
    return out


def judge_bench(uart, qemu_err, cpuif, guest, smp=None, step=None):
    out = {}
    # B1 (the "cores (redistributors) = N" line is the layer's count of physical cores = -smp [hypothesis: calibrate on the first run])
    # calibrated on the run of 2026-11-29: the layer prints "platform = M1" (the older pattern stays accepted)
    ok_plat = re.search(r"platform m1 \(apple,aic found\)|platform = M1\b", uart)
    ok_aic = re.search(r"AIC at 0x0*23b100000", uart, flags=re.I)
    cores = re.search(r"cores \(redistributors\)\s*=\s*(0x[0-9a-fA-F]+|\d+)", uart, flags=re.I)
    n_cores = int(cores.group(1), 0) if cores else None
    # the layer counts the redistributors it finds in the FDT: the 8 cores of the j293 tree whatever -smp is (calibrated 2026-11-29)
    want_cores = 8
    if not (ok_plat or ok_aic):
        out["B1"] = ("FAIL", "the layer did not choose the M1 platform / no AIC at 0x23b100000")
    elif ok_plat and ok_aic and n_cores in (None, want_cores):
        out["B1"] = ("PASS", "platform m1, AIC 0x23b100000" + ("" if n_cores else ", core count line not found"))
    else:
        out["B1"] = ("FAIL", "platform %s, AIC %s, cores %s (want %s)" % (bool(ok_plat), bool(ok_aic), n_cores, want_cores))
    # B2
    m = re.search(r"E2H\D{0,16}?(?:0x0*)?([01])(?![0-9a-fA-F])", uart)
    out["B2"] = (("PASS" if m.group(1) == "1" else "FAIL"), "E2H=%s" % m.group(1)) if m else ("SKIP", "no E2H line in the layer log [hypothesis pattern]")
    # B3
    fiqs = stat(uart, "M1 FIQs")
    cnt = counters(qemu_err)
    g7 = guest.get("G7", ("MISSING", ""))[0]
    if fiqs is None or cnt is None:
        out["B3"] = ("SKIP", "no 'M1 FIQs' statistic or no WM1-TRACE counters line")
    elif g7 == "PASS" and fiqs >= 3 and cnt.get("timer_fiq", 0) >= 3 and cnt.get("gic_ppi_timer", 1) == 0:
        out["B3"] = ("PASS", "layer M1 FIQs=%d, model timer_fiq=%d, gic_ppi_timer=0" % (fiqs, cnt["timer_fiq"]))
    else:
        out["B3"] = ("FAIL", "G7=%s M1 FIQs=%s timer_fiq=%s gic_ppi_timer=%s" % (g7, fiqs, cnt.get("timer_fiq"), cnt.get("gic_ppi_timer")))
    # B4
    sp, st = stat(uart, "SPURIOUS"), stat(uart, "STORMS")
    if sp is None and st is None:
        out["B4"] = ("SKIP", "no SPURIOUS / STORMS statistic")
    elif (sp or 0) == 0 and (st or 0) == 0:
        out["B4"] = ("PASS", "spurious=0 storms=0")
    else:
        out["B4"] = ("FAIL", "spurious=%s storms=%s" % (sp, st))
    # T1
    tr = stat(uart, "OTHER TRAPPED ICC ACCESSES")
    want = TRAPS_EXPECTED.get((cpuif, step))
    if tr is None:
        out["T1"] = ("SKIP", "no 'OTHER TRAPPED ICC ACCESSES' statistic")
    elif want is None:
        out["T1"] = ("NO-BASELINE", "observed 0x%X; no M1 value for cpuif %s at step %s" % (tr, cpuif, step if step is not None else "?"))
    elif tr == want:
        out["T1"] = ("PASS", "0x%X as on the M1 (step %s)" % (tr, step))
    else:
        out["T1"] = ("FAIL", "got 0x%X, the M1 gave 0x%X at step %s" % (tr, want, step))
    return out


# ---------------------------------------------------------------------------------------------------------------------------
# Part 3: the USB probe (el2/guest/bench/usbprobe.c) against the DART and DWC3 model of patch 0010. The checks read the lines
# "WM1-USB ..." of the probe (what a host driver would see) and the model's exit counters "WM1-DART ..." in qemu.err. Each check is
# judged against the EXPECTATION TABLE of expected_usb(), computed from the ledger variants of the run (meta var=): U4 U5 U6 U7 U8
# say "the model and the probe agree with the declared table" (a PASS is bench-consistent, nothing more), B10 and B11 report the
# raw DMA outcome of the two probe builds (the sensitivity of the rows comes from them). Not observable without the layer, so not
# judged here: B12 (the stage-2 window) and the guest side of U8 (vSPI 809 and its masking).
USB_VERDICT = {"unlocked-bypass": "AlreadyBypass", "unlocked-translate-empty": "CanSetBypass",
               "locked-translate-empty": "LockedTranslating", "locked-bypass": "AlreadyBypass",
               "error-pending": "ErrorPending", "no-bypass-support": "NoBypassSupport"}
USB_CHECKS = ["U4", "U5", "U6", "U7", "U8", "B10", "B11"]
ERR_FLAG = 0x80000000


def var_of(meta):
    """{'HF-33': 'locked-bypass', ...} from meta var=HF-33=x+HF-32=y."""
    out = {}
    for item in (meta.get("var") or "").split("+"):
        m = re.fullmatch(r"(HF-\d+)=([a-z0-9-]+)", item.strip())
        if m:
            out[m.group(1)] = m.group(2)
    return out


def usb_lines(uart):
    """The probe's lines: [{'kind': 'dart0'|'dma'|..., 'text': rest, 'kv': {key: int}, 'words': {key: str}}]."""
    out = []
    for m in re.finditer(r"^WM1-USB (\S+)(.*)$", uart, flags=re.M):
        rest = m.group(2)
        kv = {k: int(v, 16) for k, v in re.findall(r"(\w+)=(0x[0-9a-fA-F]+)", rest)}
        words = dict(re.findall(r"(\w+)=([A-Za-z][\w-]*)", rest))
        out.append({"kind": m.group(1), "text": rest.strip(), "kv": kv, "words": words})
    return out


def dart_counters(qemu_err):
    """{inst: {'writes': n, 'irq_rises': n, ...}} from the 'WM1-DART inst=N ...' lines of qemu.err."""
    out = {}
    for m in re.finditer(r"^WM1-DART inst=(\d) (.*)$", qemu_err, flags=re.M):
        out[int(m.group(1))] = {k: int(v, 0) for k, v in re.findall(r"(\w+)=(0x[0-9a-fA-F]+|\d+)", m.group(2))}
    return out


STORM_LIMIT = 3          # rises of one DART line per probe run; the model's own table gives at most one per fault


def dart_storm(qemu_err, limit=STORM_LIMIT):
    """Instances whose DART interrupt line rose more than `limit` times ('WM1-DART inst=N ... irq_rises=K' of qemu.err)."""
    return [i for i in (0, 1) if dart_counters(qemu_err).get(i, {}).get("irq_rises", 0) > limit]


def second_verdict(var, state):
    """Verdict of the second DART: HF-61 stream-disabled leaves it with no enabled stream, so nothing is in bypass."""
    if var.get("HF-61") != "stream-disabled" or state in ("error-pending", "no-bypass-support"):
        return USB_VERDICT[state]
    return "LockedTranslating" if state.startswith("locked") else "CanSetBypass"


def expected_usb(var, mode):
    """The declared behaviour of the probe for the variants in force (docs/design/watari-usb/TEST-STRATEGY.md U4-U8)."""
    state = var.get("HF-33", "unlocked-bypass")
    v0, v1 = USB_VERDICT[state], second_verdict(var, state)
    exp = {"verdict": v0, "verdicts": (v0, v1), "state": state}
    if var.get("HF-51") == "unsupported-id":
        exp["init"] = "unsupported"
    elif var.get("HF-55") == "core-reset-stuck":
        exp["init"] = "timeout dwc3-reset"
    elif var.get("HF-55") == "hch-never-set":
        exp["init"] = "timeout xhci-halt"
    elif var.get("HF-55") == "cnr-stuck":
        exp["init"] = "timeout xhci-ready"
    else:
        exp["init"] = "ok"
    exp["ac64"] = 0 if var.get("HF-53") == "ac64-off" else 1
    # before the host mode is selected the xHCI window reads zero (HF-56 assumed) unless the core starts in host mode
    exp["precaplen"] = 0x40 if (var.get("HF-56") == "xhci-always-visible" or var.get("HF-50") == "host-at-handover") else 0
    pre_err = state == "error-pending"
    # the second DART has no enabled stream (HF-61): its accesses fault (HF-57) unless only the first DART is consulted (HF-54)
    sd = (var.get("HF-61") == "stream-disabled" and var.get("HF-57", "stream-disabled-faults") == "stream-disabled-faults"
          and var.get("HF-54", "both-must-pass") == "both-must-pass")
    ok_set = ("AlreadyBypass", "CanSetBypass")
    # the DMA lines the probe prints: (mode, result, reason, DART error flag expected at the end)
    if exp["init"] != "ok":
        dma = [("bypass", "skipped", "init-failed", False)]
    elif mode == "bypass":
        if v0 not in ok_set or v1 not in ok_set:
            dma = [("bypass", "skipped", v0 if v0 not in ok_set else v1, False)]
        elif "CanSetBypass" in (v0, v1) and var.get("HF-46") == "stuck-busy":
            dma = [("bypass", "skipped", "timeout-dart-busy", False)]
        elif exp["ac64"] == 0:
            dma = [("bypass", "skipped", "ac64-0-fail-early", False)]
        elif var.get("HF-52") == "aw32":
            dma = [("bypass", "skipped", "axi-32-fail-early", False)]
        else:
            b = var.get("HF-32", "full36")
            if b == "full36":
                dma = [("bypass", "lost", None, True)] if sd else [("bypass", "arrived", None, False)]
            else:
                dma = [("bypass", "lost", None, b == "fault" or sd)]
    elif var.get("HF-44") == "shift12":
        dma = [("translate", "skipped", "page-shift-mismatch", False)]
    elif state.startswith("locked"):
        why = "dart-error-after-write" if var.get("HF-47") == "write-raises-error" else "tables-not-programmed"
        dma = [("translate", "skipped", why, False)]
    elif var.get("HF-46") == "stuck-busy":
        dma = [("translate", "skipped", "timeout-dart-busy", False)]
    elif var.get("HF-34") == "no-translate" or sd:
        dma = [("translate", "lost", None, True), ("unmapped", "lost", None, True)]
    else:
        dma = [("translate", "arrived", None, False), ("unmapped", "lost", None, True)]
    exp["dma"] = [(m, r, why, f or pre_err) for (m, r, why, f) in dma]
    # translate build: the address the first DART latched for the first fault (assumed HF-45 latch-first). The first fault is the
    # first DMA of the translate command when the tables do not work, else the fetch of the command ring at the unmapped IOVA.
    exp["erroraddr"] = None
    if mode == "bypass" or pre_err or exp["init"] != "ok" or dma[0][1] == "skipped":
        pass
    elif var.get("HF-34") == "no-translate":
        exp["erroraddr"] = (0x10000000, 0x10004000)
    else:
        exp["erroraddr"] = (0x18000000, 0x18000040)
    return exp


def judge_usb(uart, qemu_err, meta):
    """The USB checks of one probe run. Returns {check: (verdict, detail)}."""
    var = var_of(meta)
    mode = meta.get("probe", "bypass")
    lines = usb_lines(uart)
    kinds = [l["kind"] for l in lines]
    res = {}
    if "ABORT" in kinds:
        ab = next(l for l in lines if l["kind"] == "ABORT")
        return {c: ("FAIL", "probe aborted (%s): wm1-usb=on missing or a wrong address" % ab["text"]) for c in USB_CHECKS}
    if "BEGIN" not in kinds:
        return {c: ("SKIP", "no WM1-USB BEGIN line (the probe did not run)") for c in USB_CHECKS}
    ended = "END" in kinds
    try:
        exp = expected_usb(var, mode)
    except KeyError as e:
        return {c: ("SKIP", "unknown initial state %s" % e) for c in USB_CHECKS}
    verdicts = {}
    for l in lines:
        if l["kind"] == "verdict":
            m = re.match(r"(dart\d) (\w+)", l["text"])
            if m:
                verdicts[m.group(1)] = m.group(2)
    cnt = dart_counters(qemu_err)
    dmas = [l for l in lines if l["kind"] == "dma"]
    darts = {}
    for l in lines:
        m = re.fullmatch(r"(dart(?:-set|-after)?)([01])", l["kind"])
        if m:
            darts.setdefault(m.group(1), {})[int(m.group(2))] = l["kv"]

    def flag(group):
        return any((darts.get(group, {}).get(i, {}).get("error", 0) & ERR_FLAG) != 0 for i in (0, 1))

    # U4: the verdict equals the table, and no write reached a DART when the verdict is not "can set bypass"
    if len(verdicts) < 2:
        res["U4"] = ("SKIP", "no verdict lines")
    else:
        got = (verdicts["dart0"], verdicts["dart1"])
        w = [cnt.get(i, {}).get("writes") for i in (0, 1)]
        ok = got == exp["verdicts"]
        why = "verdicts %s want %s" % (got, exp["verdicts"])
        if ok and mode == "bypass":
            if None in w:
                ok = None
                res["U4"] = ("SKIP", why + "; no WM1-DART counters line (the write log is unknown)")
            else:
                # a write is expected only where the verdict is "can set bypass" and a stream is enabled (HF-61 leaves none on the second DART)
                need = [exp["verdicts"][i] == "CanSetBypass" and not (i == 1 and var.get("HF-61") == "stream-disabled") for i in (0, 1)]
                ok = all((x >= 1) if n else (x == 0) for x, n in zip(w, need))
                why += ", writes %s (want >= 1 where %s, else 0)" % (w, need)
        inv = [l["text"] for l in lines if l["kind"] == "invalidate"]
        if ok and inv:                                    # HF-46: the probe invalidated after its writes
            want_inv = "timeout" if var.get("HF-46") == "stuck-busy" else "ok"
            if any(t.split()[-1] != want_inv for t in inv):
                ok = False
            why += "; invalidate %s want %s" % (inv, want_inv)
        if ok is not None:
            res["U4"] = ("PASS" if ok else "FAIL", why)
    # U5: the init outcome, the pre-switch window, and the run ended (no hang)
    initl = [l for l in lines if l["kind"] == "init"]
    dw = next((l for l in lines if l["kind"] == "dwc3"), None)
    if not initl:
        res["U5"] = ("SKIP", "no init line")
    else:
        got = "ok" if initl[0]["text"] == "ok" else initl[0]["text"].replace("FAIL", "", 1).strip()
        pre = dw["kv"].get("xhci_pre_caplen") if dw else None
        ok = got == exp["init"] and ended and pre == exp["precaplen"]
        res["U5"] = ("PASS" if ok else "FAIL", "init %r want %r; pre-switch caplength %s want %s; ended=%s" % (got, exp["init"], pre, hex(exp["precaplen"]), ended))
    # U7: AC64, and the early "fail" line when it is 0 and the DMA would use RAM above 4 GiB
    xl = next((l for l in lines if l["kind"] == "xhci"), None)
    if xl is None:
        res["U7"] = ("SKIP", "no xhci line (the init failed before the capability read)")
    else:
        ok = xl["kv"].get("ac64") == exp["ac64"]
        if mode == "bypass" and exp["dma"][0][2] != "init-failed" and exp["verdict"] in ("AlreadyBypass", "CanSetBypass"):
            early = "reason=ac64-0-fail-early" in uart
            ok = ok and early == (exp["ac64"] == 0)
        res["U7"] = ("PASS" if ok else "FAIL", "ac64=%s want %s" % (xl["kv"].get("ac64"), exp["ac64"]))
    # U6: the DMA matrix against the table
    if not dmas:
        res["U6"] = ("SKIP", "no dma line")
    else:
        got = [(d["words"].get("mode"), d["words"].get("result"), d["words"].get("reason")) for d in dmas]
        want = [(m, r, why) for (m, r, why, _) in exp["dma"]]
        ok = got == want
        why = "dma %s want %s" % (got, want)
        if ok and want[-1][1] != "skipped":
            ok = flag("dart-after") == exp["dma"][-1][3]
            why += "; error flag at the end %s want %s" % (flag("dart-after"), exp["dma"][-1][3])
            if ok and exp["erroraddr"]:                      # HF-45: the DART reports the FIRST fault (latch-first assumed)
                lo, hi = exp["erroraddr"]
                a0 = darts.get("dart-after", {}).get(0, {}).get("erroraddr")
                ok = a0 is not None and lo <= a0 < hi
                why += "; first DART error address %s want in [0x%x, 0x%x)" % (hex(a0) if a0 is not None else None, lo, hi)
        res["U6"] = ("PASS" if ok else "FAIL", why)
    # B10 and B11: the raw outcome of the translate and the bypass build; the sensitivity of the rows comes from them
    for name, md in (("B10", "translate"), ("B11", "bypass")):
        if mode != md:
            res[name] = ("SKIP", "this run is the %s build of the probe" % mode)
            continue
        d = next((x for x in dmas if x["words"].get("mode") == md), None)
        if d is None:
            res[name] = ("SKIP", "no %s dma line" % md)
        elif d["words"].get("result") == "arrived":
            res[name] = ("PASS", "the buffer arrived (cc=%d)" % d["kv"].get("cc", -1))
        elif d["words"].get("reason") == "dart-error-after-write":
            res[name] = ("FAIL", "the DART raised ERROR on a blocked write (dart-error-after-write)")
        elif d["words"].get("result") == "skipped":
            res[name] = ("SKIP", "skipped: %s" % d["words"].get("reason"))
        else:
            res[name] = ("FAIL", "lost: no completion event (%s)" % ", ".join(
                "dart%d error=0x%x" % (i, x.get("error", 0)) for i, x in sorted(darts.get("dart-after", {}).items())))
    # U8: the interrupt levels seen at the AIC inputs 777 and 781 (the layer's side, the vSPI, is not observable here)
    seen = [d for d in dmas if "irq777" in d["kv"]]
    if not seen:
        res["U8"] = ("SKIP", "no dma line with interrupt levels (the DMA was skipped)")
    else:
        bad = []
        pre = flag("dart-set") or flag("dart")                    # an error that was there before the DMA (error-pending)
        exp_flags = [f for (_, _, _, f) in exp["dma"]]
        for n, d in enumerate(seen):
            want777 = 1 if d["words"].get("result") == "arrived" else 0
            if len(exp_flags) == len(seen):
                want781 = int(pre or exp_flags[n])               # the line is high from the first fault on (latched, level)
            else:
                want781 = int(flag("dart-after") if n == len(seen) - 1 else pre)
            if d["kv"].get("irq777") != want777:
                bad.append("irq777=%s want %s (%s)" % (d["kv"].get("irq777"), want777, d["words"].get("mode")))
            if d["kv"].get("irq777_ack") != 0:
                bad.append("irq777 still high after the acknowledge (%s)" % d["words"].get("mode"))
            if d["kv"].get("irq781") != want781:
                bad.append("irq781=%s want %s (%s)" % (d["kv"].get("irq781"), want781, d["words"].get("mode")))
        storms = dart_storm(qemu_err)
        if storms:
            bad.append("the DART line rose more than 3 times on instance(s) %s (a storm)" % storms)
        res["U8"] = ("PASS" if not bad else "FAIL", "; ".join(bad) or "AIC levels 777 and 781 as expected, no storm")
    return res


# ---------------------------------------------------------------------------------------------------------------------------
# Part 3b: host-only judges for the U-checks that read a log and need no new model (docs/design/watari-usb/BENCH-STATUS.md).
# Pure functions over the UART text and qemu.err text; each returns (verdict, detail) with the same verdict words as above. They are
# NOT wired into a run script (run-usb-g1b.sh and run-usb-g2.sh keep their own grep judges); the formats they read are
# [verified: source] where a source line is cited and [hypothesis] otherwise, to be calibrated by the next bench run.

# Boot refusals of the layer: the FATAL text of usb_windows_parse() [verified: el2/boot/usb_windows.c:133, :180], printed by
# fatal_msg() as "Watari EL2: FATAL: <why>" then "Watari EL2: halted" [verified: el2/boot/main.c:123-131].
REFUSALS = {
    "dma": ("wel2.usb=dma refused", "G3"),                       # el2/boot/usb_windows.c:133
    "host-nogate": ("wel2.usb=host refused", "wel2.usb.gate=G2"),  # el2/boot/usb_windows.c:180
}
# What the host driver prints when the init fails: "USB: dwc3 host FAIL <why>" [verified: WatariDwc3HostCore.c:91 and the Fail calls
# at :314 (timeout dwc3-reset), :361 (timeout xhci-ready), :272 ("unsupported gsnpsid=0x..", the id check). The host driver has ONE xHCI wait
# (HCH=1 and CNR=0), so HF-55 hch-never-set and cnr-stuck both read "timeout xhci-ready" here; only the probe says "timeout xhci-halt".
HOST_FAIL_WHY = ("unsupported", "timeout dwc3-reset", "timeout xhci-ready")


def judge_refusal(uart, which="dma"):
    """U2 (and the G2 safety invariant 'wel2.usb=dma is refused'): the layer must stop at boot with a FATAL line naming the refusal,
    halt, and let no USB code run afterwards (no 'USB: dwc3' driver line, no 'WM1-USB BEGIN' probe line, no 'USB-READER start')."""
    head, token = REFUSALS[which]
    fatal = [l for l in uart.splitlines() if "Watari EL2: FATAL: " in l]
    if not fatal:
        return ("FAIL", "no 'Watari EL2: FATAL: ' line: the layer did not refuse wel2.usb mode '%s'" % which)
    if head not in fatal[0] or token not in fatal[0]:
        return ("FAIL", "the FATAL line does not name '%s' and '%s': %s" % (head, token, fatal[0].strip()))
    if "Watari EL2: halted" not in uart:
        return ("FAIL", "refused but no 'Watari EL2: halted' line (the layer must stop)")
    late = [m for m in ("USB: dwc3", "WM1-USB BEGIN", "USB-READER start") if m in uart]
    if late:
        return ("FAIL", "USB code ran after the FATAL: %s" % ", ".join(late))
    return ("PASS", "refused at boot: %s" % fatal[0].split("FATAL: ", 1)[1].strip()[:90])


def dwc3_counters(qemu_err):
    """The last 'WM1-DWC3 xhci_reads=... usbcmd_writes=N rs_set=N dwc3_writes=N ...' exit line of qemu.err as {name: int}, or None
    [verified: tools/qemu-watari/patches/0011-hw-arm-wm1-dwc3-g2-registers-and-write-log.patch, the fprintf at line 154]."""
    last = None
    for m in re.finditer(r"^WM1-DWC3 (xhci_reads=.*)$", qemu_err, flags=re.M):
        last = m.group(1)
    if last is None:
        return None
    return {k: int(v, 0) for k, v in re.findall(r"(\w+)=(0x[0-9a-fA-F]+|\d+)", last)}


def judge_g2_invariants(qemu_err, uart=None, require_ran=False):
    """G2 safety invariant: in host mode USBCMD.R/S is never set and USBCMD is never written (usbcmd_writes=0, rs_set=0, no
    'WM1-DWC3 USBCMD-WRITE' line). A missing counter line is SKIP, never PASS (the QEMU was killed hard or has no patch 0011).
    Without require_ran a PASS is VACUOUS on a run where USB never started (the counters are 0 then too). With require_ran=True the
    UART text must be given and show that a driver or probe ran ('USB: dwc3', 'USB: dart verdict' or a 'WM1-USB BEGIN' line), else SKIP."""
    if require_ran:
        if uart is None or not re.search(r"USB: dwc3|USB: dart verdict|^WM1-USB BEGIN", uart, flags=re.M):
            return ("SKIP", "no USB driver or probe line in the UART log: the invariant is vacuous on a run where USB never started")
    if "WM1-DWC3 USBCMD-WRITE" in qemu_err:
        first = next(l for l in qemu_err.splitlines() if "WM1-DWC3 USBCMD-WRITE" in l)
        return ("FAIL", "USBCMD was written: %s" % first.strip())
    c = dwc3_counters(qemu_err)
    if c is None or "usbcmd_writes" not in c or "rs_set" not in c:
        return ("SKIP", "no 'WM1-DWC3 xhci_reads=... usbcmd_writes= rs_set=' counter line")
    if c["usbcmd_writes"] != 0 or c["rs_set"] != 0:
        return ("FAIL", "usbcmd_writes=%d rs_set=%d, both must be 0 in host mode" % (c["usbcmd_writes"], c["rs_set"]))
    return ("PASS", "usbcmd_writes=0 rs_set=0, no USBCMD-WRITE line")


def judge_host_fail(uart, qemu_err, want, timed_out=False):
    """U5 'fails early, no hang': a host-init failure variant must print 'USB: dwc3 host FAIL <want>', never 'USB: dwc3 host ok', stay
    out of the guest-side hang (the run was not killed by the timeout and the layer or the driver reached its end text), keep USBCMD
    untouched, and for 'unsupported' have written nothing to the DWC3 (the id check comes first)."""
    if want not in HOST_FAIL_WHY:
        return ("SKIP", "unknown failure variant %r" % want)
    if "USB: dwc3 host ok" in uart:
        return ("FAIL", "'USB: dwc3 host ok' although the variant must fail (%s)" % want)
    fails = re.findall(r"USB: dwc3 host FAIL (.*)", uart)
    if not fails:
        return ("HANG" if timed_out else "SKIP", "no 'USB: dwc3 host FAIL' line (timed_out=%s)" % int(bool(timed_out)))
    if not fails[0].startswith(want):
        return ("FAIL", "FAIL reason %r, want %r" % (fails[0].strip(), want))
    if timed_out and "Watari EL2: halted" not in uart and "USB: host init done" not in uart:
        return ("HANG", "the FAIL line is there but the run still timed out without an end text")
    inv = judge_g2_invariants(qemu_err)
    if inv[0] == "FAIL":
        return ("FAIL", inv[1])
    c = dwc3_counters(qemu_err)
    if c is None or inv[0] != "PASS":
        if want == "unsupported":
            return ("FAIL", "no WM1-DWC3 counter line: no evidence that nothing was written before the id check")
        return ("SKIP", "the FAIL line is right but the counters are unknown (%s): USBCMD untouched is not shown" % inv[1])
    if want == "unsupported" and c.get("dwc3_writes", 0) != 0:
        return ("FAIL", "dwc3_writes=%d, nothing may be written before the id check" % c["dwc3_writes"])
    return ("PASS", "failed early with %r, usbcmd_writes=0 rs_set=0" % fails[0].strip())


def judge_no_ssdt(uart):
    """U5 'no SSDT is installed in a test build': no line of the log says a USB SSDT was installed, published or loaded. No SSDT
    driver exists in the tree yet [verified: grep of edk2-apple/WatariM1Pkg/Drivers, only WatariM1RamDiskDxe mentions an NVDIMM SSDT, which is
    not USB], so this judge only has to stay green until one does; its line pattern is [hypothesis]. SKIP if the USB code never ran."""
    ran = ("USB: dwc3" in uart) or ("WM1-USB BEGIN" in uart) or ("USB: dart verdict" in uart) or ("USB-READER" in uart)
    if not ran:
        return ("SKIP", "no USB driver or probe line (the USB code did not run)")
    bad = [l.strip() for l in uart.splitlines()
           if re.search(r"ssdt", l, re.I) and re.search(r"usb|xhci|dwc3|pnp0d1[05]|WatariUsbSsdt", l, re.I)
           and not re.search(r"\b(no|not|without|skipped)\b", l, re.I)]
    if bad:
        return ("FAIL", "a USB SSDT line in a test build: %s" % bad[0][:90])
    return ("PASS", "no USB SSDT line in the log")


def _ac64_of(uart):
    """AC64 as the probe ('WM1-USB xhci ... ac64=0x..') or the host driver ('xhci hccparams1=0x.. AC64=n') printed it, or None
    [verified: el2/guest/bench/usbprobe.c:224, WatariDwc3HostCore.c:392]."""
    m = re.search(r"^WM1-USB xhci .*\bac64=(0x[0-9a-fA-F]+|\d+)", uart, flags=re.M)
    if m:
        return int(m.group(1), 0) & 1, "probe"
    m = re.search(r"\bAC64=(0x[0-9a-fA-F]+|\d+)", uart)
    return (int(m.group(1), 0) & 1, "driver") if m else (None, None)


def judge_ac64(uart, above4g=True):
    """U7: AC64 = 0 with RAM above 4 GiB: the log reports ac64=0 and the DMA is skipped EARLY with reason=ac64-0-fail-early (no
    'result=arrived'); AC64 = 1 proceeds (no fail-early reason, a DMA line that is not skipped for an ac64 reason, or the init
    verdict alone when the run has no DMA line). `above4g` is the declared expectation of the run (the bench RAM base is 0x800000000)."""
    ac, src = _ac64_of(uart)
    if ac is None:
        return ("SKIP", "no ac64 value in the log (the init failed before the capability read, or no xhci line)")
    early = "reason=ac64-0-fail-early" in uart
    arrived = re.search(r"WM1-USB dma .*result=arrived", uart) is not None
    skipped_other = re.search(r"WM1-USB dma .*result=skipped reason=(?!ac64)", uart) is not None
    if ac == 0:
        if src == "driver":
            return ("SKIP", "host driver logs AC64 but has no fail-early path; not decisive")
        if not above4g:
            return ("SKIP", "ac64=0 but the run declares RAM below 4 GiB: not decisive")
        if arrived:
            return ("FAIL", "ac64=0 with RAM above 4 GiB yet a DMA arrived: the driver did not fail early")
        if not early:
            return ("FAIL", "ac64=0 with RAM above 4 GiB and no 'reason=ac64-0-fail-early' line (fails late, or not at all)")
        return ("PASS", "ac64=0, DMA skipped early (ac64-0-fail-early)")
    if early:
        return ("FAIL", "ac64=1 but the log says ac64-0-fail-early")
    if arrived:
        return ("PASS", "ac64=1, the DMA proceeded and arrived")
    if skipped_other:
        return ("SKIP", "ac64=1, the DMA was skipped for another reason (not an AC64 case)")
    if "WM1-USB dma " not in uart:
        return ("SKIP", "ac64=1 but no WM1-USB dma line: proceeding is not shown")
    return ("PASS", "ac64=1, a DMA line was seen and nothing says fail-early")


def judge_irq_storm(qemu_err, limit=STORM_LIMIT):
    """U8 storm counter (model side): the DART line (AIC hwirq 781) must not rise more than `limit` times per instance in one run.
    Counter 'irq_rises' of the exit line 'WM1-DART inst=N writes=.. irq_rises=K ..' [verified: patch 0010 line 520-521]. The layer
    side ('no storm over 10 000 injected fires', the vSPI) is not observable here and needs the layer (see BENCH-STATUS.md)."""
    cnt = dart_counters(qemu_err)
    if not cnt or all("irq_rises" not in c for c in cnt.values()):
        return ("SKIP", "no 'WM1-DART inst=N ... irq_rises=' line in qemu.err")
    storms = dart_storm(qemu_err, limit)
    rises = {i: c.get("irq_rises", 0) for i, c in sorted(cnt.items())}
    if storms:
        return ("FAIL", "the DART line rose more than %d times on instance(s) %s (a storm): %s" % (limit, storms, rises))
    return ("PASS", "irq_rises %s, none above %d" % (rises, limit))


def judge_run(run_dir, conform_check=None):
    """Return ({check: (verdict, detail)}, meta, hyp list)."""
    meta = read_kv(os.path.join(run_dir, "meta.txt"))
    def rd(n):
        p = os.path.join(run_dir, n)
        return open(p, encoding="utf-8", errors="replace").read().replace("\r", "") if os.path.exists(p) else ""
    uart, err = rd("uart.txt"), rd("qemu.err")
    timed_out = meta.get("timed_out") == "1"
    res = {}
    if meta.get("kind") == "conform":
        ok = None
        if conform_check is not None:
            ok, _ = conform_check(uart)
        if ok is None:
            res["CONFORM"] = ("SKIP", "no conform checker")
        else:
            res["CONFORM"] = ("PASS" if ok else ("HANG" if timed_out and "WM1-CONF END" not in uart else "FAIL"), "")
        return res, meta, hyp_lines(err)
    if meta.get("kind") == "probe":
        res = judge_usb(uart, err, meta)
        if timed_out and "WM1-USB END" not in uart:
            res = {k: ("HANG", "run timed out without WM1-USB END") for k in USB_CHECKS}
        return res, meta, hyp_lines(err)
    guest = judge_guest(uart)
    res.update(guest)
    res.update(judge_bench(uart, err, meta.get("cpuif", ""), guest, meta.get("smp"), effective_step(meta)))
    if timed_out and "SUMMARY" not in uart:
        # the whole run is a HANG: earlier PASS lines of a run that never finished prove nothing
        for k in list(res):
            res[k] = ("HANG", "run timed out without the guest's SUMMARY")
        for g in G_NAMES:
            res.setdefault(g, ("HANG", "run timed out"))
    return res, meta, hyp_lines(err)
