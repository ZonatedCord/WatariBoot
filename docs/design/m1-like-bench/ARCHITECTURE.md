<!-- SPDX-License-Identifier: MIT -->
# ARCHITECTURE: the M1-like QEMU bench

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [HARDWARE-FACTS](HARDWARE-FACTS.md) · [TASKS](TASKS.md)
- QEMU internals named below (file names, `ARMCPRegInfo`, `TYPE_OR_IRQ`, `IOMMUMemoryRegion`) are from QEMU's public API as read for patches 0001-0003 or from public documentation; every place where the 11.1.2 source has not been read in this session is marked **[hypothesis]** and is a task step (TASKS: "source read").

## 1. Decision in five lines
1. Approach: **A, QEMU device-model patches** on 11.1.2 (ADR `draft-m1-bench-qemu-model`); B (emulate in a guest) and C (trap-and-emulate harness) are impossible or untrue to the layer.
2. The machine is `virt` in a mode `m1-like=on`: Apple CPU model, Apple sysreg bank, a FIQ hub, AIC/UART/watchdog at their real addresses, parked cores; the FDT is the project's own `j293-minimal.dts` through `-dtb`.
3. The layer image and the EL1 test guest are the existing ones; the layer picks `plat_m1` from the FDT. The only new guest code is a set of bench checks B1-B12.
4. Trust is managed by a fact ledger (39 rows, grades HW/PUB/ASM), variants for every assumption, a conformance suite of the model alone, and mutation sensitivity (ADR independence).
5. GPL code stays in `tools/qemu-watari/patches/`; everything else is MIT (ADR licence). Nothing is downloaded: tarball, build image, dtc and ninja are already there.

## 2. C4 level 1: context
```mermaid
flowchart LR
    Marco([Marco / Opus session])
    Agents([Sonnet agents: layer author, model author, verifier])
    subgraph Bench[M1-like bench]
        Q[Patched QEMU 11.1.2 with machine virt, m1-like=on]
        H[Bench harness: run, report, fact checker]
    end
    Layer[Watari EL2 layer, plat_m1, MIT]
    Guest[EL1 test guest G1-G12 + bench checks B1-B12]
    Ledger[(HARDWARE-FACTS ledger)]
    M1[(Real M1 j293: measurements, M1 days)]
    Pub[(Public sources: Arm ARM, Linux, Asahi docs)]
    Marco --> H
    Agents --> H
    H --> Q
    Q -->|runs| Layer
    Layer -->|enters at EL1| Guest
    Ledger -->|only input of| Q
    Pub --> Ledger
    M1 -->|re-grades rows| Ledger
    H -->|ranked questions| Marco
    Q -->|logs, WM1-HYP lines| H
```

## 3. C4 level 2: containers
```mermaid
flowchart TB
    subgraph Host[Bench Mac, 8 GB, one QEMU at a time]
        subgraph GPL[GPL island: tools/qemu-watari/]
            P[patches 0001-0011]
            B[build.sh: pristine tarball, apply, ninja]
        end
        subgraph MIT[MIT side: el2/ and tools/m1bench/]
            RUN[tools/m1bench/run-m1like.sh + variants.conf]
            REP[tools/m1bench/report.py]
            CHK[tools/m1bench/check_facts.py, check_licence.py]
            CONF[el2/guest/bench: conformance payload, no layer]
            GCHK[el2/guest: bench checks B1-B12]
            LAY[el2/: Watari EL2 layer]
            DTS[tools/m3a/j293-minimal.dts]
        end
        QB[(qemu-system-aarch64, built binary in /private/tmp/watari-qemu)]
        LEDG[(docs/design/m1-like-bench/HARDWARE-FACTS.md)]
    end
    P --> B --> QB
    LEDG --> CHK
    CHK -. reads patches for WM1_FACT ids .-> P
    RUN --> QB
    RUN --> DTS
    RUN --> LAY
    RUN --> GCHK
    RUN --> CONF
    QB -->|serial + trace logs| REP
    LEDG --> REP
```

## 4. C4 level 3: components (modules)
Dependency graph is acyclic (arrows = "depends on"):
```mermaid
flowchart LR
    machine[wm1-machine] --> cpu[wm1-cpu]
    machine --> sysregs[wm1-sysregs]
    machine --> hub[wm1-fiq-hub]
    machine --> aic[watari-aic]
    machine --> uart[wm1-uart]
    machine --> wdt[wm1-wdt]
    machine --> dart[wm1-dart]
    hub --> sysregs
    pmu[wm1-pmu] --> sysregs
    pmu --> hub
    machine --> pmu
    dart --> iommu[(QEMU IOMMU API)]
    cpu --> qcpu[(QEMU target/arm)]
    sysregs --> qcpu
    var[wm1-var: variant table] --> facts[(ledger ids)]
    hub --> var
    pmu --> var
    dart --> var
    aic --> var
```

Component table (QEMU side, GPL-2.0-or-later). Single responsibility, public interface, dependencies:

| Module | Patch | Single responsibility | Public interface | Depends on |
|---|---|---|---|---|
| `wm1-cpu` | 0004 (type) + 0005 (`wm1_cpu_pre_realize`: per-core MIDR, HF-08 variant) | The CPU **identity**: type `watari-m1-arm-cpu` with ID registers, MPIDR, MIDR, no EL3, `ICH_VTR_EL2` override, E2H stuck at 1 | QOM type name for `-cpu watari-m1`; properties `mp-affinity`, `midr` (set by the machine) | QEMU `target/arm` |
| `wm1-sysregs` | 0005 | The **state and encodings** of the Apple IMPLEMENTATION DEFINED registers (VM_TMR_FIQ_ENA, IPI_SR, IPI_RR_GLOBAL, PMCR0/1, PMC0, UPMCR0, UPMSR, HACR_EL2 state) with a ledger id on each; UNDEF for everything else in the Apple op space | `wm1_sysregs_init(ARMCPU *, WM1State *)`; read/write callbacks that call hooks (function pointers) set by the owner of the behaviour | `wm1-cpu` types only |
| `wm1-var` | 0005 | The **variant table**: parse `wm1-var=HF-nn=name`, answer `wm1_var(id)`, print the `WM1-HYP` line once | `int wm1_var(const char *id)`, `void wm1_hyp(const char *id)` | none |
| `wm1-fiq-hub` | 0006 (timers), 0009 (IPI), 0010 (PMU lines) | **Aggregates sources into the per-core FIQ pin**: timer outputs with their gates, fast IPI pending, PMU IACT, maintenance interrupt | `wm1_fiq_attach_cpu()`, input GPIOs per source and core, `wm1_fiq_gate_changed()`, `wm1_ipi_send()` | `wm1-sysregs`, `wm1-var` |
| `wm1-pmu` | 0010 | The **PMU behaviour**: HACR_EL2 bit 56 routing of PMUv3 accesses (accessfn), PMC0 counter, PMCR0/PMCR1 semantics | registered through `wm1_pmu_install(ARMCPU *)` | `wm1-sysregs`, `wm1-fiq-hub`, `wm1-var` |
| `watari-aic` | 0001 (existing), 0007 (window) | The AICv1 register model, one IRQ out per core | existing sysbus device; property `window` (0xc000) | `wm1-var` |
| `wm1-uart` | 0008 | Samsung/Apple S5L UART TX/RX registers, character backend | sysbus device, `chardev` property, IRQ out | none |
| `wm1-wdt` | 0008 | Watchdog registers; the reset trigger calls `qemu_system_reset_request()` | sysbus device | none |
| `wm1-dart` | 0011 | A 16-stream DART as an IOMMUMemoryRegion, with TCR, lock bit, bypass variants, translate mode, error status | QOM type `watari-dart`, `iommu` region link for the xHCI | `wm1-var`, QEMU IOMMU API |
| `wm1-machine` | 0007 (+0011 xHCI glue) | **Composition only**: the option `m1-like`, address table, parked-core start, wiring timer/PMU/maintenance outputs to the hub instead of GIC PPIs, `ram-base`, dtb | machine option `m1-like=on[,m1-soc=t8103]` | all of the above |

Bench side (MIT, `tools/m1bench/` and `el2/guest`; deliberately **outside** `tools/qemu-watari/`, which is all GPL):

| Module | Single responsibility | Public interface | Depends on |
|---|---|---|---|
| `b-facts` | Check that ledger ids, patch citations and licence tags are consistent | `check_facts.py`, `check_licence.py` (exit code, messages) | ledger file, patches (read only) |
| `b-run` | Build one QEMU command line from a **scenario** (part, cpuif, cores, variants) and run it under a timeout, one QEMU at a time | `run-m1like.sh <scenario> [var...]` ; env `QEMU`, `WATARI_DATA` | QEMU binary, DTS, layer and guest images |
| `b-conform` | Test the **model alone**: a bare EL2 payload printing golden vectors | `el2/guest/bench/conform.bin`, lines `WM1-CONF <HF-id> <value> ...` | the model only |
| `b-guest` | Checks B1-B12 as part of the EL1 test guest, printed like G-checks | lines `Watari EL1: ... Bn PASS|FAIL|SKIP <key>` | the layer's guest ABI (existing) |
| `b-report` | Turn logs into the PASS/FAIL table, variant matrix, `WM1-HYP` counts, sensitivity, ranked questions | `report.py --logs DIR --facts FILE` ; Markdown on stdout | logs, ledger |

Requirement traceability (every FR/NFR to modules):

| Requirement | Modules |
|---|---|
| FR-1 | wm1-machine, b-run (DTS), layer unchanged |
| FR-2 | wm1-cpu, wm1-sysregs, b-conform |
| FR-3 | wm1-fiq-hub, wm1-sysregs, wm1-machine, b-guest (B3) |
| FR-4 | watari-aic, wm1-uart, wm1-wdt, wm1-machine |
| FR-5 | wm1-cpu |
| FR-6 | wm1-fiq-hub, wm1-sysregs, wm1-machine |
| FR-7 | wm1-pmu, wm1-sysregs, wm1-fiq-hub |
| FR-8 | wm1-fiq-hub, wm1-machine |
| FR-9 | wm1-dart, wm1-machine, b-guest (B10-B12) |
| FR-10 | b-facts, wm1-var |
| FR-11 | wm1-var, b-run |
| FR-12 | b-conform, b-report |
| FR-13 | b-report |
| FR-14 | b-run (regression scenarios), wm1-machine (default off) |
| NFR-1 | all wm1-*, b-facts |
| NFR-2 | b-run, build.sh |
| NFR-3 | section 6 contracts, b-facts (licence check) |
| NFR-4 | section 8 |
| NFR-5 | b-run (one QEMU lock), build window rule |
| NFR-6 | b-facts (check_licence) |
| NFR-7 | b-run, build.sh (no network use) |
| NFR-8 | b-report, wm1-var |
| NFR-9 | wm1-var (trace), every model module |

## 5. Data flow (the three paths of the three parts)
### 5.1 Part 1: a guest timer as FIQ
```mermaid
sequenceDiagram
    participant G as EL1 guest
    participant T as QEMU generic timer (CNTV, per core)
    participant H as wm1-fiq-hub
    participant C as CPU FIQ pin
    participant L as Layer plat_m1 (EL2)
    participant V as Layer vGIC
    G->>T: arms CNTV (by the layer's vtimer path)
    T->>H: output line, level 1 (ISTATUS and ENABLE, not IMASK)
    H->>H: gate V from VM_TMR_FIQ_ENA (HF-16/17), WM1-HYP if variant
    H->>C: FIQ asserted (routes to EL2 as HCR_EL2.FMO is set by the layer)
    C->>L: FIQ vector
    L->>H: mrs CNTV_CTL_EL02, IPI_SR, PMCR0 ... (source polling, HF-15)
    L->>L: mask the source, inject vINTID 27
    L->>V: list register, guest sees IRQ
```
**The GIC's own FIQ output.** In `virt` the GICv3 drives each CPU's IRQ, FIQ, VIRQ, VFIQ, NMI and VINMI pins (`gic_connect_ppis`, `hw/arm/virt.c:1344-1424`: output i = IRQ, i+smp = FIQ, i+2smp = VIRQ, i+3smp = VFIQ, i+4smp / i+5smp = NMI / VINMI; CPU inputs `ARM_CPU_IRQ/FIQ/VIRQ/VFIQ/NMI/VINMI`, `target/arm/cpu-qom.h:35-39`) [verified: SOURCE-READ.md]. If left connected, the GIC's FIQ would drive the same pin as the hub (two writers of one input). Decision: the GIC FIQ output goes to a hub input `WM1_SRC_GIC_FIQ` and the pin is the OR of all sources (the same OR pattern that patch 0002 uses for IRQ with `TYPE_OR_IRQ`); VIRQ and VFIQ stay wired to the CPU untouched, being the virtual interrupts the layer injects. The alternative, disconnecting the GIC FIQ, is rejected: it would silently hide a physical group-0 interrupt that a layer bug might enable.

In `m1-like` the timer outputs are **not** connected to the GIC (the GIC device stays only for its `ICC_*`/`ICH_*` CPU interface, as in patch 0002);
the hub counts timer FIQs, and the timer outputs are simply not connected to the GIC, so the GIC-side counter `gic_ppi_timer=0` is **zero by construction**; the proof that only the FIQ path was used is the layer's own `M1 FIQs` statistic (B3). A QEMU trace event for PPI assertion was not found in the source read [unverified]; the model does not depend on it.

### 5.2 Part 2: a fast IPI and a PMU access
`msr IPI_RR_GLOBAL_EL1, x` on core A: `wm1-sysregs` write callback -> `wm1_ipi_send(target)` in the hub -> target's `IPI_SR` bit 0 set -> FIQ asserted on core B (BQL held, `qemu_set_irq`). The layer polls `IPI_SR`, writes 1 to clear, the hub drops the line.
`mrs x, PMCCNTR_EL0` at EL1: QEMU's `accessfn` of the PMUv3 register (replaced by `wm1-pmu`): bit 56 of the core's `HACR_EL2` clear -> UNDEF at EL1 (HF-05); set -> trap to EL2 with the syndrome of the selected variant (HF-27); the layer's catch path emulates it from PMC0.

### 5.3 Part 3: DMA through the DART
xHCI (sysbus) DMA address -> `dma` region = `wm1-dart` IOMMUMemoryRegion -> `translate()`: stream TCR says bypass (variant `full36`/`trunc32`/`fault`) or translate (walk the guest's tables in guest RAM) -> RAM. Error: DART error status register set, AIC IRQ 781 asserted (HF-35), transaction aborted.

## 6. Boundaries and contracts between modules
| Boundary | Contract |
|---|---|
| layer <-> QEMU | Only what the M1 offers: registers, MMIO, FDT. No QEMU-specific hypercall. Log lines on the S5L UART. The layer is **not modified** for the bench; if a bench needs layer help (e.g. a debug argument), it goes through existing boot arguments `wel2.*`. |
| guest checks <-> QEMU | Lines `Watari EL1:` on the UART; no private device and no debug page (DESIGN-IN-THE-SMALL 2.4). Model counters (timer FIQs, GIC PPI assertions, IPIs, traps) are printed by QEMU at exit as one `WM1-TRACE counters` line and judged by `b-report`/`b-run`, not by the guest. |
| model <-> ledger | Every registered Apple register, every device register and every behavioural branch cites `WM1_FACT("HF-nn")`; undefined = build-time check fails (`check_facts.py`). |
| model <-> layer sources | Forbidden direction in both ways (ADR independence rule 2, ADR licence). |
| harness <-> QEMU | Command line + serial logs + exit code. One QEMU at a time: `run-m1like.sh` takes a lock file in `$WATARI_DATA/run/`. |

## 7. What is deliberately NOT modelled
Apple PMGR, PCIe, ANS, DCP/display, SEP, GPU, USB PHY, real timers' drift. The physical GICv3 distributor and redistributor exist in the QEMU machine
(needed for the CPU interface) but are not described in the FDT and are not mapped for the guest; a layer that touched them on the M1-like machine would fault
(good: on the M1 they do not exist) [hypothesis: the layer's stage-1 map for the M1 does not include the GIC addresses; `plat_m1` has `has_phys_gic = false`, `plat.h`].

## 8. Extension points (explicit)
| Point | How to add a case | Existing module changed? |
|---|---|---|
| New Apple system register | add a row in the ledger, one entry in the `wm1-sysregs` table (encoding, reset value, hooks) | no (table data) |
| New FIQ source | add a value to `enum WM1FiqSrc`, connect one GPIO in `wm1-machine` | hub: one enum value + one case in `recompute()` |
| New variant of a row | add the name in the ledger "Variants" column and one `case` in the consumer | only the consumer of that row |
| New SoC (t6000, t8112) | new DTS, new address table row in `wm1-machine` (`m1-soc=`), new `HW` rows; register encodings differ per SoC are rows | machine table only |
| New device behind the DART | instantiate it in `wm1-machine` with `dma` = the DART region | no |
| New bench check | a function `bn_xxx()` in `el2/guest` (list in the guest summary) and one scenario line in `variants.conf` | no |
| New report column | `report.py` section | no |

## 9. Constraints
8 GB host: one QEMU; a full QEMU build (`ninja -j3`, about 25 min [verified: `re/qemu-aic-bench.md`]) must not overlap another QEMU or the Windows VM;
incremental builds after a one-file change are short [hypothesis: ninja incremental, not measured on this tree].
Determinism: timing-sensitive scenarios use `-icount shift=0,sleep=off` with `-smp 1` [verified: icount disables MTTCG, `accel/tcg/tcg-all.c:127`; `run-m1like.sh` adds `thread=single` as well]; multi-core scenarios (B5, B6) judge counts and ordering invariants, not timing.

## 10. Amendments after the source read and the part-1 implementation (2026-11-28)
1. **Where the model lives.** The wm1 sources are `hw/arm/watari_m1_{var,sysregs,hub,uart,wdt}.c` and `include/hw/arm/watari_m1.h` (all of `arm_common_ss`, like `virt.c`, so that they can use `target/arm` headers); the machine glue is inside `virt.c` (patch 0007), the CPU type inside `target/arm/tcg/cpu64.c` (0004). The `hw/intc/watari_aic.c` of 0001 gets two properties, `window` (0xc000) and `info-hi` (0xa), in 0007. Three one-line hooks in shared code carry a flag `ARMCPU.wm1_ids`: `cpu.c` keeps `ID_AA64DFR0.PMUVer = 0xF`, `helper.c` does not set `ID_AA64PFR0.GIC` (HF-03, HF-04), `arm_gicv3_cpuif.c` returns `ICH_VTR_EL2 = 0x90580007` (HF-07, SEIS = 1). No `cpu.h` change other than that bool (R4).
2. **PSCI is disabled** on `m1-like` (HF-11); see TASKS 2.1. `virt_get_valid_cpu_types()` lists `watari-m1`; the PL011 UART0 is not created (the S5L UART takes the first `-serial`).
3. **Timers are four sources, not six.** The "EL0" timers of HF-15 are the E2H view of the EL2 timers (`CNTHV`, `CNTHP`): one QEMU timer each. The hub's enum keeps the part-2 sources (`IPI`, `PMU`, `UPMU`, `MAINT`) so that the layout does not change later; `WM1_SRC_CNTV_EL0/CNTP_EL0` of the first draft are dropped.
4. **The GIC FIQ is a hub source** (as decided in 5.1) and the hub is the only writer of the CPU FIQ pin; GIC VIRQ/VFIQ/NMI stay wired to the CPU untouched.
5. **Counters** are printed at exit by an `atexit` handler on stderr (`WM1-TRACE counters timer_fiq0=.. timer_fiq=.. gic_ppi_timer=0`); `WM1-HYP` lines also go to stderr. No QEMU exit notifier is used.
6. **Known bench differences** (to print in the report, none is a model of the M1): the unlisted ID registers are those of `max` [hypothesis: irrelevant to the layer]; `CNTFRQ_EL0` reads 24 MHz but QEMU's timer period is the integer 41 ns, so virtual time runs 1.6 % fast (`gt_cntfrq_period_ns`, `target/arm/cpu.c:1450`); `HCR_EL2` probably reads 0 at reset, so E2H becomes 1 only on the first write [hypothesis: the model does not set the reset value; the conformance payload writes before it reads]; without EL3 `HCR_EL2.TSC` is RES0.
7. **Review fixes (2026-11-29).** CNTFRQ is set in `wm1_cpu_pre_realize` (the property default would overwrite an initfn value); `prop_lpa2` is cleared so that HF-03's MMFR0 survives; `mdcr_el2_write` masks TPM/TPMCR for `wm1_ids` (HF-06 is enforced, no longer a hypothesis); the layer's arm64 Image is still passed with `-kernel`, but the machine installs no-op `write_secondary_boot`/`secondary_cpu_reset_hook` so boot.c cannot write its smpboot stub at address 0 or set the secondaries' PC (the bench loader sets it); `HCR_EL2` at reset is not claimed (the ledger value is a hand-over value); `park.S` loads its slot before `wfe`; `wm1-trace` gates the event lines (the exit counters are always printed).
