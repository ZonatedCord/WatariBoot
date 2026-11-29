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
