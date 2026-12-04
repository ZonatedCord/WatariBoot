<!-- SPDX-License-Identifier: MIT -->
# SOURCE-READ: QEMU 11.1.2 facts for the M1-like bench, part 1 (task P1-1)

- Project: Watari Boot, subsystem "m1-like-bench" · Date: 2026-11-28 · Status: done, verified independently (Opus) · Part 2 and 3 reads (P2-0, P3-0) are separate tasks
- Paths are under `src/qemu-11.1.2` (the pristine tarball). Read only; nothing was built. Linked: [ARCHITECTURE](ARCHITECTURE.md) section 10 · [TASKS](TASKS.md) · [RISKS](RISKS.md) Q-B5, Q-B6.
- Items marked **[unverified]** were not found in the source.

## 1. CPU interrupt pins and how `virt` wires them
| Fact | Where |
|---|---|
| CPU gpio inputs: `ARM_CPU_IRQ`, `ARM_CPU_FIQ`, `ARM_CPU_VIRQ`, `ARM_CPU_VFIQ`, `ARM_CPU_NMI`, `ARM_CPU_VINMI` | `target/arm/cpu-qom.h:35-39` |
| `gic_connect_ppis`: GIC output `i` -> IRQ (an OR gate with the AIC when `aic=on`, patch 0002), `i+smp` -> `ARM_CPU_FIQ` (about line 1415), `i+2smp` -> VIRQ, `i+3smp` -> VFIQ, `i+4smp` / `i+5smp` -> NMI / VINMI | `hw/arm/virt.c:1344-1424` |
| Timer gpio outputs 0..6 (PHYS, VIRT, HYP, SEC, HYPVIRT, S_EL2_PHYS, S_EL2_VIRT) are wired to GIC PPIs | `hw/arm/virt.c:1370-1384` |
| Named outputs `gicv3-maintenance-interrupt` and `pmu-interrupt` (exist for every CPU, also without PMU) | `hw/arm/virt.c:1388-1391`, `:1398`; `target/arm/cpu.c:1272-1275` |
| Consequence: the FIQ hub takes the GIC FIQ as one source and drives `ARM_CPU_FIQ`; the timers are redirected from the GIC PPIs to the hub | design decision, ARCHITECTURE 5.1 |
| `virt` allows only the CPU types of `virt_get_valid_cpu_types()`: `watari-m1` has to be added | `hw/arm/virt.c` (`virt_get_valid_cpu_types`) |
| There is no `define_one_arm_cp_reg_with_opaque` in 11.1.2: callbacks get `CPUARMState *`, `cpu_index` is the key | `target/arm/cpregs.h:1056-1062` |
| ID registers are read at run time from `isar` for `ID_AA64PFR0` (GIC bit added when a GICv3 is attached); `ID_AA64DFR0.PMUVer` is zeroed at realize when the PMU feature is off | `target/arm/helper.c:5216-5224`; `target/arm/cpu.c:2210-2216` |

## 2. `-dtb` and `virt` (R11, Q-B6)
`arm_load_dtb` (`hw/arm/boot.c:480-640`): QEMU always nops `/memory*` nodes and adds `/memory@<loader_start>` sized `-m`; creates `/chosen`; sets `bootargs` only with a kernel command line (`-append`), and initrd properties; rebuilds `/psci` only when the conduit is not `DISABLED` (`boot.c:376-381`); never touches `cpu@n` or `cpu-release-addr`. `info->dtb_filename = ms->dtb` (`boot.c:1207`); `virt` hands over its own tree only when no file is given. When the user passes `-dtb`, `virt_machine_done` skips adding platform-bus nodes. Only a dump of the FDT proves what the layer receives (the machine prints `WM1-TRACE dtb file=.. start=..`).

## 3. PSCI conduit, secondaries and `-device loader`
The `m1-like` machine sets `psci_conduit = QEMU_PSCI_CONDUIT_DISABLED` (patch at `virt.c`, after the conduit choice near line 3055 and before line 3353 copies it into `bootinfo`), as on the real M1 (no EL3). Verified effects: no `/psci` (`boot.c:376-381`); secondaries are not start-powered-off, all CPUs run at reset (`boot.c:1256-1264`, `cpu.c:354`, `cpu-common.c:113`); `-device loader,cpu-num=N,addr=PC` then sets that CPU's PC, and its reset runs after `do_cpu_reset` (`generic-loader.c:61-70,137`; `boot.c:1190-1194`); a Linux `-kernel` must not be used, QEMU would install its own secondary stub (`boot.c:1270-1281`). `virt` writes no `enable-method` (`virt.c:720-723`), so the DTB must carry `enable-method = "spin-table"` and `cpu-release-addr` (done by `dtb-fixup.sh`). `HCR_EL2.TSC` becomes RES0 without EL3 (`helper.c:3729`). The FADT `arm_boot_arch` is unset (`virt-acpi-build.c:1135`).

## 4. WFE, WFI, SEV under TCG (settles the caveat of TASKS 2.1)
WFE/SEV are real in TCG system mode: `target/arm/tcg/op_helper.c:475-640`, `target/arm/cpu.c:160`. A parked core sleeps in `wfe` and `sev` wakes it. One condition: WFE returns early when `exclusive_addr != -1`.

## 5. Architecture registers the model needs
| Fact | Where |
|---|---|
| `HCR_EL2.E2H` is forced to 1 when `ID_AA64MMFR4.E2H0` is negative (not implemented) | `target/arm/helper.c:3792-3794`; `cpu-features.h:1474-1477` |
| `ICH_VTR_EL2` never reports SEIS (nor A3V = 0, IDbits = 0) -> patch needed | `hw/intc/arm_gicv3_cpuif.c:2869-2884` |
| `HACR_EL2` is `ARM_CP_CONST` 0 -> to be replaced in part 2 | `target/arm/helper.c:4143-4145` |
| `midr` is a CPU property (`DEFINE_PROP_UINT64("midr")`), `mp-affinity` too; the ID_AA64* registers only come from the CPU type's init (`SET_IDREG`) | `target/arm/cpu.c:2489-2491` |
| `cntfrq` is a CPU property; the timer period is `NANOSECONDS_PER_SECOND / hz` (integer) | `target/arm/cpu.c:1306, 1430-1451, 1906-1927` |
| A system register that no definition covers UNDEFs with EC 0x00 (EC 0x18 for the ID space); EC 0x3F needs a custom raise path, not planned (RISKS R6) | `target/arm/tcg/translate-a64.c` (`handle_sys`) |

## 6. Other
- Sysbus xHCI has a `dma` MemoryRegion link (`hw/usb/hcd-xhci-sysbus.c:47-67`): part 3 can put an IOMMU in front. **Confirmed in P3-0 (section 7).**
- `-icount` disables MTTCG (`accel/tcg/tcg-all.c:127`): icount runs are single-threaded.
- A QEMU trace event for GIC PPI assertion: **[unverified]**, not needed (the model keeps its own counters).

## 7. Part 3 (P3-0), read 2026-11-29 from the 11.1.2 tarball and the patched tree (read only, nothing built, nothing downloaded)
| Fact | Where |
|---|---|
| The sysbus xHCI (`sysbus-xhci`, `TYPE_XHCI_SYSBUS`) has a link property `dma` to a `MemoryRegion`; at realize, if it is set, the controller's DMA address space is `address_space_init(as, dma_mr)`, otherwise `address_space_memory` | `hw/usb/hcd-xhci-sysbus.c` (`xhci_sysbus_instance_init`, `xhci_sysbus_realize`) |
| The register block is one `MemoryRegion` `xhci->mem` of `XHCI_LEN_REGS` = 0x4000 bytes, returned by `sysbus_mmio_get_region(dev, 0)`; capabilities at 0, operational at 0x40 (`LEN_CAP`), runtime at 0x1000, doorbells at 0x2000; USBCMD at 0x40, USBSTS at 0x44 | `hw/usb/hcd-xhci.c:47-63`, `3437-3450` |
| `HCCPARAMS1.AC64` is hard-wired: bit 0 is set unless `sizeof(dma_addr_t) == 4` (no property) -> the patch adds `wm1-ac64`, default true (stock behaviour) | `hw/usb/hcd-xhci.c:2766-2771` |
| The sysbus device aliases all properties of the inner `xhci-core` (`qdev_alias_all_properties`), so a property added to `xhci_properties` is also on `sysbus-xhci`; `intrs` and `slots` are its own | `hw/usb/hcd-xhci-sysbus.c` |
| A 64-bit controller register is written as two 32-bit accesses and the model acts on the HIGH word (CRCR, ERSTBA, ERDP): software writes the low word first | `hw/usb/hcd-xhci.c` (`xhci_oper_write`, `xhci_runtime_write`); the probe does so |
| The IOMMU API: `memory_region_init_iommu(mr, size, TYPE_..., owner, name, region_size)` with a subclass of `TYPE_IOMMU_MEMORY_REGION` whose class has `translate(iommu, addr, flag, iommu_idx)` returning an `IOMMUTLBEntry` (`target_as`, `iova`, `translated_addr`, `addr_mask`, `perm`); `perm = IOMMU_NONE` makes the access fail (the DMA helper returns an error, the controller sees no data). A region with no notifiers is translated on every access: no invalidation is needed | `include/system/memory.h:139-146,428-429,1324-1329`; pattern `hw/misc/tz-mpc.c` |
| `ARM_VIRT` does not select `USB_XHCI_SYSBUS` (only `sbsa-ref` does): the patch adds the `select` | `hw/arm/Kconfig` |

Public DART documents: the Asahi `hw/soc/dart.md` page is not reachable (`re/usb-route.md` section 9), so **HF-34 stays ASM**: the model's table format is the simplified one documented in the ledger row, not Apple's. What public sources do give (16 streams, 4 TTBRs, bit 31 valid, address >> 12, error codes NO_TTBR/NO_PMD/NO_PTE, three levels) is used and cited in HF-43. No Linux or Asahi source was copied.
