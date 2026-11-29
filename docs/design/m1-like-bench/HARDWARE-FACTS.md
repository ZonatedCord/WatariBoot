<!-- SPDX-License-Identifier: MIT -->
# HARDWARE-FACTS: the fact ledger of the M1-like bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)

## 1. What this file is for

The bench copies our own assumptions about the hardware (the brief says so). This ledger is the countermeasure that
makes the copy **auditable**. Every behaviour the QEMU model implements is one row here, with the strength of its
evidence, and the model may only be written **from this table and from public documents**, never from the layer's code
(`el2/vgic/apple_fiq.c`, `el2/boot/plat_m1.c`, ...), see ADR `draft-m1-bench-independence.md`.

Grades (the only three):

| Grade | Meaning | Examples of evidence |
|---|---|---|
| **HW** | measured on our real M1 (j293, t8103) | `re/m3a-ehw0-measurements.md`, `re/m3a-day2-results.md` |
| **PUB** | stated by a public source that was read (Arm ARM, Linux, Asahi docs, m1n1 read as a fact source only, never copied) | `re/f0-m1-fiq-irq.md`, `re/m3b-usb-display-windows.md` |
| **ASM** | our assumption, no external evidence yet | everything marked [hypothesis] elsewhere |

Rules:
1. The model implements the **assumed** behaviour of a row and, for every `ASM` row and every `PUB` row with a
   disputed or unmeasured detail, at least one **alternative** (column "Variants"). Variants are selected by `-M ...,wm1-var=<id>=<name>`
   (DESIGN-IN-THE-SMALL 3).
2. When the model uses an `ASM` row at run time it prints one line `WM1-HYP <id> <variant>` once per run. The bench
   report counts them. A PASS that rests on `WM1-HYP` lines is **"bench-consistent"**, never [verified].
3. A bench run can never change a grade. Only a hardware measurement (`HW`) or a read public source (`PUB`) can.
   After every M1 day the new measurements are applied to this file in the same commit as the session diary.
4. Column "Sensitivity" is filled by the mutation run (TEST-STRATEGY 5): the number of bench checks whose result
   changes when the row's variant is switched. It orders the questions for the next M1 day (RISKS 5).
5. Row ids are stable (`HF-nn`), never reused. The patches cite them in code as `WM1_FACT("HF-nn")`; `check_facts.py`
   fails when a cited id is missing here or when a row has no consumer (P1-0, TASKS).

## 2. The ledger (parseable: one row per line, pipe separated, header fixed)

| Id | Area | Fact | Evidence | Grade | Variants (assumed first) | Consumer | Sensitivity |
|---|---|---|---|---|---|---|---|
| HF-01 | cpu | MIDR_EL1: E cores 0x611f0221 (part 0x22), P cores 0x611f0231 (part 0x23) | `re/m3a-ehw0-measurements.md` rows 2 and 9 (measured 2026-11-10) | HW | single (per-core MIDR is a "should") | wm1-cpu | n/a |
| HF-02 | cpu | MPIDR_EL1: cores 0-3 = 0x80000000..0x80000003 (Aff1 0), cores 4-7 = 0x80010100..0x80010103 (Aff2 1, Aff1 1); WHOAMI = core index | same, row 2 | HW | single | wm1-cpu, wm1-machine | n/a |
| HF-03 | cpu | ID_AA64MMFR0 0x000012120f100001 (PARange 36 bit, 4 KB and 16 KB, no 64 KB), MMFR1 0x0000000011212100 (VH = 1), PFR0 0x1101000010110111 (EL3 field = 0: not implemented; the ICC_*/ICH_* registers nevertheless exist, see HF-07) | same, rows 3 and 5 (values as handed over by m1n1 on the boot core, not reset values) | HW | single | wm1-cpu | n/a |
| HF-04 | pmu | ID_AA64DFR0_EL1 = 0x10305f09: PMUVer = 0xF (IMPLEMENTATION DEFINED), no PMUv3 | `docs/sessions/2026-11-16-ciani-02.md:8` (rung ID0, primary source; summary in `docs/design/watari-el2/hacr56-pmu.md`) | HW | single | wm1-cpu | n/a |
| HF-05 | pmu | A read of PMCR_EL0 **at EL2** faults with ESR 0x02000000 (UNDEFINED). That an EL1 access is equally UNDEFINED is an inference, not measured [hypothesis] | `docs/sessions/2026-11-16-ciani-02.md:8` (measured at EL2 on 2026-11-16) | HW (EL2) / ASM (EL1) | undef-at-el1 / raz-wi (unknown IMPLEMENTATION DEFINED registers) | wm1-pmu | |
| HF-06 | pmu | MDCR_EL2 bits TPM (6) and TPMCR (5) are RES0: a write of 0xe60 reads back 0xe00; TDA, TDOSA, TDRA stick | `docs/sessions/2026-11-16-ciani-02.md:12` (host test through the proxy, register restored; F-42) | HW | single | wm1-cpu | n/a |
| HF-07 | gic | ICH_VTR_EL2 = 0x90580007: 8 list registers, PRIbits = PREbits = 5, SEIS = 1, TDS = 1 | ehw0 row 3 | HW | single (QEMU's GICv3 reports SEIS = 0: the model overrides the register, a "should") | wm1-cpu | n/a |
| HF-08 | cpu | HCR_EL2.E2H is stuck at 1 (a write of 0 reads back 1); value at hand-over 0x0000032488000038 | ehw0 row 4 and the E2H stuck-bit write test, both 2026-11-10 (`re/m3a-ehw0-measurements.md`) | HW | stuck / writable (mutation only) | wm1-cpu | |
| HF-09 | cpu | CPTR_EL2 = 0x300000 and CNTHCTL_EL2 = 0 as handed over | ehw0 row 6 | HW (hand-over value, not a reset value) | single | wm1-cpu | n/a |
| HF-10 | cpu | CNTFRQ_EL0 = 24 000 000 Hz | ehw0 row 8 | HW | single | wm1-machine | n/a |
| HF-11 | cpu | No EL3 (ID_AA64PFR0.EL3 = 0), so no SMC to firmware: PSCI is ours | ehw0 row 5 (ID_AA64PFR0_EL1 = 0x1101000010110111, EL3 field 0; measured 2026-11-10) | HW | single | wm1-machine | n/a |
| HF-12 | aic | AICv1 at 0x23b100000, window 0xc000 (the ADT lists a second range 0x23b108000 size 0x1000 inside it), INFO = 0x000a0380, NR_IRQ = 896, WHOAMI at +0x2000 | ehw0 row 1, row 14 | HW | single | watari-aic (patch 0001, extended) | n/a |
| HF-13 | aic | EVENT = die/type/number word; reading EVENT auto-masks the source; SW_SET is level-like (re-fires until SW_CLR); a masked source delivers nothing; no spurious zero event | AIC write test of 2026-11-10, `re/m3a-ehw0-measurements.md` "AIC software-trigger and mask behaviour" (`tools/m3a/aic_qd5.py`) | HW | assumed / EVENT does not auto-mask (mutation) | watari-aic | |
| HF-14 | aic | A hardware **edge** that arrives while the source is masked is latched and delivered at unmask | not measured (needs a real edge source, E-HW1) | ASM | latch / drop / level-only | watari-aic | |
| HF-15 | fiq | The FIQ sources the OS must poll one by one (no global status): fast IPI, EL0 physical and virtual timer, guest (EL02) physical and virtual timer, core PMU, uncore PMU; the timer and PMU nodes are wired to FIQ, not to the AIC IRQ pin | `re/f0-m1-fiq-irq.md` section 1 (Linux `irq-apple-aic.c`, `t8103.dtsi`, Asahi `aic.md`) | PUB | single | wm1-fiq-hub | |
| HF-16 | fiq | VM_TMR_FIQ_ENA_EL2 = S3_5_C15_C1_3, bit 0 = V gate, bit 1 = P gate; these are "the only real mask bits" of the guest timers | `re/f0-m1-fiq-irq.md` section 1, rows 4 and 5 (Linux `irq-apple-aic.c:187-189` for the register, `:502` for the "only real mask bits" comment) | PUB | single | wm1-sysregs | |
| HF-17 | fiq | With the gate **clear** the guest-timer line does not reach the FIQ pin; with it set the line follows ENABLE and ISTATUS and not IMASK. The hardware run of 2026-11-13 shows the timers (INTID 27, 30) delivered through the layer | PUB for the register; `re/m3a-day2-results.md` rung L4 of 2026-11-13 (G7, G8 PASS) for the open-gate case (HW); the closed-gate effect is not measured | ASM (closed gate) | gate-closed-masks / gate-ignored / gate-inverted | wm1-fiq-hub | |
| HF-18 | fiq | CNTV_CTL_EL02 = S3_5_C14_C3_1 and CNTP_CTL_EL02 = S3_5_C14_C2_1 are the architectural FEAT_VHE encodings (the guest's virtual and physical timer seen from EL2); CNTHV/CNTHP_CTL_EL2 are S3_4_C14_C3_1 / C2_1 | Linux v6.12 `sysreg.h:650,653` and Arm ARM D8.13.2 [hypothesis: both citations appear in no repo note; to be read by the model author in P1-1 before this row counts as PUB] | PUB | single | wm1-sysregs (QEMU already has them with FEAT_VHE) | n/a |
| HF-19 | fiq | The EL2 timers (CNTHV, CNTHP) and the EL0 timers reach FIQ without a gate | HF-15 | PUB | ungated / gated (by the same bits, mutation) | wm1-fiq-hub | |
| HF-20 | ipi | Fast IPI: IPI_RR_GLOBAL_EL1 = S3_5_C15_C0_1 (write only): target core and cluster fields, type [29:28] (0 immediate, 1 retract, 2 deferred, 3 nowake). Field widths are disputed: Linux core [7:0] cluster [23:16], Asahi docs core [3:0] cluster [20:16] | `re/f0-m1-fiq-irq.md` section 1 | PUB (disputed) | linux-fields / asahi-docs-fields | wm1-fiq-hub | |
| HF-21 | ipi | IPI_SR_EL1 = S3_5_C15_C1_1: bit 0 pending, write 1 clears; a pending fast IPI asserts the target core's FIQ until cleared | same; also Linux `drivers/irqchip/irq-apple-aic.c` (read 2026-11-29, https://raw.githubusercontent.com/torvalds/linux/master/drivers/irqchip/irq-apple-aic.c): `SYS_IMP_APL_IPI_SR_EL1 sys_reg(3, 5, 15, 1, 1)`, `IPI_SR_PENDING BIT(0)`, the FIQ handler tests the bit and the driver clears it by writing `IPI_SR_PENDING` (also at CPU init). Access level and reset value are not stated: see HF-41 | PUB | single; "level until cleared" vs "edge" (mutation) | wm1-fiq-hub | |
| HF-22 | ipi | G9 and G10 PASS on 8 cores through the layer (the CPU_ON wake of secondaries uses the spin table plus SEV, not an IPI: `docs/design/watari-el2-m1boot/DESIGN.md:123`). Whether the checks exercised the fast IPI at all is **not established** | `re/m3a-day2-results.md` rung L5, 2026-11-13 (verdict only) | HW (verdict G9/G10) / ASM (fast-IPI delivery between cores) | n/a | wm1-fiq-hub | n/a |
| HF-23 | ipi | The IPI types retract, deferred and nowake behave as their names say; delivery to a core in WFI wakes it | not measured | ASM | immediate-only (types 1-3 UNDEF / ignored / as named) | wm1-fiq-hub | |
| HF-24 | pmu | PMCR0_EL1 = S3_1_C15_C0_0: IMODE [10:8] (4 = FIQ), IACT bit 11; with IMODE = FIQ and IACT set the core PMU asserts FIQ | `re/f0-m1-fiq-irq.md` source 6 (Linux `apple_m1_pmu.h`); re-read 2026-11-29: https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/include/asm/apple_m1_pmu.h (`SYS_IMP_APL_PMCR0_EL1 sys_reg(3, 1, 15, 0, 0)`, `PMCR0_CNT_ENABLE_0_7 GENMASK(7,0)`, `PMCR0_IMODE GENMASK(10,8)` with OFF 0, PMI 1, AIC 2, HALT 3, FIQ 4, `PMCR0_IACT BIT(11)`, `PMCR0_PMI_ENABLE_0_7 GENMASK(19,12)`) and https://raw.githubusercontent.com/torvalds/linux/master/drivers/irqchip/irq-apple-aic.c (the FIQ handler treats IMODE == FIQ and IACT set as the core PMU FIQ; CPU init clears IMODE and IACT). Whether software can write IACT is not stated: the model keeps it as plain storage (HF-41) | PUB | single | wm1-sysregs, wm1-fiq-hub | |
| HF-25 | pmu | PMCR0 bit 0 = counter 0 enable; PMCR1_EL1 = S3_1_C15_C1_0 bits 8 and 16 = counter 0 counts at EL0 / EL1 (A64); PMC0_EL1 = S3_2_C15_C0_0 is a free-running cycle counter | Bit positions and encodings are PUB: https://raw.githubusercontent.com/torvalds/linux/master/arch/arm64/include/asm/apple_m1_pmu.h (`SYS_IMP_APL_PMCR1_EL1 sys_reg(3, 1, 15, 1, 0)`, `PMCR1_COUNT_A64_EL0_0_7 GENMASK(15,8)`, `PMCR1_COUNT_A64_EL1_0_7 GENMASK(23,16)`, `SYS_IMP_APL_PMC0_EL1 sys_reg(3, 2, 15, 0, 0)`, `PMSR_OVERFLOW GENMASK(9,0)`); that PMC0 is a free-running cycle counter, its width and rate are ASM (`pmc0-vpmu.md` marks it [hypothesis]); the model counts 3 cycles per virtual ns while PMCR0 bit 0 and a PMCR1 bit 8 or 16 are set | ASM | assumed / always-counts / frozen / wrap48 | wm1-pmu | |
| HF-26 | pmu | HACR_EL2 is the architectural encoding S3_4_C1_C1_7 | llvm-mc, Arm ARM D24.2, `hacr56-pmu.md` | PUB | single | wm1-sysregs | n/a |
| HF-27 | pmu | HACR_EL2 bit 56 set makes the PMUv3 accesses of EL1 and EL0 trap to EL2 | a description of another hypervisor for this SoC, not measured here (`hacr56-pmu.md` "Hypothesis") | ASM | trap-ec18 / ignored (bit is RAZ/WI: the guest still gets UNDEF) / trap-ec3f-iss-in-afsr1 and trap-ec3f-iss-in-esr (**not planned in nights 2-4**: they need a custom exception with a hand-built syndrome and AFSR1_EL2, see RISKS R6) | wm1-pmu | |
| HF-28 | pmu | Bit 56 may also trap other IMPLEMENTATION DEFINED registers | `hacr56-pmu.md` risks | ASM | pmu-only / pmu-plus-pmcr0 | wm1-pmu | |
| HF-29 | gic | Linux does not take the vGIC maintenance interrupt as a physical FIQ: it synthesises a "fake FIQ" (`AIC_VGIC_MI`) when, inside its FIQ handler, ICH_HCR_EL2.En is set and ICH_MISR_EL2 is non-zero. Whether the hardware raises a FIQ of its own for the maintenance condition is unknown | `re/f0-m1-fiq-irq.md:43` (Linux `irq-apple-aic.c:428-441,1102-1115`) | ASM | polled-only (assumed: the condition is visible in ICH_MISR_EL2 and raises no FIQ by itself) / fiq-physical (the hub asserts FIQ while MISR != 0) | wm1-fiq-hub | |
| HF-30 | dart | DART t8020 family: 16 streams, 32-bit input, 36-bit output, 4 TTBRs per stream, page size from PARAMS1 (16 KB on the M1 [hypothesis: two drivers assume it, no hardware read]) | `re/m3b-usb-display-windows.md` section 3 (Linux `apple-dart.c`, U-Boot) | PUB | single | wm1-dart | |
| HF-31 | dart | Stream TCR: translate enable bit 7, BYPASS_DART bit 8, BYPASS_DAPF bit 12; CONFIG lock bit 15 blocks changes | same | PUB | single | wm1-dart | |
| HF-32 | dart | Hardware bypass with a 32-bit input and 36-bit output passes the **full 36-bit** DMA address of the device (RAM at 0x8_0000_0000) | open question Q-U1; no source | ASM | full36 / trunc32 (upper bits dropped) / fault (error flag, transaction aborted) | wm1-dart | |
| HF-33 | dart | m1n1 leaves the used dart-usb stream in bypass (TCR = the two bypass bits) | read from m1n1 source, not measured | ASM | bypass / translate-with-empty-tables / locked | wm1-dart | |
| HF-34 | dart | Page-table format of the t8020 DART (levels, PTE bits, 16 KB granule) | to be read from the Asahi `hw/soc/dart.md` and Linux `apple-dart.c` in task P3-0; until then no row detail | ASM | to be written in P3-0 | wm1-dart | |
| HF-35 | usb | DWC3/xHCI of usb-drd0 at 0x382280000 (xHCI part 0x8000 bytes; vendor block at 0x38228cd00); usb-drd0 interrupts 777-780 and 736 (777 = the xHCI line); the two DART streams at 0x382f00000 and 0x382f80000 share IRQ 781 | IRQ numbers: `re/m3a-ehw0-measurements.md` row 11 (777-780, 736; HW, 2026-11-10); addresses and IRQ 781: `re/m3b-usb-display-windows.md:75,85` and `re/m3b-inherited-state.md:164` (asahi `t8103.dtsi`, ADT; PUB) | HW (IRQ 777-780, 736) / PUB (addresses, IRQ 781) | single | wm1-machine, wm1-dart | |
| HF-36 | uart | S5L UART at 0x235200000 size 0x4000, AIC IRQ 605; registers as the Samsung UART (ULCON, UCON, UTRSTAT, UTXH, URXH) | ehw0 row 13 (address, HW); Linux `samsung_tty.c` register map (PUB) | HW/PUB | single | wm1-uart | n/a |
| HF-37 | wdt | Watchdog at 0x23d2b0000: writing the reset trigger reboots the machine in under 5 s on hardware; the bench maps "reboot" to QEMU `system_reset` | `re/m3a-day2-results.md` rung L1 of 2026-11-13 (reset works, HW); `D:wdt.md` of AsahiLinux/docs at HEAD 0d1f891 (`re/f0-m1-fiq-irq.md:17,102`; the full path and URL are [hypothesis] until P1-1; PUB) | HW | single | wm1-wdt | n/a |
| HF-38 | boot | Secondaries are parked by m1n1 in a spin loop at EL2 with MMU and caches off and are released through `cpu-release-addr` plus SEV | `docs/design/watari-el2-m1boot/DESIGN.md` section 2 (m1n1 source read) | PUB | single | wm1-machine (parking stub) | n/a |
| HF-39 | mem | RAM base 0x800000000, 8 GB; DRAM contents do not survive a reset | ehw0, `m1-dram-not-retained` (project memory) | HW | single | wm1-machine | n/a |
| HF-40 | pmu | Uncore PMU: UPMCR0_EL1 = S3_7_C15_C0_4 with IMODE [18:16] (0 off, 2 AIC, 3 HALT, 4 FIQ); UPMSR_EL1 = S3_7_C15_C6_4 with IACT bit 0; IMODE = FIQ and IACT set asserts the core's FIQ (Linux logs "Uncore PMC FIQ fired. Masking." and sets IMODE to off) | Linux `drivers/irqchip/irq-apple-aic.c` read 2026-11-29 (https://raw.githubusercontent.com/torvalds/linux/master/drivers/irqchip/irq-apple-aic.c): `SYS_IMP_APL_UPMCR0_EL1 sys_reg(3, 7, 15, 0, 4)`, `SYS_IMP_APL_UPMSR_EL1 sys_reg(3, 7, 15, 6, 4)`, `UPMSR_IACT BIT(0)`, `UPMCR0_IMODE GENMASK(18, 16)`, `UPMCR0_IMODE_OFF 0`, `UPMCR0_IMODE_FIQ 4`. What sets IACT and whether UPMSR is writable are not stated: the model keeps UPMSR read-as-zero, write-ignored (no uncore event), so the uncore FIQ cannot rise | PUB | single | wm1-sysregs, wm1-fiq-hub | |
| HF-41 | pmu | Access level, reset value and writable bits of the Apple PMU and IPI_SR registers (PMCR0, PMCR1, PMC0, UPMCR0, UPMSR, IPI_SR) are not publicly stated; the model gives PMCR0, PMCR1, PMC0 EL1 access and UPMCR0, UPMSR, IPI_SR EL2-only access (op1 = 1, 2 vs 5, 7), reset 0, all bits plain read/write storage (UPMSR RAZ/WI, IPI_SR write-1-to-clear bit 0). The only measured fact is that PMCR_EL0 (PMUv3) UNDEFs at EL2 (HF-05) | no public source for these three properties; encodings come from HF-21, HF-24, HF-25, HF-40 | ASM | assumed / el2-only | wm1-sysregs | |

## 3. How the ledger is used by the people and agents

- **Model author** (an agent that has not read the layer's `plat_m1`/`apple_fiq` sources): reads this table and the
  public sources named in "Evidence". If a row is too thin to implement, the author asks (adds a question to
  RISKS section 6) instead of guessing. Guessing is how the bench would silently copy the layer.
- **Layer author**: reads the same table to see which of their assumptions are `ASM`. A layer bug found by a
  variant is fixed in the layer; a wrong row is fixed here and in the model, in a separate commit.
- **Reviewer** (independent verifier, as the project rule demands): checks that each patch hunk cites an id and that no
  row was upgraded without a `HW`/`PUB` source.
- **M1 day planner**: sorts the `ASM` rows by "Sensitivity" and takes the top ones as the read-only measurement list
  of the next hardware day (RISKS 5).

## 4. Rows that the bench can never settle (listed so nobody tries)

HF-14, HF-17 (closed gate), HF-22 (fast-IPI use), HF-23, HF-25, HF-27, HF-28, HF-32, HF-33, HF-34. For these the bench shows **how much
our code depends on the answer**, not what the answer is. The answer comes from the M1.
