<!-- SPDX-License-Identifier: MIT -->
# TEST-STRATEGY: the M1-like QEMU bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [RISKS](RISKS.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md) · [TASKS](TASKS.md)
- The bench is itself a test instrument, so "testing the bench" has two sides: tests **of** the bench (model, tooling) and tests **run on** the bench (the layer). This file covers both and keeps them apart.

## 1. Pyramid
```
        /\       L4  Hardware calibration: the bench must reproduce the verdicts the M1 already gave (rungs L0-L5 of 2026-11-13); every future M1 day re-grades the ledger
       /  \      L3  Variant and mutation runs: the layer under each alternative behaviour, expected outcome declared first
      /----\     L2  Layer on the bench: plat_m1 + EL1 test guest, G1-G12 and B1-B12, one QEMU, 1 to 8 cores
     /      \    L1  Model conformance: a bare EL2 payload, no layer; golden vectors from HW rows (the model alone)
    /--------\   L0  Host tests (macOS, no QEMU): ledger checker, licence checker, report generator, scenario parser
```
Rule (as in the layer's strategy): a bug found at a high level produces a test at a lower level.

## 2. L0, host tests (no QEMU, seconds)
| Module | What is tested | Edge cases |
|---|---|---|
| `b-facts` (`check_facts.py`) | parses the ledger table; fixtures: cited id missing, row unused, `ASM` row without variant, variant in ledger absent in code, ungraded row, duplicate id | table with a pipe inside a cell (escaped), CRLF, empty "Variants" for `HW` rows, id reused after deletion |
| `b-facts` (`check_licence.py`) | fails on `#include "qemu/` in `el2/` and `tools/m1bench/`, on a patch-added file without the GPL tag | `#include` in a comment, a path containing `hw/` that is not QEMU's |
| `b-report` | fixture logs -> table; a run with `WM1-HYP` lines; a HANG run; a missing check; sensitivity from a fake mutation directory | truncated log, duplicate check line, unknown variant name in the log |
| `b-run` (parser of `variants.conf`) | grammar, declared outcomes, rejection of an undeclared outcome | empty line, comment, a scenario without a declared outcome (error) |
Determinism: no randomness; fixtures in `tools/m1bench/tests/`. Run: `python3 -I -m unittest discover -s tools/m1bench/tests -p 'test_*.py'` (stdlib only, no download) [verified: 76 tests, part 1]. Besides the modules above, the host tests execute `park.S` (assembled, then its disassembly run by a small interpreter for the eight MPIDRs of HF-02), run `dtb-fixup.sh` against the real DTS (`fdtget` checks), and feed fixture logs to `checks.py`, `report.py` and `conform_check.py`.

## 3. L1, model conformance (QEMU, no layer, seconds)
A bare EL2 payload (`el2/guest/bench/conform.S`, MIT) started with `-kernel` on `-M virt,m1-like=on -cpu watari-m1 -smp 8`, printing `WM1-CONF <id> name=hex`. The report compares each line with its `HW` ledger row.
| Area | Golden vectors (from the ledger) | Edge cases |
|---|---|---|
| identity | MIDR per core (HF-01), MPIDR of 8 cores (HF-02), ID_AA64MMFR0/1, PFR0, DFR0 (HF-03, HF-04), ICH_VTR_EL2 (HF-07) | read from EL1 after the payload drops to EL1 (ID reads trapped by TID3 are the layer's job, not the model's) |
| E2H | write HCR_EL2 with E2H = 0 reads back 1 (HF-08); value at reset 0x0000032488000038 is **not** claimed (it is the m1n1 hand-over value, not a reset value) | the payload sets HCR itself first |
| unknown registers | `mrs` of an unlisted `S3_*_C15_*` register UNDEFs (HF-05 variant default) | EL0 access |
| AIC | the EVENT/SW_SET/MASK sequence of `aic_qd5.py` (HF-13) replayed against the model gives the same table T1-T8 | source number 891 on core 7; SW_CLR; a masked source |
| ID of the machine | RAM at 0x800000000, UART/AIC/WDT addresses answer, a read at a hole bus-errors (SError or external abort as QEMU gives; not claimed to equal the M1) | |
First test (TDD): write the payload that reads MIDR and prints it, run on the stock `-cpu max` (red: not 0x611f0221), then implement `wm1-cpu` until green (TASKS P1-2).

## 4. L2, the layer on the bench (QEMU, minutes)
Reuses the existing test guest and the log-reading style of `run-m1guest.sh`. One QEMU at a time, `-smp 8` (matches the FDT; unstarted cores stay parked), `-m 1G`.
| Module under test | What is judged | Edge cases |
|---|---|---|
| `plat_m1` selection and boot | log lines `platform m1 (apple,aic found)`, AIC base, core count 8, S5L console banner; layer reaches the guest | FDT without `/memory` child names that QEMU rewrites (QEMU adds its own `/memory` node [hypothesis]); `ram-base` mismatch with the FDT |
| Apple FIQ (timers) | B3: guest virtual and physical timers deliver INTID 27/30 **through FIQ** (the layer's `M1 FIQs` stat > 0; model counter: timer GIC PPI assertions = 0) | gate closed while a timer fires; timer re-armed in the handler; both timers at once; CPU_OFF closes gates |
| Fast IPI (part 2) | B5: cross-core `kick` reaches the other core; B6: CPU_ON of cores 1-7 by spin table | self-IPI; IPI to a parked core; IPI while the target masks FIQ |
| PMU (part 2) | B7: EL1 `mrs PMCCNTR_EL0` returns increasing values through the layer's vPMU (trap + emulate); B8: variants | access from EL0; `PMCR0` IMODE FIQ with IACT; bit 56 cleared by the guest |
| Maintenance (part 2) | B9: LR overflow gives a maintenance condition and the layer reacts, under both HF-29 variants | variant `fiq-physical`: the model keeps asserting, the backstop must quench, fatal otherwise; variant `polled-only` (HF-29) |
| DART/xHCI (part 3) | B10-B12 matrix | buffer straddling 4 GiB; DART lock set; translate with a missing page (error IRQ 781, `guard` counts) |
Verdict rules: a check passes only if the observed outcome equals the **declared** outcome of its scenario. Calibration scenarios (section 7 below) declare PASS.

## 5. L3, variants and mutation
- `variants.conf` lists, per ledger row with variants: the scenarios to run and the declared outcome per variant: `SAME` (identical to the assumed run), `DIAG-FAIL(<log pattern>)` (the layer notices and says so), `HANG` (no diagnostic: recorded as a finding, not as a failure of the bench), `NOT-CLAIMED`.
- Mutation run (after each part): every variant of every row once, on the scenarios that cite the row. Sensitivity of a row = number of checks whose verdict differs from the assumed run. Row with sensitivity 0 and a scenario that should depend on it = "dead fact": either the bench lacks a check or the layer does not depend on it; the report says which, and the answer goes to RISKS.
- Cost control: a run is 1-3 minutes; the mutation run of part 1 is about 6 variants x 2 scenarios = 12 runs, under 40 minutes [hypothesis]; it runs after the part PASS, in the night's QEMU queue gaps, never in parallel with another QEMU.

## 6. Regression and build tests (reproducibility of the bench itself)
| Test | PASS criterion |
|---|---|
| `build.sh --clean` | series 0001..N applies to the pristine tarball with no fuzz and no rejects; `ninja` succeeds; the tarball sha256 is the pinned one |
| stock behaviour | with the patched binary and **without** `m1-like`: `run-aic.sh` and `run-m1-6.sh` give their previous PASS (FR-14) |
| `run-all.sh` with the Homebrew QEMU | unchanged result |
| host tests | `make -C el2 test` and `make -C tools/acpigen test` unchanged (the bench never edits them) |
| licence | `check_licence.py` exit 0 |

## 7. L4, calibration against the hardware (the independent oracle)
Hardware verdicts that already exist and must be reproduced by the bench: rungs L0-L4 of 2026-11-13 all PASS with 12 guest checks; trap counts `0xE` (trap) vs `0x6` (trap-notc) from rungs L3-trap and L3-trap-notc; G7 and G8 pass; L5 with 8 cores G9, G10 pass [verified: `re/m3a-day2-results.md`]. Part 1 must match L0-L4; part 2 must match L5. A disagreement is a **model** bug until proven otherwise (the hardware is the oracle), recorded in RISKS section 8.
After every real M1 day: update the affected `HW`/`PUB` rows and add the new golden vectors in the same commit as the session diary.

## 8. Reproducibility rules
- Versions pinned: QEMU 11.1.2 + the tarball sha256 recorded by `build.sh`; Python 3 run with `-I`; the DTB is compiled by `dtc` from `tools/m3a/j293-minimal.dts` at run time and its sha256 printed; the layer and guest images are built by the existing Makefiles from the commit under test (commit id printed).
- Determinism: timing-sensitive scenarios (B3, B4, B7) use `-icount shift=0,sleep=off` and `-smp 1` [verified: icount disables MTTCG, `tcg-all.c:127`]; multi-core scenarios judge counts and invariants, not times. No wall-clock in a verdict except the timeout. No dependence on `$HOME`; `env -i` plus the explicit variables.
- Fixtures: the DTS, the variant table, the expected outcomes: all in the repo. Seeds: none needed; if a randomised stress is added later, the seed is printed and a fixed one is the default.
- Isolation: logs in `$WATARI_DATA/run/m1like/<scenario>-<stamp>/`, never in the repo; a lock file enforces one QEMU at a time; the Windows VM and the build window exclude each other by the same lock.
- The first line of every log is the full QEMU command line plus the commit ids, so a run can be repeated by copy and paste.
- "Depends on the machine": forbidden. The only host-dependent values are `WATARI_DATA` and `QEMU`, both explicit.

## 9. What the bench's tests do NOT show
That the M1 behaves as the model. The report prints it on every table (claim vocabulary), and the ranked question list says what only the hardware can answer.
