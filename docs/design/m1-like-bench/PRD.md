<!-- SPDX-License-Identifier: MIT -->
# PRD: the M1-like QEMU bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft (to be reviewed by Marco)
- Linked documents: [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- ADRs (drafts): `docs/adr/draft-m1-bench-qemu-model.md` (ADR-0001, approach + stack) · `draft-m1-bench-independence.md` · `draft-m1-bench-qemu-patch-licence.md` · `draft-m1-bench-dart-model.md`
- Marking: every technical claim is **[verified: source]** or **[hypothesis]**. Bench results are "bench-consistent", never [verified] (ADR independence, rule 6).

## 1. Problem
The Watari EL2 layer has a platform path for the Apple M1 (`plat_m1`: AIC interrupts, Apple FIQ timers, fast IPI, Apple system
registers, spin-table PSCI, S5L UART, watchdog). Today that path runs only on the real M1 [verified: `re/qemu-aic-bench.md`:
"`plat_m1` ... is still NOT exercised by any bench"; the ladder L0-L5 of 2026-11-13 ran it on hardware,
`re/m3a-day2-results.md`]. An M1 day needs a backup, two people and a USB-C cable, and the hardware gives no debugger. Features not yet run
on the M1 (PMU through `HACR_EL2[56]`, `PMC0`, the DART question for USB) can only be developed blind. We want to run `plat_m1` on the Mac that is
the bench (8 GB RAM, one QEMU at a time) with every code change, and to rehearse the next M1 day.

## 2. Goals and non-goals
Goals
- G1. `plat_m1` is selected and runs on a QEMU machine that presents an Apple-like FDT (`j293` shape) and an Apple-like CPU/SoC.
- G2. The M1 timer path runs as on the SoC: timers arrive as **FIQ** through the Apple gates, not as GIC PPIs.
- G3. Later parts: fast IPI, the PMU path (`HACR_EL2[56]`, PMC0), and a DART with 32-bit input in front of an xHCI, to compare bypass and translation behaviour of our software.
- G4. The bench says **how much our code depends on each hardware assumption** and which assumptions to measure next on the M1.
- G5. Existing benches keep working with the patched QEMU.

Non-goals
- N1. Proving anything about the real hardware. The bench finds bugs in our code, not wrong ideas about the SoC.
- N2. Booting Windows or EDK2 on the M1-like machine (possible later, out of scope now; the layer's test guest is enough).
- N3. Performance numbers (TCG timing, DART cost, USB speed).
- N4. Approving USB bring-up or DMA by bypass: Marco has approved neither [verified: `docs/sessions/2026-11-24-marco-02.md`].
- N5. A general Apple Silicon emulator. Only what `plat_m1` touches.
- N6. Upstreaming to QEMU.

## 3. Users and actors
| Actor | Needs |
|---|---|
| Marco (owner, Opus session) | A short PASS/FAIL table per night, a ranked list of hardware questions, decisions framed clearly |
| Layer author (Sonnet agent) | Fast, deterministic runs of `plat_m1`; the variant to blame when a run fails |
| Model author (a different Sonnet agent) | A ledger to implement from; a conformance suite that tells when the model is wrong |
| Independent verifier | Row-id citations in every patch hunk; a check script |
| Ciani | The same scripts on a second Mac (only if he has the same QEMU build; not required) |

## 4. User stories
- US-1. As the layer author, I run `run-m1like.sh smoke` and see `platform m1` and the guest checks pass, in under 3 minutes.
- US-2. As Marco, I read one table: for each part, which checks passed under the assumed behaviour and under each variant, and how many `WM1-HYP` assumptions the run used.
- US-3. As the layer author, I switch `wm1-var=HF-17=gate-ignored` and see whether the layer notices a wrong timer gate (diagnosis) or hangs (bug).
- US-4. As the model author, I run the conformance suite (no layer) and it tells me my model deviates from the measured ID registers.
- US-5. As Marco, before an M1 day, I get the top 10 `ASM` rows by sensitivity as the list of read-only measurements.
- US-6. As a maintainer, I rebuild QEMU from the pristine tarball and the series applies cleanly.

## 5. Functional requirements
| Id | Requirement | Part | Priority |
|---|---|---|---|
| FR-1 | `-M virt,m1-like=on` with `-dtb` built from `tools/m3a/j293-minimal.dts` makes the layer log `platform m1 (apple,aic found)`; `plat_select` is not modified. | 1 | must |
| FR-2 | CPU model `watari-m1`: ID registers and MPIDRs of HF-01..HF-06, no EL3, `HCR_EL2.E2H` stuck at 1, `MDCR_EL2` TPM/TPMCR RES0; reads of unlisted Apple registers UNDEF. | 1 | must |
| FR-3 | Timer FIQ: the guest virtual/physical timers (`CNTV/CNTP_CTL_EL02`) reach the core's **FIQ** pin through `VM_TMR_FIQ_ENA_EL2` gates (HF-16, HF-17); the EL0/EL2 timers reach it ungated (HF-19); no timer line reaches a GIC PPI. | 1 | must |
| FR-4 | Apple-shaped SoC bits: AIC at 0x23b100000 with the 0xc000 window (HF-12); S5L UART at 0x235200000 as the layer's console (HF-36); watchdog reset (HF-37); RAM base 0x800000000 (HF-39); secondaries start parked and are released through `cpu-release-addr` + SEV (HF-38). | 1 | must |
| FR-5 | ICH_VTR_EL2 reports SEIS = 1, 8 LRs (HF-07) through a model override. If this item is cut, QEMU's own GICv3 reports SEIS = 0, the layer's `trap` path is selected explicitly with `wel2.cpuif=trap`, and the bench does **not** claim the M1's SEIS behaviour. | 1 | should |
| FR-6 | Fast IPI: `IPI_RR_GLOBAL_EL1` write sets `IPI_SR_EL1` of the target and asserts its FIQ; `IPI_SR_EL1` write-1-clears (HF-20, HF-21); both field-width variants (HF-20). | 2 | must |
| FR-7 | PMU: `HACR_EL2` writable with bit 56; PMUv3 registers UNDEF at EL1 unless bit 56 is set, then trap to EL2 in the planned variants of HF-27 (EC 0x18; bit ignored; the EC 0x3F variants are not planned, RISKS R6); PMC0/PMCR0/PMCR1 per HF-24, HF-25; PMU overflow FIQ via IMODE/IACT. | 2 | must (counter overflow: could) |
| FR-8 | Maintenance condition visible in `ICH_MISR_EL2`; variants `polled-only` (assumed) and `fiq-physical` (HF-29, ASM). | 2 | should |
| FR-9 | `watari-dart` (IOMMUMemoryRegion, 16 streams, TCR, lock bit, bypass variants, translate mode) + `sysbus-xhci` at 0x382280000 behind it, AIC IRQ 777/781 (HF-30..HF-35). | 3 | should |
| FR-10 | Fact ledger and checkers: `check_facts.py` (ids cited = ids defined, every row has a consumer and a grade), `check_licence.py`; the model prints `WM1-HYP <id> <variant>` once per run per `ASM` row used. | 1 | must |
| FR-11 | Variant selection `-M ...,wm1-var=<HF-id>=<name>` (repeatable) and a matrix runner that executes a declared list of (check, variant) pairs with their declared expected outcome. | 1 (mechanism), 2-3 (rows) | must |
| FR-12 | Model conformance suite: a bare EL2 payload without the layer that reads the model and prints every `HW` golden vector; compared with the ledger by the report. | 1, extended 2-3 | must |
| FR-13 | Report: PASS/FAIL table per part, per variant, `WM1-HYP` count, mutation sensitivity per ledger row, ranked hardware questions; wording per the claim vocabulary. | 1, extended | must |
| FR-14 | Regression: with the patched binary and without `m1-like`, `run-aic.sh` and `run-m1-6.sh` give the same result as before; `run-all.sh` with the Homebrew QEMU is untouched. | every part | must |

## 6. Non-functional requirements
| Id | Requirement | How it is met (module) |
|---|---|---|
| NFR-1 Maintainability | One concern per patch; each QEMU file begins with a block comment citing its ledger rows; QEMU coding style; `build.sh --clean` re-applies the series from the pristine tarball with zero fuzz | all `wm1-*`; TEST-STRATEGY 6 |
| NFR-2 Reproducibility | QEMU 11.1.2 and the tarball sha256 pinned; `-icount shift=...` runs for the timing-sensitive checks; fixed seeds; the DTB built from a versioned DTS; the command line in the log; no host-dependent path except `WATARI_DATA` | b-run; TEST-STRATEGY 7 |
| NFR-3 Modularity | Modules per ARCHITECTURE 4, acyclic; the model never includes layer code; the layer never includes QEMU code; interfaces are QEMU options, registers and log lines | ARCHITECTURE 4, 6 |
| NFR-4 Extensibility | A new Apple register = one row + one table entry in `wm1-sysregs`; a new FIQ source = one enum value in `wm1-fiq-hub`; a new variant = one row column + one `wm1_var` case; a new SoC (t6000) = a new FDT and an address table, no change to modules | ARCHITECTURE 8 |
| NFR-5 Resources | One QEMU at a time; default `-m 1G`, `-smp 8` allowed (as the existing benches); a QEMU build only in a scheduled window with no other QEMU running | b-run, TASKS |
| NFR-6 Licence | GPL-2.0-or-later only inside `tools/qemu-watari/` (patches, `build.sh`); all MIT bench tooling in `tools/m1bench/` and `el2/`; no code from KVM, m1n1, NTASP, qemu-t8030, Inferno; no Microsoft binaries | ADR licence |
| NFR-7 No downloads | The series is built from the tarball already on the data disk; any download needs a confirmed backup first | ADR qemu-model; RISKS 7 |
| NFR-8 Honesty | Bench PASS is "bench-consistent"; the report prints how many assumptions each PASS used | ADR independence |
| NFR-9 Observability | Every model decision that depends on a ledger row can be traced with `-d` style logging (`wm1-trace=on`), one line per event with the row id | DESIGN-IN-THE-SMALL 5 |

## 7. Success metrics
- Part 1: `plat_m1` banner on the bench; B1-B3 PASS; G7/G8 pass **through FIQ** (FIQ counter > 0, GIC timer PPI assertions = 0); conformance suite 100 % of the `HW` rows of HF-01..HF-12; 3 variants run with their declared outcomes.
- Part 2: G9/G10 pass on 8 cores through fast IPI; HACR variants give the declared outcome (success path, diagnosed failure for the ignored-bit variant); PMC0 monotonic.
- Part 3: the DART/xHCI matrix (4 modes x buffer below/above 4 GiB) matches the declared expectations.
- Whole series: `run-all.sh` unchanged; `build.sh --clean` applies and builds; mutation run reports sensitivity for every `ASM` row; at least 1 real finding is expected [hypothesis: a bench of this size normally finds some layer bug; if it finds none, the report says "no finding", not "the layer is correct"].
- Honesty metric: 0 documents that call a bench result [verified].

## 8. Scope and out-of-scope
In scope: items of section 5. Out of scope: N1-N6, Windows/EDK2 on the machine, other SoCs, the real Apple PCIe, ANS, display, GPU, USB PHY/PMGR (the model exposes only the xHCI window and the DART), PM/sleep, SMMU.

## 9. Decisions needed from Marco (also in the report)
1. Approve the approach (ADR qemu-model) and the **GPL island** rule (ADR licence).
2. Accept the independence rules that slow the work (ADR independence), in particular that the model author does not read the layer's Apple code.
3. Part 3 (DART/xHCI): do it on night 4 as designed, or after the M1 day that reads the DART registers? Neither approves USB bring-up.
4. Cut order if the nights run short (TASKS 1): proposed PMC0 overflow, then DART translate mode, then DART entirely.
5. Allow the QEMU rebuild windows (about 25 minutes each full build, none of them a download) inside the night queue.

## 10. Risks (summary; full table in RISKS)
Estimate too small for three nights; model shares our assumptions; QEMU internals differ from what is assumed here ([hypothesis] until the source is read);
8 GB RAM contention between build and the Windows queue; patches rot on a QEMU upgrade.

## 11. References to ADRs and sources
ADRs as in the header. Sources: `re/qemu-aic-bench.md`, `re/f0-m1-fiq-irq.md`, `re/m3a-ehw0-measurements.md`, `re/m3a-day2-results.md`, `re/m3b-usb-display-windows.md`,
`docs/design/watari-el2/hacr56-pmu.md`, `docs/design/watari-el2/pmc0-vpmu.md`, `docs/design/watari-el2-m1boot/DESIGN.md`, `tools/qemu-watari/README.md`, `docs/sessions/2026-11-24-marco-02.md`.
