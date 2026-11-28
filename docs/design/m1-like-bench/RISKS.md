<!-- SPDX-License-Identifier: MIT -->
# RISKS: the M1-like QEMU bench (risks, dependencies, the four requirements, open questions, review decisions)

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md) · [TASKS](TASKS.md)
- This file plays the role of the "ANALYSIS" document of the design template (same name as `docs/design/watari-el2/RISKS.md`).

## 1. Discovery summary (the repo is not greenfield for this area)
- Existing: `tools/qemu-watari/` (patches 0001-0003: `watari-aic`, `virt aic=on`, `ram-base=`, `build.sh`), working on 2026-11-15; `plat_m1` with its host-tested modules; the EL1 test guest G1-G12; `tools/m3a/j293-minimal.dts`; hardware results L0-L5. [verified: `re/qemu-aic-bench.md`, `tools/qemu-watari/README.md`, `re/m3a-day2-results.md`, `ls tools/m3a`]
- Present on the Mac now [verified: `ls` and `which`, 2026-11-28, read only]: `qemu-11.1.2.tar.xz` + `.sig` and `work.sparseimage` in `$WATARI_DATA/qemu-watari/`; `/opt/homebrew/bin/{dtc,ninja,qemu-system-aarch64}`. The patched build tree is **not attached** (`/private/tmp/watari-qemu` absent after the reboot): `build.sh` re-attaches it.
- The gap named in the brief is confirmed: the Apple sysregs, FIQ delivery of timers and IPIs, `idreg` values and `HCR_EL2.E2H` stuck are not covered by any bench [verified: `re/qemu-aic-bench.md`]. That file's own estimate: 1-2 days for sysreg stubs plus 2-3 days for FIQ/IPI/FDT [hypothesis there]; this design adds the PMU, the DART and the trust machinery.

## 2. Risks (probability x impact, 1-5 each)
| # | Risk | P | I | Score | Mitigation |
|---|---|---|---|---|---|
| R1 | **Self-confirmation**: model and layer share a wrong idea, the bench says PASS | 4 | 4 | 16 | The seven mechanisms of ADR independence; claim vocabulary; ranked hardware questions; calibration against the L0-L5 hardware verdicts |
| R2 | **Estimate**: three nights are not enough for all three parts (brief: 3-5 days + 1-2 for the PMU) | 4 | 3 | 12 | Cut lines (TASKS 1); each night ends with a PASS table and the next starts only from PASS; part 3 is the first to be thinned |
| R7 | The bench finds nothing, because it cannot find what we do not know, and "no finding" is read as "the layer is right" | 3 | 4 | 12 | Report wording; "no finding in the assumptions we modelled"; Marco's decision list |
| R3 | QEMU 11.1.2 internals differ from the [hypothesis] items (FIQ pin name, `accessfn` syndromes for EC 0x3F, `-dtb` handling in `virt`, sysbus xHCI `dma` link, icount with SMP) | 3 | 3 | 9 | A "source read" task first in every part (read only, no build); every [hypothesis] in the docs is listed there with its alternative. **Part 1: done**, all items settled except the PPI trace event (not found, not needed) [SOURCE-READ.md] |
| R4 | Heavy rebuilds (touching `target/arm/cpu.h` or `virt.h` recompiles hundreds of files) overflow the night | 3 | 3 | 9 | Model state in own headers/files, at most one-line hooks in shared headers; scheduled build windows; incremental ninja |
| R5 | 8 GB RAM: a build (`-j3`) and the Windows QEMU queue overlap and thrash | 3 | 3 | 9 | One-QEMU lock also covers the build; build windows between queue items; `-j2` if needed |
| R10 | The DART part misleads: a model "answer" to Q-U1 is taken as an answer | 2 | 4 | 8 | ADR dart-model: a matrix of behaviours of our software only; HF-32 stays `ASM` on the bench forever |
| R6 | EC 0x3F (IMPLEMENTATION DEFINED exception class) cannot be produced by QEMU's standard `accessfn` path: it needs a custom exception with a hand-built syndrome and AFSR1_EL2 contents. Realistic expectation: **not achievable within nights 2-4** | 4 | 2 | 8 | Only `trap-ec18` and `ignored` are planned; the EC 0x3F variants stay NOT-CLAIMED and the layer's decoder is covered by its host tests only; revisit after the M1 answers HF-27 |
| R11 | FDT mismatch: QEMU rewrites or duplicates the `/memory` node of the given DTB, the layer reads two | 3 | 2 | 6 | Task P1-4 dumps the FDT the layer receives (as `fdt_m1_dump` does) and compares; DTS node named as QEMU expects, or a post-processing step in `b-run` |
| R13 | The parked-core start in QEMU does not match m1n1's (WFE/SEV, caches off) and hides or invents a bug in the spin-table path | 2 | 3 | 6 | HF-38; the L5 hardware verdict is the calibration |
| R8 | Patch rot on a QEMU upgrade | 2 | 2 | 4 | Version pinned; one concern per patch; `build.sh --clean` check |
| R12 | Licence contamination | 1 | 4 | 4 | ADR licence; `check_licence.py`; provenance rule |
| R9 | A download becomes necessary (tarball corrupt, image lost) while the backup rule applies | 1 | 3 | 3 | Stop and ask; section 7 |

## 3. Dependencies and maturity
| Dependency | Maturity | Note |
|---|---|---|
| QEMU 11.1.2 source and its `ARMCPRegInfo`, `TYPE_OR_IRQ`, IOMMU API | stable, public | version pinned; 0001-0003 already compile against it [verified: `re/qemu-aic-bench.md`] |
| `sysbus-xhci` with the `dma` link | exists since a 2020-2021 patch series [verified: https://lore.kernel.org/all/20210819142039.2825366-6-philmd@redhat.com/ , not the 11.1.2 source] | confirm in P3-0 |
| `dtc`, `ninja` (Homebrew) | installed | no action |
| Arm ARM, Linux `irq-apple-aic`, Asahi docs | public | read as facts only |
| The layer's guest ABI (`wel2_guest_info.h`, G-check helpers) | in-tree, tested | B-checks reuse it |
| Real M1 | rare | calibration and re-grading only |

## 4. Potential debt
Patches tied to one QEMU version; ledger rows going stale if nobody re-grades them after M1 days (the "same commit" rule counters it); `variants.conf` growing without pruning; B-checks duplicating G-checks. Review item once Windows runs from storage on the M1: is the bench still worth its upkeep?

## 5. The four requirements, evaluated
- **Maintainability**: good if the one-concern-per-patch and ledger-citation rules hold; the weak spot is C inside QEMU (few people read it). Mitigation: small patches, each file opens with the ledger rows it implements.
- **Reproducibility**: good by construction (pinned QEMU, DTS compiled at run time, icount, printed command line, one lock). Weak spot: multi-core timing (judged by counts, not times); the full build depends on the Mac's state (sparse image attached), covered by `build.sh`.
- **Modularity**: acyclic graph (ARCHITECTURE 4); the model never sees the layer and the layer never sees QEMU. Weak spot: `wm1-machine` knows every device (by design, composition root).
- **Extensibility**: a new register, source, variant or SoC is data or one case (ARCHITECTURE 8). Weak spot: the CPU model is one QEMU CPU type; a different core (t6000) needs a new type or a per-core override.

### 5.1 Initial ranked hardware questions (before any mutation run; by judgement [hypothesis])
Read-only unless stated; re-ranked by sensitivity after parts 1 and 2.
1. HF-32 / HF-33 / HF-30: DART `PARAMS1/2`, `CONFIG` lock, `TCR` of both dart-usb streams (already in `ehw2` N4); the 36-bit bypass question needs a **write** test and Marco's approval.
2. HF-27 / HF-28: HACR_EL2 bit 56: does it stick, what arrives (EC 0x18 or 0x3F, ISS source); `hacr_probe.py --el1` exists.
3. HF-17 closed gate: does a firing guest timer reach FIQ with `VM_TMR_FIQ_ENA` = 0 (a write test on a spare core).
4. HF-25: PMC0 liveness and width, PMCR0 bit 0 and PMCR1 meaning.
5. HF-20 / HF-23: IPI field widths and the types retract/deferred/nowake (Linux and the Asahi docs disagree).
6. HF-14: AIC edge latch while masked (needs an edge source, E-HW1).

## 6. Open questions (non-blocking)
- Q-B1: With `m1-like`, is the layer's PL011 path still wanted? Proposed: S5L only on `m1-like`.
- Q-B2: Is a per-core MIDR (E vs P) worth it? Proposed "should" (HF-01); default one MIDR (0x611f0221) for all cores, recorded as a deviation.
- Q-B3: Should the bench host EDK2 later (non-goal N2)? Not now.
- Q-B4: `variants.conf` lives in `tools/m1bench/` (decided; Marco may veto).
- Q-B5: Is `-icount` usable with 8 cores here (single-thread TCG, slower)? icount disables MTTCG (verified), so it is single-threaded by construction; `run-m1like.sh` turns it on by default only for `-smp 1` layer scenarios. Speed with 8 cores: to be measured at the first run.
- Q-B6: ANSWERED by the source read: with `-dtb` QEMU always nops `/memory*` and adds `/memory@<loader_start>` sized `-m`, creates `/chosen` (bootargs, initrd), rebuilds `/psci` only when the conduit is not disabled, and never touches `cpu@n` or `cpu-release-addr`. With `psci_conduit = DISABLED` nothing is generated and the DTB's own `/psci` stays. The machine prints `WM1-TRACE dtb file=.. start=0x..`; only a dump of the FDT at that address proves what the layer gets (R11 stays open until the first run).

- Q-B7 (new): HF-37 does not name the watchdog register that triggers the reset. `wm1-wdt` assumes COUNT +0x10, ALARM +0x14, CTL +0x1c with bit 2 = enable [hypothesis from the public Asahi notes]; the layer's rung L1 used some write that worked on the hardware. Question for the next M1 day (read-only): which register write, at which offset, reboots the machine.
- Q-B8 (new): the model's unlisted ID registers (ISAR, MMFR2-4, PFR1, ...) are `max`'s. Does the layer or Windows read any of them? The M1's real values would settle it (read-only, one `mrs` batch on an M1 day).
- Q-B9 (new): `ID_AA64MMFR0.PARange = 36` makes QEMU's `virt` drop its high I/O regions (the memory map is below 64 GiB with RAM at 32 GiB); the layer sees no high ECAM or MMIO. Intended; to be confirmed by the first boot.
- Q-B10 (new): `CNTFRQ` 24 MHz with a 41 ns QEMU tick: the layer's timer maths at 24 MHz are exact in the layer's own arithmetic but real time runs 1.6 % fast in QEMU; matters only to a wall-clock check.

## 7. Downloads and installations: explicit statement
- **This design session:** nothing downloaded or installed; only `ls`, `which`, reads of the repo and two web searches (their queries contained no project data).
- **Implementation nights:** none required. Inputs already present: QEMU tarball (and an unverified signature file), `work.sparseimage`, Homebrew `dtc` and `ninja`.
- **Would need a download** (then: stop, remind Marco to run the Time Machine backup, wait for his explicit go, record it in `docs/INSTALLED.md`): a new QEMU tarball (only if the present one fails the sha256 check of `build.sh` (pinned there) or a QEMU upgrade is wanted. The `.sig` file is stored but `build.sh` does not verify it; verifying it would need the QEMU release signer's public key, which could be a download and so falls under the backup rule); any Python package (none planned: stdlib only); any reference tarball for xHCI/DART (none: public documents are read on the web, not installed).
- A QEMU **build** writes several GB inside the existing 12 GB sparse image and installs nothing into the system (`make install` is never run). Whether Marco wants a fresh Time Machine snapshot before the first build of the series is asked in the report, not assumed.

## 8. Decisions taken during the review (this session's assumptions, for Marco to confirm or correct)
| # | Decision / assumption | Why | Revisit when |
|---|---|---|---|
| D1 | Approach A (QEMU patches); B and C rejected | B cannot work at EL2; C needs nested virtualisation | QEMU gains reliable FEAT_NV |
| D2 | Machine = `virt` + `m1-like=on`, not a new machine type | reuses 0001-0003 and the GICv3 CPU interface | if `virt` changes break it |
| D3 | FDT = `j293-minimal.dts` through `-dtb`; `plat_select` untouched | the layer picks `plat_m1` exactly as on the M1; the FDT is a document written before the model | if QEMU mangles the DTB (R11) |
| D4 | No guest-visible debug device; counters printed at exit | fidelity; no stage-2 entry to explain | if a check cannot be judged from logs |
| D5 | S5L UART and watchdog are modelled (small) | `plat_m1` has no PL011 path; a null console would hide all output | never |
| D6 | Part 1 runs with 1 active core (equivalent of rungs L0-L4); 8-core behaviour is part 2 (L5) | fast IPI is part 2 and the layer's `kick` needs it | when part 2 lands |
| D7 | Bench PASS wording is "bench-consistent" | ADR independence | never |
| D8 | PMC0 overflow is "could"; the EC 0x3F variants are not planned (R6) | cost vs value; the layer's decoders are host-tested | after the M1 answers HF-27 |
| D9 | The DART part is the first to be cut and approves nothing about USB | Marco's 2026-11-24 decision | Marco's answer to PRD 9.3 |
| D10 | The ranked question list (5.1) feeds the next M1 day's read-only list | closes the loop with the hardware | after each mutation run |
| D11 | Part 1 PASS includes reproducing the hardware verdicts of L0-L4, part 2 those of L5 | the only independent oracle already available | after each M1 day |
