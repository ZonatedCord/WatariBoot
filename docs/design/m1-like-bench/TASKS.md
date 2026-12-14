<!-- SPDX-License-Identifier: MIT -->
# TASKS: the M1-like bench, part by part (nights 2-4)

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft (this is a design task list; the implementation plan proper is written by `writing-plans` after Marco approves the design)
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md)
- Context: `docs/sessions/2026-11-24-marco-02.md` "Plan for the next nights" (night 2 = part 1, night 3 = part 2, night 4 = part 3). Efforts are **[hypothesis]**, in agent-hours of Sonnet work with Opus review time not counted.

## 1. Rules that apply to every task
1. **Gate**: a night starts only from the PASS table of the previous one (Marco's rule). If a part is not PASS, the next night finishes it instead of starting the next part.
2. **QEMU lock**: one QEMU at a time, builds included. The night's QEMU queue (driver-page tests night 2, USB night 3, `autounattend` soak night 4) and the bench never run together. A build or bench run takes a **window** between queue items, announced in the night log.
3. **No download, no install** (backup rule). If a task finds it needs one: stop, report, wait for Marco.
4. **Provenance**: the model author does not read `el2/vgic/apple_fiq.c`, `el2/vgic/vpmu_pmc0.c`, `el2/boot/plat_m1.c`, `el2/boot/catch.c` (ADR independence rule 2). The layer-side fixer does not edit the model. Each patch hunk cites an `HF-nn`.
5. **Independent verification** of each task (CLAUDE.md rule): not the producing agent. Opus reports only what passed.
6. **Fix cycles** stop after two rounds without progress.
7. **Branches/commits**: bench work on its own branch (`marco/m1-like-bench-pN`), commits in English, imperative; nothing pushed by the design session.
8. **Cut lines** (if the night runs short, drop in this order; each drop is written in the night log): (1) PMC0 overflow FIQ (part 2); the EC 0x3F variants are already outside the plan (RISKS R6), (2) per-core MIDR, `ICH_VTR` SEIS override (part 1 "should"), (3) DART translate mode, (4) the whole DART/xHCI part (moved after the M1 day that reads the DART registers). Never dropped: ledger and checkers, conformance suite, calibration scenarios, the report wording.
9. **Honest sizing**: the estimate of the sessions was 3-5 days + 1-2 for the PMU. Realistic outcome of three nights [hypothesis]: part 1 complete; part 2 complete without PMC0 overflow and without any EC 0x3F variant; part 3 a thin model plus the matrix, or deferred. Total effort of tasks below: part 1 about 14-18 h, part 2 about 10-14 h, part 3 about 10-14 h.

## 2. Part 1 (night 2): `is_m1` FDT and the timer as FIQ, so that `plat_m1` runs on a bench for the first time
Hardware calibration target: rungs L0-L4 of 2026-11-13 (G1-G8 and G11 PASS; the trap counts 0xE (`trap`) and 0x6 (`trap-notc`) come from rungs L3-trap and L3-trap-notc, `re/m3a-day2-results.md`) with **one active core**.

| Id | Task | Effort | Needs QEMU run? | Output |
|---|---|---|---|---|
| P1-0 | (MIT, `tools/m1bench/`; plus a one-line pointer in `tools/qemu-watari/README.md`) Ledger tooling: `tools/m1bench/check_facts.py`, `check_licence.py`, unit tests with the negative fixtures of TEST-STRATEGY 2. TDD: write the fixtures first | 2 h | no | scripts, tests |
| P1-1 | **DONE 2026-11-28** (results in [SOURCE-READ.md](SOURCE-READ.md), independently verified). Was: **Source read** (read only; attach `work.sparseimage` with `hdiutil attach`, no build): QEMU 11.1.2 files for the CPU FIQ GPIO name and how `virt` wires the GIC outputs (irq, fiq, virq, vfiq) to each CPU; `target/arm/tcg/translate-a64.c` and `op_helper.c` for what TCG does on WFE, WFI and SEV (yield or NOP? [hypothesis]); how a user `-dtb` interacts with `virt` and with `-device loader,cpu-num=`; GT timer outputs, `mp-affinity`/`midr` properties, `start-powered-off`, `-dtb` handling in `virt`, ICH_VTR definition, HACR_EL2 definition. Write `docs/design/m1-like-bench/SOURCE-READ.md` with file:line facts and amend every [hypothesis] of ARCHITECTURE/DESIGN-IN-THE-SMALL that it settles | 2 h | no | SOURCE-READ.md, doc amendments (done) |
| P1-2 | Patches 0004 (`wm1-cpu`: type, IDs, MPIDR, no EL3, E2H stuck) and 0005 (`wm1-sysregs` bank with UNDEF default, `wm1-var`). TDD first test: conformance payload prints MIDR (red on `-cpu max`) | 4 h | after build window W1 | patches, `conform.S` |
| P1-3 | Patch 0006 (`wm1-fiq-hub`, timers only: six timer sources, V/P gates, level aggregator; timer outputs of `m1-like` not wired to the GIC) | 3 h | W1 | patch |
| P1-4 | Patches 0007 (`wm1-machine`: option, address table, AIC at 0x23b100000/0xc000, parked cores + `park.S`, ram-base, dtb checks) and 0008 (`wm1-uart` S5L, `wm1-wdt`). The `b-run` **dtb-fixup** step (section 2.1) builds the DTB; dump the FDT the layer receives and compare (R11) | 5 h | W1 | patches, `park.S`, script |
| P1-5 | Harness: `run-m1like.sh`, `variants.conf` grammar, `report.py` (table, claim vocabulary), bench checks B1 (identity), B2 (E2H view), B3 (timer via FIQ), B4 (gate closed: parked/closed core is not woken) in `el2/guest` | 4 h | W1 + runs | scripts, checks |
| P1-6 | **Build window W1** (`tools/qemu-watari/build.sh`, no other QEMU; about 25 min full, less if incremental) then the PASS run below | 1.5 h | yes | PASS table |
| P1-7 | Variants and first mutation run for HF-17 (3 variants), HF-19, HF-08, HF-05 (`raz-wi`); outcomes declared in `variants.conf` **before** running | 2 h | yes (about 12 runs) | report, new findings |

**PASS criteria for part 1 (all must hold, otherwise the night ends "part 1 not PASS")**
1. `tools/qemu-watari/build.sh` succeeds; `build.sh --clean` re-applies 0001-0008 with no fuzz or reject (can be done in W2 if time is short, but must be PASS before part 2 starts).
2. Regression: with the patched binary, no `m1-like`: `run-aic.sh` and `run-m1-6.sh` PASS as before; `make -C el2 test` unchanged.
3. `check_facts.py` and `check_licence.py` exit 0 on the tree; their negative fixtures exit 1.
4. Conformance (L1): every golden vector of HF-01..HF-12 printed by `conform.bin` equals the ledger (report lists each row as `conform ok`).
5. `P1-smoke` (1 active core, cpuif `trap` then `trap-notc`): the layer log has `platform m1 (apple,aic found)`, `AIC at 0x23b100000`, the S5L console banner, 8 cores seen in the FDT; guest G1-G8, G11 PASS (G9, G10, G12 SKIP with the documented reason); B1, B2, B3, B4 PASS; the trap counts show 0xE (trap) and 0x6 (trap-notc) as on the hardware (L3 calibration); model counters: timer FIQs asserted >= 3, **timer GIC PPI assertions = 0**.
6. Variant runs have their declared outcomes: `HF-17=gate-ignored` -> B3 SAME, B4 DIAG-FAIL (spurious FIQ on a closed gate reported by the layer's `spurious` counter); `HF-17=gate-inverted` -> DIAG-FAIL or HANG recorded as a **finding**; `HF-05=raz-wi` -> declared in `variants.conf`. A result that differs from its declaration is a finding, written in the night log, not silently re-declared.
7. The report prints "bench-consistent", the `WM1-HYP` count per run and the mutation sensitivity of HF-17, HF-19, HF-08, HF-05.
8. Every bench scenario was run **twice** with identical verdicts (reproducibility), the second run from a clean `env -i` shell.
9. Independent verification passed.

Part 1 "should" items (cut line 2): per-core MIDR (HF-01), `ICH_VTR_EL2` SEIS = 1 override (HF-07; with it the layer's default `trap` path is the faithful one).

### 2.1 The dtb-fixup step of `b-run` (part 1) and the parked cores
`tools/m3a/j293-minimal.dts` is written for m1n1's `kboot_prepare_dt()`: `memory@800000000` is a placeholder of 8 GB (`reg = <0x8 0x0 0x2 0x0>`), `framebuffer@0` is disabled, `reserved-memory` is empty, and `cpu-release-addr` is a placeholder (the file's own comments; m1n1 fills these on the real machine [verified: the DTS header and `docs/design/watari-el2-m1boot/DESIGN.md` section 4.2]). The bench must do the same job, as data, with `dtc` and `fdtput` (both from the Homebrew `dtc`, already installed [verified: `which`, 2026-11-28]):
1. Compile the DTS to a DTB (sha256 printed).
2. Set `/memory@800000000` `reg` to `(ram-base, -m size)` so that it equals the QEMU RAM (default 1 GiB, not 8 GB); otherwise the layer maps RAM that does not exist.
3. Keep `framebuffer@0` `status = "disabled"` (the bench console is the S5L UART; no panel exists). Add `reserved-memory` children for the spin-table area (below) and the layer image region, as m1n1 does for its own carve-outs.
4. Write `cpu-release-addr = <SPIN_BASE + 8*n>` into `cpu@n` for n = 1..7. This is the m1n1 kboot behaviour, used here **as a fact** (the DTS comment above); no m1n1 code is read or copied.
5. Dump the resulting FDT and compare with what the layer-side parser (`tools/m3a/fdt_m1_dump`) reads (R11: QEMU may rewrite `/memory` or add nodes).

**Spin-table area.** Fixed per-core 8-byte slots at `SPIN_BASE = ram-base + 0x1000` [hypothesis: free in the bench map, checked in P1-4], slot n = core n, zero-initialised, covered by a reserved-memory child. `park.S` (MIT, `tools/m1bench/park.S`) **does not parse the FDT**: it computes its core index from `MPIDR_EL1` (Aff0 when Aff1 = 0, 4 + Aff0 when Aff1 = 1; HF-02), then loops `wfe; ldr x1,[SPIN_BASE+8*idx]; cbz x1,loop; br x1`. It is loaded at a fixed address and each secondary starts there through `-device loader,cpu-num=N`. The same constant is used by step 4, so both sides agree by construction.

**WFE/SEV under TCG** [verified: SOURCE-READ.md, `target/arm/tcg/op_helper.c:475-640`, `cpu.c:160`]: the caveat of the first draft (WFE as a yield, SEV as a no-op) is **deleted**: TCG system mode implements the event register, a parked core sleeps in `wfe` and `sev` wakes it, so B6 can test the SEV wake of the spin table as well as its data path. One remaining difference: WFE returns early when `exclusive_addr != -1` (a core that holds an exclusive monitor does not sleep); `park.S` executes no exclusive access, the layer's own code is not assumed to be free of them [hypothesis].

**Cores at reset with PSCI disabled** [verified: SOURCE-READ.md]. The `m1-like` machine sets `vms->psci_conduit = QEMU_PSCI_CONDUIT_DISABLED` (as on the real M1: no EL3, no PSCI firmware; the layer provides PSCI to its guest). Consequences: no `/psci` node is generated and the one of the user's DTB is left as it is; secondaries are NOT powered off, every core runs at reset; the bench therefore starts each secondary at the parking stub with `-device loader,file=park.bin,addr=PARK,force-raw=on` and, per secondary, `-device loader,addr=PARK,cpu-num=N` (the loader sets that CPU's PC after its reset). A Linux `-kernel` must NOT be used (QEMU's own secondary stub would run). Bench differences to remember: `HCR_EL2.TSC` is RES0 without EL3 (a layer that sets it sees no SMC trap); the FADT `arm_boot_arch` is unset (irrelevant, no ACPI is given).

## 3. Part 2 (night 3): PMU (`HACR_EL2[56]`, PMC0) and fast IPI
Hardware calibration target: rung L5 (8 cores, G9 and G10 PASS).

| Id | Task | Effort | QEMU run? | Output |
|---|---|---|---|---|
| P2-0 | **Source read** (no build): how `access_check_cp_reg` builds the syndrome, `CP_ACCESS_*` values, how QEMU defines PMUv3 registers and `HACR_EL2`, how to add `AFSR1_EL2` content on a trap, IPI across CPUs under BQL. Amend the docs | 2 h | no | SOURCE-READ.md part 2 |
| P2-1 | Patch 0009: fast IPI in `wm1-fiq-hub` + `wm1-sysregs` (`IPI_RR_GLOBAL`, `IPI_SR`, field-width variant HF-20, type variants HF-23, bad target) and the parked-core release path under 8 cores | 3 h | W2 | patch |
| P2-2 | Patch 0010: `wm1-pmu` (HACR_EL2 state, PMUv3 `accessfn` replacement, variants `trap-ec18`, `ignored`; PMC0/PMCR0/PMCR1 counting with the virtual clock; `trap-ec3f-*` variants NOT planned: QEMU's `accessfn` path yields only standard syndromes, so EC 0x3F needs a custom exception with a hand-built syndrome plus AFSR1_EL2 contents, realistically more than the three nights; they stay NOT-CLAIMED; overflow FIQ = cut line 1) | 5 h | W2 | patch |
| P2-3 | Maintenance condition (HF-29): `ICH_MISR_EL2` visible from QEMU's GICv3; variant `fiq-physical` wires the GICv3 maintenance output to the hub | 2 h | W2 | patch part |
| P2-4 | Bench checks B5 (cross-core kick), B6 (CPU_ON of cores 1-7 by spin table), B7 (EL1 PMUv3 read through the layer's vPMU: increasing, never decreasing), B8 (variant outcomes), B9 (maintenance FIQ and backstop); conformance additions for HF-20/21/24..26 | 3 h | yes | checks |
| P2-5 | **Build window W2** and the PASS run; variants HF-20 (both field widths), HF-23, HF-27 (`trap-ec18`, `ignored`), HF-25, HF-29 (both); mutation run; update the ranked hardware questions | 3 h | yes | report |

**PASS criteria for part 2**
1. Part 1 PASS still holds (regression of all part-1 scenarios with the new binary).
2. `P2-8core` (8 active cores, `trap` and `trap-notc`): G1-G11 PASS including G9, G10 (calibration against L5); B5, B6 PASS; model counter IPIs sent > 0; no `bad-target` trace; no FIQ storm (layer `storms` = 0).
3. HACR (default `trap-ec18`): B7 PASS (values read through the layer's vPMU increase); the layer's `CATCH` and `hacr:` log lines show the trapped encodings; counter "PMUv3 traps taken" > 0. With `HF-27=ignored`: the declared outcome (layer logs `HACR=0 N=0` or the guest takes UNDEF; **no hang**) holds. The EC 0x3F variants are listed as NOT-CLAIMED (not planned).
4. `HF-20=asahi-docs-fields`: declared outcome (cross-cluster IPI misdelivered -> B5 DIAG-FAIL, finding "layer follows Linux field widths") holds.
5. `HF-29` (ASM, `polled-only` assumed): B9 is judged under both variants; under `polled-only` the layer must still notice the maintenance condition by its own polling, declared outcome SAME or DIAG-FAIL; under `fiq-physical` the backstop must quench (no storm). A HANG is recorded as a finding.
6. Conformance extended and PASS; `build.sh --clean` applies 0001-0010 with no fuzz.
7. Report regenerated: sensitivities of all part-2 rows, updated ranked questions; wording per the claim vocabulary; independent verification passed.

## 4. Part 3 (night 4): a 32-bit-input DART in front of xHCI, bypass vs translation
Not a hardware calibration (no DART result exists yet). Does **not** approve USB bring-up (ADR dart-model).

| Id | Task | Effort | QEMU run? | Output |
|---|---|---|---|---|
| P3-0 | **Source read** (no build): sysbus xHCI `dma` link and DMA in 11.1.2, the IOMMU API (`IOMMUMemoryRegion`, `translate`, notifiers); public DART documents (Asahi `hw/soc/dart.md`, Linux `apple-dart.c` as a fact source) for TTBR/PTE format. Upgrade HF-34 to PUB with the format, or leave it ASM with the simplified format used | 3 h | no | SOURCE-READ.md part 3, ledger edit |
| P3-1 | Patch 0011: `watari-dart` (16 streams, TCR, TTBR, lock bit, PARAMS, error status; bypass variants `full36`/`trunc32`/`fault`; translate with 16 KB pages) | 5 h | W3 | patch |
| P3-2 | `wm1-machine`: `sysbus-xhci` at 0x382280000 behind the DART, AIC IRQ 777 and DART error IRQ 781; DTS fragment for the bench (xHCI node at the DWC3 address, no real vendor registers) | 2 h | W3 | patch part, DTS |
| P3-3 | Bench checks B10 (xHCI NOOP command, buffers below 4 GiB), B11 (buffer above 4 GiB in each mode), B12 (stage-2 window hides the DWC3 global registers: access at +0xc110 faults to the layer's guard) | 4 h | yes | checks |
| P3-4 | **Build window W3**, the matrix run (4 modes x 2 buffer places), the final full regression, `build.sh --clean`, report with the three parts | 3 h | yes | report |

**PASS criteria for part 3**
1. Parts 1 and 2 PASS still hold with the final binary.
2. The matrix table is printed and matches the **declared** expectation: `full36`: both buffers arrive; `trunc32`: the below-4-GiB buffer arrives, the above-4-GiB one does not and the layer/guest reports a failure without a hang; `fault`: DART error status set, IRQ 781 asserted, layer's guard counts it, no storm; `translate`: both arrive through guest-built tables (or the thin model's simplified format, stated).
3. B12 PASS (global registers hidden by the 0x8000-byte window). Note from `docs/design/watari-usb/` (2026-11-29): the layer's default USB mapping is four granules (0x1_0000), so B12 passes only in the **release-call configuration** (`WEL2_USB_RELEASE`: narrows the DWC3 window to 0x8000 and unmaps the DART windows at ExitBootServices) or with a 0x8000-byte mapping built for the check; the check states which configuration it ran.
4. The report states in its first lines: "This matrix shows how our software reacts to each assumption. It does not answer Q-U1." HF-32 remains `ASM`.
5. Full regression: `run-all.sh` (Homebrew QEMU) unchanged; all bench scenarios of parts 1-3 PASS with declared outcomes; `build.sh --clean` PASS; `check_*` PASS.
6. Handoff for the M1 day: the ranked question list (RISKS 5.1 updated) and the proposed read-only measurement list are in the night log; the M1-day bundle itself is a separate task (session plan night 4).
7. Independent verification passed.

## 5. After the three nights
Re-run the mutation set after every layer change that touches `plat_m1`, `apple_fiq`, `catch` or `vpmu_pmc0`; after every M1 day re-grade ledger rows and replay `conform.bin`; update `docs/STATUS.md` with the "bench-consistent" wording; at the end of each night, the session diary (`docs/sessions/`) and FAILURES entries (F-NN) as the project rule demands.

## 6. Part 1: state after the implementation night (2026-11-28/29)
Branch `marco/m1bench-part1`. Nothing below was run on QEMU (rule of the night: no QEMU, no build); the host tests ran.

| Task | State | Evidence |
|---|---|---|
| P1-0 ledger tooling | **done** | `check_facts.py`, `check_licence.py`, 34 host tests with a negative fixture per rule, both exit 0 on the tree |
| P1-1 source read | **done** | SOURCE-READ.md; docs amended |
| P1-2 patch 0004 (`watari-m1` CPU), 0005 (`wm1-var`, `wm1-sysregs`) | **written, applies, syntax-checked**, not built; conformance payload `conform.S` assembles | TASKS P1-6 PASS criteria 1 and 4 open until window W1 |
| P1-3 patch 0006 (`wm1-fiq-hub`, timers) | **written, applies, syntax-checked**, not built | |
| P1-4 patch 0007 (machine), 0008 (UART, watchdog), `park.S`, dtb-fixup | **written**; `park.S` and `dtb-fixup.sh` **tested on the host** (the stub's disassembly is executed by an interpreter for the 8 MPIDRs; the DTB is checked with `fdtget`) | the FDT dump comparison of R11 needs a run |
| P1-5 harness | **mostly done**: `run-m1like.sh` (exits 77 without a patched QEMU, not run), `variants.conf` + parser, `report.py`, `checks.py` (B1-B4 and T1 as **log judges**, not as guest code) | the log patterns are [hypothesis] until the first run |
| P1-6 build window and PASS run | **not done** (needs W1) | |
| P1-7 variants and mutation run | **not done** (declared outcomes are in `variants.conf`) | |
The PASS criteria 1 (build), 2 (regression), 4 (conformance values), 5 (smoke), 6 (variants), 7 (report with sensitivities), 8 (twice) need QEMU; 3 (`check_*`) holds now; 9 (independent verification) is for Opus.

## 7. Part 3: state after the implementation session (2026-11-29, Phase A: no QEMU built, none run)
Branch `marco/m1bench-part3` (from `marco/m3a-night1`).

| Task | State | Evidence |
|---|---|---|
| P3-0 source read | **done** | SOURCE-READ.md section 7; HF-34 stays ASM (no public PTE text reachable) |
| ledger | **done**: HF-33/HF-34 rewritten, HF-42..HF-56 added | `check_facts.py` ok (56 rows) |
| P3-1/P3-2 patches 0010 and 0011 | **built and run** (the earlier "syntax-checked only" state is stale): 0010 was built (`build.sh --clean` rc 0, 0 compiler warnings) and ran the 29 P3 scenarios as declared on 2026-11-28 (`docs/sessions/2026-11-28-marco-01.md:52`, 203 ok, 0 DIFF, logs `$WATARI_DATA/run/m1bench-part3/`) and the G1b cases; 0011 (DWC3 G2 registers, per-write log, exit counters) was built into the separate G2 QEMU image and ran `run-usb-g2.sh` ALL PASS on 2026-12-14 (`ralph/PROGRESS-g2.md`, G2-5 entries, section dated 2026-12-14 01:40) | `check-patches.sh` ok; `docs/STATUS.md` line 3 |
| P3-3 checks | **done on the host**: U4-U8, B10, B11 as log judges (`checks.py judge_usb`), 26 part-3 scenarios in `variants.conf`, `tests/test_usb_bench.py` (an emulation of probe + model replayed through the judge for every scenario) | unit tests ok |
| probe | **written, compiles without warnings, never run** | `el2/guest/bench/usbprobe.c`, `build-usbprobe.sh` |
| P3-4 window W3 (build and run) | **not done** | needs Opus's go |
Cut: B12 (needs the layer and a driver), the guest side of U8 (vSPI 809), DTS fragment for the xHCI node (the probe does not read the FDT), the part-3 mutation report beyond the scenarios above.

## 8. Part 3: window W3 (2026-11-29, Phase B)
`tools/qemu-watari/build.sh --clean` from the local tarball (nothing downloaded): 0 compiler warnings (one meson note about a static `iconv`), log `$WATARI_DATA/run/m1bench-part3/build.log`. Regression: `run-aic.sh` PASS, `run-m1-6.sh` PASS, `P1-conform`, `P1-smoke-trap-s3`, `P1-smoke-notc` unchanged (declared outcomes held). Part 3: all 29 `P3-*` scenarios held their declared outcomes on the first run (both bases twice, identical verdicts); no log pattern needed calibration. Sensitivity: HF-50 and HF-56 are dead for this probe (the probe reads the pre-switch window but no verdict depends on it); HF-58, HF-59, HF-60 are not exercised. What the run showed beyond the emulation: the model sees DMA word by word (16 faults for one failed command, one IRQ rise), the last latched fault is `+0xc` of the ring, not its start (the judge accepts the first 0x40 bytes), QEMU's HCCPARAMS1 is 0x87001 (pstreams mask), and the NOOP completion event is posted synchronously on the doorbell write (the probe's polling assumption held). This matrix is bench-consistent only; it does not answer Q-U1.
