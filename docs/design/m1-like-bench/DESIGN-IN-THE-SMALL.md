<!-- SPDX-License-Identifier: MIT -->
# DESIGN-IN-THE-SMALL: the M1-like QEMU bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md)
- Signatures are design sketches in C-like form for QEMU 11.1.2 [verified for part 1: SOURCE-READ.md and the part-1 patches, which pass `clang -fsyntax-only` against the 11.1.2 headers]. They are not implementation.

## 1. Naming and error conventions
- QEMU side: type names `watari-*` (devices), `watari-m1-arm-cpu` (CPU), C prefix `wm1_` (functions, statics), `WM1_` (macros, enums), option names `m1-like`, `wm1-var`, `wm1-trace`.
- Ledger ids `HF-nn`; check ids `Bn` (bench checks, B1..B12, never collide with the layer's `G1..G12`); scenario ids `P<part>-<name>` (for example `P1-smoke`).
- Log lines (stable, one per event, no ANSI): `WM1-HYP <HF-id> <variant>` (once per run per id), `WM1-TRACE <module> <event> k=v ...` (only with `wm1-trace=on`), `WM1-CONF <HF-id> <name>=<hex> ...` (conformance payload), `Watari EL1: <text> Bn PASS|FAIL|SKIP <key>` (bench checks, same shape as the G lines of `run-m1guest.sh`).
- Errors in QEMU code: configuration errors use `Error **errp` and make QEMU exit non-zero before the guest starts (unknown variant name, an `m1-like` combination that needs a missing option, -smp > 8). Guest-visible errors follow the **modelled hardware** (UNDEF, bus error, DART error status), never a QEMU abort. Internal inconsistency = `g_assert_not_reached()` with the ledger id in a comment.
- Errors in MIT tooling: Python scripts exit 0 = ok, 1 = check failed (messages "FAIL <id>: <reason>"), 2 = usage or environment error; bash scripts exit 77 = skipped (no patched QEMU, as the existing `run-aic.sh`), 2 = setup failure.
- Style: QEMU files follow QEMU's coding style; MIT C follows the project's (`.c` with `// SPDX` first line); every new file starts with an SPDX tag (GPL-2.0-or-later for patches, MIT otherwise).

## 2. QEMU options and addresses (public surface of the model)
### 2.1 Command line
```
qemu-system-aarch64 \
  -M virt,virtualization=on,gic-version=3,m1-like=on,aic=on,ram-base=0x800000000[,wm1-var=HF-17=gate-ignored][,wm1-trace=on] \
  -cpu watari-m1 -smp 8 -m 1G -accel tcg -nographic -no-reboot \
  -dtb build/j293-bench.dtb -kernel el2/boot/build-chain/wel2.bin -append "wel2.guest=<addr> wel2.cpuif=trap" \
  -device loader,file=el2/guest/build/m1guest.bin,addr=<ram-base + guest offset>,force-raw=on \
  -chardev file,id=u0,path=<log> -serial none -monitor none      # the S5L UART is attached by m1-like to chardev "u0"
```
The bench MIT tooling lives in `tools/m1bench/`, not in `tools/qemu-watari/` (ADR licence). Preconditions: `m1-like=on` requires `-cpu watari-m1`, `virtualization=on`, `gic-version=3`, `secure=off` (no EL3), `-smp` 1..8, and an explicit `-dtb` (the machine
refuses to guess an FDT). Postcondition: PSCI is disabled (`psci_conduit = DISABLED`), no core is powered off, all run at reset; `-device loader,cpu-num=N,addr=PARK` puts each secondary in the parking stub (2.3). `-cpu watari-m1` is the registered type name `watari-m1-arm-cpu`; `m1-like` forces `aic=on` and `aic-routes=none`, and defaults `ram-base` to 0x800000000. Errors: any violated precondition -> `error_setg`, exit 1.
### 2.2 Address table (t8103), from the ledger
| Block | Address | Size | Ledger |
|---|---|---|---|
| RAM | `ram-base` = 0x800000000 | `-m` | HF-39 |
| AIC | 0x23b100000 | 0xc000 | HF-12 |
| S5L UART0 | 0x235200000 | 0x4000 | HF-36 |
| Watchdog | 0x23d2b0000 | 0x4000 | HF-37 |
| xHCI (part 3) | 0x382280000 | 0x8000 | HF-35 |
| DART usb0 stream 0 / 1 (part 3) | 0x382f00000 / 0x382f80000 | 0x4000 each [hypothesis: size] | HF-35 |
The GICv3 distributor and redistributors stay at the `virt` default addresses (below 4 GiB) and are not in the FDT.
### 2.3 Parked secondaries
Each secondary starts at EL2 with MMU off at a **parking stub** (`tools/m1bench/park.S`, MIT, about 20 instructions, loaded by `-device loader,cpu-num=N`): it does not parse the FDT; it derives its core index from MPIDR and loops `wfe; ldr x1,[SPIN_BASE+8*idx]; cbz x1,loop; br x1` on a fixed per-core slot area, and `b-run` writes the matching `cpu-release-addr` into the DTB (TASKS 2.1). [verified: HF-38 behaviour from `docs/design/watari-el2-m1boot/DESIGN.md` section 2]. The model start state (`start-powered-off=false`, reset PC) is set by `wm1-machine`.
### 2.4 Model counters (no guest-visible debug device)
**Decision: no debug MMIO page.** A device that does not exist on the M1 would be a fidelity hole and a stage-2 map entry to explain. The model keeps counters inside QEMU
(timer FIQs asserted per core, timer GIC PPI assertions (must stay 0), IPIs sent, PMUv3 traps taken, `WM1-HYP` lines) and prints one line `WM1-TRACE counters k=v ...` at QEMU exit
(with `wm1-trace=on` or always for the counters line, cost nil). The harness parses it; bench checks inside the guest judge only what the guest and the layer's own stats lines can see.

## 3. Variant selection
`-M ...,wm1-var=HF-17=gate-ignored+HF-20=asahi-docs-fields`. Grammar: one `wm1-var` option whose value is a list of `<HF-id>=<variant>` joined with `+` (a `-M` option cannot be given twice [hypothesis: QemuOpts keeps the last one; the join is safe either way]); unknown id or variant = `error_setg`; ids with
no variants in the ledger are rejected; the default of every id is the **first** name in the ledger "Variants" column.
```c
/* wm1-var (patch 0005). Preconditions: wm1_var_init() ran at machine creation. */
void wm1_var_init(const char *const *assignments, Error **errp);   /* parse and validate against the table */
int  wm1_var(const char *fact_id);          /* index of the selected variant, 0 = assumed; never fails for a known id */
void wm1_hyp(const char *fact_id);          /* prints "WM1-HYP <id> <variant>" once per id and run; no-op for HW/PUB rows */
#define WM1_FACT(id)  /* expands to nothing; marker for check_facts.py: the id must exist in the ledger */
```
Example (consumer, fiq hub, HF-17):
```c
static bool wm1_gate_open(WM1State *s, unsigned core, WM1TimerSel t)
{
    WM1_FACT("HF-17"); wm1_hyp("HF-17");
    switch (wm1_var("HF-17")) {
    case 0: return s->vm_tmr_fiq_ena[core] & (t == WM1_TMR_V ? 1 : 2);   /* gate-closed-masks (assumed) */
    case 1: return true;                                                  /* gate-ignored */
    case 2: return !(s->vm_tmr_fiq_ena[core] & (t == WM1_TMR_V ? 1 : 2)); /* gate-inverted */
    }
    g_assert_not_reached();
}
```

## 4. Key interfaces
### 4.1 `wm1-sysregs` (patch 0005)
```c
typedef struct WM1State { uint64_t vm_tmr_fiq_ena, ipi_sr, pmcr0, pmcr1, pmc0, upmcr0, upmsr, hacr_el2; /* per core */ } WM1State;
typedef struct WM1RegHooks { void (*on_write)(void *owner, unsigned core, WM1Reg id, uint64_t val); uint64_t (*on_read)(void *owner, unsigned core, WM1Reg id); } WM1RegHooks;
void wm1_sysregs_init(ARMCPU *cpu, WM1State *st, const WM1RegHooks *hooks, void *owner);
```
- Pre: called once per CPU after realize (the GIC does the same with `define_arm_cp_regs`), before the first instruction; QEMU 11.1.2 has no `_with_opaque` variant, so the callbacks find their state through `env_cpu(env)->cpu_index` [verified]. Part 1 defines HF-16 only (`S3_5_C15_C1_3`, `PL2_RW`, `ARM_CP_IO`); HF-18 is QEMU's own FEAT_VHE. Post: every encoding of HF-16, HF-18, HF-20, HF-21, HF-24..HF-26 is defined with the reset value of its row; all other encodings of the Apple op1/CRn space (`S3_<0..7>_C15_*`) UNDEF at every EL (HF-05 behaviour for unknown IMPLEMENTATION DEFINED registers is **ASM**, variant `HF-05=raz-wi` is listed there).
- Errors: access from EL0 to an EL1+ register -> UNDEF (architectural); write to a read-only register (IPI_RR_GLOBAL read, UPMSR write) -> UNDEF.
- Example: layer writes `msr S3_5_C15_C1_3, x0` (gates) -> `on_write(core, WM1_VM_TMR_FIQ_ENA, v)` -> hub `recompute(core)`.
### 4.2 `wm1-fiq-hub` (patches 0006, 0009, 0010)
```c
typedef enum { WM1_SRC_CNTV_EL02, WM1_SRC_CNTP_EL02, WM1_SRC_CNTHV, WM1_SRC_CNTHP, WM1_SRC_CNTV_EL0, WM1_SRC_CNTP_EL0,
               WM1_SRC_IPI, WM1_SRC_PMU, WM1_SRC_UPMU, WM1_SRC_MAINT, WM1_SRC_GIC_FIQ, WM1_SRC_COUNT } WM1FiqSrc;
void wm1_fiq_attach_cpu(WM1FiqHub *h, unsigned core, ARMCPU *cpu);      /* connects ARM_CPU_FIQ [hypothesis: name checked in P1-2] */
void wm1_fiq_input(WM1FiqHub *h, unsigned core, WM1FiqSrc src, bool level);   /* level change from a device or timer output */
void wm1_ipi_send(WM1FiqHub *h, unsigned from, uint64_t rr_global_value);     /* decodes core/cluster/type per HF-20 variant */
```
- Pre: all CPUs attached before reset. Post: the CPU FIQ pin = OR over sources of (level AND gate), **including `WM1_SRC_GIC_FIQ`**, the FIQ output of the GICv3 that `virt` would otherwise wire straight to the same pin (ARCHITECTURE 5.1); `recompute(core)` runs after every `wm1_fiq_input`, gate write, `IPI_SR` write, `PMCR0` write, `ICH_HCR` write.
- Errors: `rr_global` naming a core >= `-smp` is ignored and traced (`WM1-TRACE ipi bad-target`), as an unwired IPI would be [hypothesis: HF-20 does not say]; type 1..3 per HF-23 variant.
- Example: core 2 writes `IPI_RR_GLOBAL = (cluster 1 << 16) | core 0 << 0` -> target index 4 gets `ipi_sr |= 1` -> its FIQ rises -> the layer polls `IPI_SR`, writes 1, the hub lowers the line.
### 4.3 `wm1-pmu` (patch 0010)
```c
void wm1_pmu_install(ARMCPU *cpu, WM1State *st, WM1FiqHub *hub);
static CPAccessResult wm1_pmuv3_access(CPUARMState *env, const ARMCPRegInfo *ri, bool isread);   /* the accessfn of every PMUv3 register */
```
- Post: with HACR[56] clear, returns `CP_ACCESS_UNDEFINED` (HF-05); with it set: variant 0 `trap-ec18` returns `CP_ACCESS_TRAP_EL2`; `ignored` always UNDEFs. The `trap-ec3f-*` variants would need a custom exception with a hand-built syndrome and AFSR1_EL2 contents, which QEMU's `accessfn` path does not give: **not planned** (RISKS R6).
- PMC0 counts virtual-clock ticks while `PMCR0` bit 0 and the `PMCR1` level bit are set (HF-25 assumed), 64-bit, never decreasing; under `-icount` it is deterministic.
### 4.4 `watari-dart` (patch 0011)
```c
IOMMUTLBEntry wm1_dart_translate(IOMMUMemoryRegion *iommu, hwaddr iova, IOMMUAccessFlags flag, int idx);
```
- Pre: stream index from the DMA master id (xHCI streams 0 and 1). Post: bypass -> `{iova -> iova}` per HF-32 variant (`full36` identity at 36 bit, `trunc32` masks to 32 bit, `fault` sets `ERROR` and returns `IOMMU_NONE`); translate -> walk the table at TTBR in guest RAM (HF-34 format); error -> `ERROR_STATUS` set, AIC IRQ 781 (level) raised.
- Registers: TCR (HF-31), TTBR0..3, ERROR_STATUS, CONFIG (lock bit 15), PARAMS1/2 (page size, bypass supported). Write to TCR when locked: ignored and traced.
### 4.5 Bench checks (guest, MIT)
```c
/* el2/guest (extension), same reporting helpers as G1..G12 */
static void check_b3_timer_fiq(void);   /* arms CNTV 3 times, expects 3 virtual interrupts and, from the layer's stats line, M1 FIQs >= 3 */
```
List: B1 identity (MIDR/MPIDR/ID regs vs ledger HW rows, read through the layer's emulated ID reads), B2 E2H/HCR view (layer reports `E2H=1`), B3 timer via FIQ, B4 closed gate (a closed core is not woken by a firing guest timer; judged under the HF-17 variants), B5 fast IPI cross-core, B6 CPU_ON by spin table on 8 cores, B7 HACR trap path (EL1 `mrs PMCCNTR_EL0` returns increasing values), B8 PMU variant outcomes, B9 maintenance FIQ, B10-B12 DART/xHCI matrix. Output: `Watari EL1: <text> Bn PASS <key>`.
### 4.6 Harness
```
run-m1like.sh <scenario-id> [--var HF-nn=name]... [--cpuif hw|trap|trap-notc] [--smp N] [--icount]
```
Pre: patched QEMU at `$QEMU` or the default path (exit 77 if absent or if `-M virt,help` lacks `m1-like`); no other QEMU running (lock file); the layer and guest images built. Post: logs in `$WATARI_DATA/run/m1like/<scenario>-<utc-stamp>/` (command line first), exit 0 only if every check of the scenario had its **declared** outcome. Timeout 180 s per run (the existing bench uses 60 s for the guest).
```
report.py --logs DIR --facts HARDWARE-FACTS.md [--mutation DIR]
```
Output (Markdown): table `check x variant -> declared, observed, verdict`; `WM1-HYP` lines count per run; list "rows used by passing checks"; sensitivity per row (needs the mutation directory); the ranked hardware questions (ASM rows sorted by sensitivity, then by "never settled by the bench" flag from ledger section 4).
### 4.7 `check_facts.py`
Parses the ledger table; scans `tools/qemu-watari/patches/*.patch` for `WM1_FACT("HF-nn")` and `wm1_var("HF-nn")` strings; fails (exit 1) on: cited id missing, row without grade, row without consumer module and not marked n/a, `ASM` row without variant column entry, variant in the ledger absent in code, patch hunk adding a register without any citation within 20 lines [hypothesis: heuristic, tuned in P1-0].

## 5. Observability
`wm1-trace=on` prints `WM1-TRACE` lines (timer FIQ asserted/deasserted, gate changes, IPI send/ack, HACR trap, DART translate result). Off by default (no cost, no noise). Counters are printed once at QEMU exit.

## 6. Example session (design target, not run)
```
tools/qemu-watari/build.sh                         # only in a build window, no other QEMU
el2/boot/run-all.sh                                # regression with the Homebrew QEMU: unchanged
tools/m1bench/run-m1like.sh P1-smoke   # layer on plat_m1, B1-B3, G1-G12
tools/m1bench/run-m1like.sh P1-smoke --var HF-17=gate-ignored
python3 -I tools/m1bench/report.py --logs $WATARI_DATA/run/m1like --facts docs/design/m1-like-bench/HARDWARE-FACTS.md
```
