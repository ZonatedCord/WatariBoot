<!-- SPDX-License-Identifier: MIT -->
# USB route for Windows on the M1 (j293): what the public sources say, route options, recommendation

Date 2026-11-29. Public-docs research only: no downloads, nothing installed, no hardware, no Microsoft binaries. Linux/Asahi/U-Boot/m1n1/NTASP sources were read for **facts and approach only** (GPL or unlicensed code is not copied). Every claim is **[verified: source]** or **[hypothesis]**.

This note **extends** `re/m3b-usb-display-windows.md` (M3b T15, 2026-11-13), which already holds the hand-over state, the Apple DWC3/ATC/tipd sequence and the first DART discussion. Read that first; here only what is new, plus the route decision. Marco has **not** approved USB bring-up nor DMA by bypass (`docs/sessions/2026-11-24-marco-02.md`); nothing here approves it.

**Revision 2026-11-29 (independent verifier).** This version applies corrections from a verifier who read the **raw** sources (asahi-linux `apple-dart.c`, `t8103.dtsi`, `t8103-pmgr.dtsi`; NTASP-mu; https://nt-for-asi.github.io/feature-support/m1/). NTASP statements confirmed from raw text are tagged **[verified: NTASP-mu raw file]** below; the earlier "WebFetch summary" caveat no longer applies to them.

Source tags:
- **R:** a file of this repo.
- **asahi-linux** = `github.com/AsahiLinux/linux`, branch `asahi` (moving; read 2026-11-29 through `gh api` raw reads and WebFetch).
- **NTASP-mu** = `github.com/NT-for-ASi/apple_silicon_platforms_mu` (main, 2026-11-29). First pass read through WebFetch (model-written summaries); the verifier then re-read the raw files (`AppleDartIoMmuDxe`, `AppleUsbTypeCBringupDxe` and its header). Only facts and identifiers are used here, no code is copied.
- **feature-support** = https://nt-for-asi.github.io/feature-support/m1/ (NTASP's own status page, read raw by the verifier).
- **dtsi** = asahi-linux `arch/arm64/boot/dts/apple/t8103.dtsi` (read raw, 2016 lines).

## 0. Result in brief

| # | Question | Answer | Confidence |
|---|---|---|---|
| 1 | What is needed for xHCI on a Type-C port | PMGR domains (already on after m1n1), ATC PHY in the USB2-only "dummy" state (already set by m1n1; NTASP's "works" is conditional on m1n1_windows' prior setup, section 1.5), DWC3 core in host mode (needs a driver, about 200 lines in NTASP), DART in bypass (a check and at most a few writes), tipd only for orientation/role/hot-plug (probably not needed with a device plugged before boot) | medium |
| 2 | DART | t8103: 16 streams, 32-bit input, 36-bit output, 4 TTBR per stream, 16 KB pages, bypass supported (PARAMS2 bit 0). Two streams (two DARTs) per controller. **Open: does bypass pass the full 36-bit address** | high for the registers, open for bypass width |
| 3 | Windows | Inbox USBXHCI binds by `_CID PNP0D10` in principle; no project is known to run it on M1. IORT/`_DMA` for ACPI platform devices on Windows ARM64: no Microsoft page found | low |
| 4 | Route | (a) bypass first, measured read-only before; fallback is a layer-built DART with RAM shown below 4 GB | [hypothesis] |
| 5 | Bench | The DART model of `docs/adr/draft-m1-bench-dart-model.md` is right; add the extra checks of section 7 | medium |

The strongest new fact (section 3.3): **there is no RAM below 4 GB on the M1** (RAM starts at 0x8_0000_0000), so any firmware that ran USB DMA through a 32-bit-input DART in bypass already sent addresses above 4 GB. NTASP reports exactly that setup working for input and partial storage in UEFI. That is weak indirect evidence that bypass passes the full address [hypothesis, medium-low; caveats in section 3.3].

## 1. What a working xHCI on a Type-C port needs (t8103, j293)

### 1.1 The chain, with who does what

Controller 0 (usb-drd0, "ATC0") and controller 1 (usb-drd1, "ATC1"); j293 has two Type-C ports, one per ATC [verified: R:`re/m3b-usb-display-windows.md` 2.2 citing `t8103-j293.dts`].

| Layer | What it needs | Done by iBoot/m1n1 at hand-off? | Needs our driver? |
|---|---|---|---|
| PMGR | `ps_atc0_usb` (PMGR reg offset 0x98) which depends on `ps_atc0_usb_aon` (0x88, "always on, needs to stay on for dwc3 to work") and `ps_atc0_common`; ATC1: `ps_atc1_usb` at 0xa0 [verified: asahi-linux `t8103-pmgr.dtsi`] | **Yes**: m1n1 powers the `atc-phy<N>`, `dart-usb<N>`, `usb-drd<N>` domains and does not power them down [verified: R:`re/m3b-usb-display-windows.md` section 1]. NTASP's USB bring-up driver touches no PMGR; its comments say iBoot handles PHY reset and clocks [verified: NTASP-mu raw `AppleUsbTypeCBringupDxe.c`] | No. Check the power state before any read (section 6) |
| ATC PHY (USB2) | `usb2phy` block (0x3_82a9_0000) in host mode while powered off; pipehandler (0x3_82a8_4000) in DUMMY state | **Yes** for the DUMMY pipe (`MUX_CTRL=0x22`, `AON_GEN`, `NONSELECTED_OVERRIDE`) set by m1n1's `usb_init` [verified: R: same, 2.2]. The host-mode setting of the USB2 PHY is **not** shown to be done by m1n1, which ran DWC3 in device mode [verified: R: same, section 1] | Probably a handful of writes [hypothesis]. NTASP does none of it, uses only the DWC3's own PHY reset bits and reports "USB 2.0 speeds only" |
| ATC PHY (USB3) | Nine tunable groups copied from the ADT, lane orientation, power-up order, pipehandler switch to USB3 | No | Yes, large; not in mainline Linux. Out of scope (USB2 is enough for keyboard and stick) |
| tipd / CD3217 PD controller | I2C0 (`hpm0` 0x38, `hpm1` 0x3f) for orientation, role, VBUS | No; interrupts left masked [verified: R: same, 2.3] | Not for USB2 with a device plugged before boot [hypothesis]; NTASP's bring-up does not touch it either |
| DWC3 core | Soft reset; GCTL; PRTCAPDIR = host; frame length adjust; GSBUSCFG; SUSPHY early | Core is left in **device mode**, halted and soft-reset [verified: R: same, section 1] | Yes. NTASP: GSNPSID check, soft reset of core and PHY (100 ms delays), GCTL clean-up, host mode, FLADJ, GSBUSCFG, ~200 lines, based on U-Boot and an NXP driver [verified: NTASP-mu raw `AppleUsbTypeCBringupDxe.c`] |
| DWC3 Apple vendor block | +0xcd00..0xcdff: LFPS, BW_NGT, three timers | n/a | "Without these USB3 devices sometimes don't work" [verified: R: same, 2.1]; for USB2 [hypothesis: not needed]. NTASP writes none of them |
| DART | Both streams of the controller in bypass or translate | The stream m1n1 used is left in bypass if dart-usb is unlocked [hypothesis: from m1n1 source, R: same section 1]; the other stream untouched | A check and, at most, a few writes |
| xHCI | Standard registers in the first 0x8000 bytes of the window | n/a | Windows' USBXHCI, or EDK2 XhciDxe |

### 1.2 MMIO bases (all public, t8103)

| Block | Controller 0 | Controller 1 | Source |
|---|---|---|---|
| DWC3 core + xHCI | 0x3_8228_0000, len 0xcd00; Apple vendor block 0x3_8228_cd00, len 0x3200 | `usb@502280000` = 0x5_0228_0000 | dtsi `dwc3_0` / `dwc3_1` [verified] |
| DWC3 interrupt | AIC 777 | AIC 857 | [verified: dtsi `dwc3_0` and `dwc3_1`; R:`re/m3a-ehw0-measurements.md`] |
| DART stream 0 / 1 | 0x3_82f0_0000 / 0x3_82f8_0000, 0x4000 each; IRQ 781 (shared) | `iommu@502f00000` / `iommu@502f80000` (0x5_02f0_0000 / 0x5_02f8_0000); IRQ 861 | dtsi `dwc3_0_dart_0/1` and the `dwc3_1` DARTs [verified]; ATC1 also R:`re/m3b-usb-display-windows.md` 2.2 |
| ATC PHY core / lpdptx / axi2af / usb2phy / pipehandler | 0x3_8300_0000 (0x4c000) / 0x3_8305_0000 / 0x3_8000_0000 / 0x3_82a9_0000 / 0x3_82a8_4000 | 0x5_0300_0000, ... (the "twins" of R: same, 2.2) | dtsi `atcphy0` [verified] |

The DWC3 node has **no `dma-coherent`**; only the PCIe node carries it (dtsi line 1951) [verified]. NTASP's driver instead registers its xHCI with `NonDiscoverableDeviceDmaTypeCoherent`, next to its own comment that all DMA on Apple systems must be cache-coherent and that, if this does not work, non-coherent should be tried [verified: NTASP-mu raw `AppleUsbTypeCBringupDxe.c`; wording paraphrased]. **Both sides:** NTASP = coherent, hedged by its own "if this doesn't work, try non-coherent" comment; Linux `t8103.dtsi` = `dma-coherent` only in the PCIe node, so the DWC3 is non-coherent there. **The two statements disagree; neither is a measurement.** It matters for Windows (`_CCA`), see section 4.

### 1.3 What NTASP actually does for USB (the practical precedent)

- UEFI (Mu) driver family `AppleSiliconPkg/Drivers`: `AppleDartIoMmuDxe`, `AppleUsbTypeCBringupDxe`, `AppleUsbFunctionIoDxe` (a skeleton for device mode, attributed to the AppleWOA authors, almost all stubs), plus AIC, GPIO, NAND, PCI [verified: NTASP-mu directory listings].
- `AppleUsbTypeCBringupDxe`: host mode, USB2 only, DWC3 core soft reset, registers an EDK2 `NonDiscoverableDevice` xHCI per controller; the registration is triggered from an **EndOfDxe event**, and the DWC3 init runs **inline, as an argument expression of the `RegisterNonDiscoverableMmioDevice` call**, not in a later callback; skips controllers 0 and 2 ("controller 0 handles the DFU port"); register size hard-coded 0x100000 [verified: NTASP-mu, via WebFetch summary]. On a laptop with two controllers that leaves only controller 1 [hypothesis: reading of "0 and 2 skipped"; which ATC carries our proxy port on j293 is known from our own m1n1 setup].
- NTASP's own status table: j293 "USB-C partially working (input only and partial storage)", "Installer not working" [verified: R:`re/ntasp-analysis.md:69`; the j293 status is also on https://nt-for-asi.github.io/feature-support/m1/, read by the verifier]. Their Mu README: a UEFI boot from external USB-C works "not without hacks", the Windows loader creates the RAM disk and then **hangs at the bootloader-to-kernel handoff** [verified: R: same, line 42; README re-read 2026-11-29: same statement]. So their USB is a **UEFI-stage** result; **no Windows kernel has run on it**.
- NTASP's j293 DSDT has an XHC node whose `_HID` was flagged suspect (`PNP0D15` vs `PNP0D10`) [verified: R:`re/ntasp-quality-audit.md:22, 116`; the PNP-ID reading itself is [hypothesis] there, see R:`re/m3b-usb-display-windows.md` section 4 for the Microsoft text].

### 1.4 The other sources asked for

- `NT-for-ASi/m1n1_windows`: "m1n1, but adapted to run windows (aka with a GIC emulator)"; its README does not mention USB/xHCI/DART; the only match is a licence note that m1n1 embeds portions of the dwc3 Linux driver (BSD-or-GPLv2 dual) [verified: repo page, 2026-11-29]. Files under `src/` were **not** read, so a USB path inside it is not excluded.
- `amarioguy/AppleWOAProject`: deprecated, archived 2026-05-06, three files (`README.md`, `_config.yml`, `index.md`), points to NTASP; no USB content [verified: repo page].
- `Emefedez/asahi-windows-arm-vm`: Windows 11 ARM **in a QEMU/KVM VM on Asahi Linux**, USB passthrough through a udev rule; nothing on DART or xHCI at page level [verified: repo page]. Opposite architecture (Linux host); no use for us.
- `aurorasilicon.org`: a Linux distribution layer on Asahi; nothing on USB, DART or Windows [verified: page].
- `Snapintosh/Snapintosh`: macOS on a Snapdragon X2 laptop under an EL2 monitor; USB only as the link to a Mac host; DART appears once as a modelled device; no xHCI stack [verified: repo page]. No facts for us.
- Asahi docs `docs/hw/soc/`: only `usb-pd.md` and `usb-debug.md` seen in the (truncated) listing; a guessed `docs/hw/soc/dart.md` returned 404 [verified: fetch results]. The DART facts below therefore come from the Linux driver source, as in M3b.

### 1.5 Preconditions that NTASP's "works" hides, and port-level caveats

- **NTASP's result is conditional on m1n1_windows' prior setup** (PHY state, power domains) [hypothesis: inferred from NTASP's driver touching no PMGR/PHY and relying on iBoot/m1n1 state, section 1.1]. Our chain (iBoot, m1n1 or the layer, EDK2) must **reproduce that state** or do the work itself; "bypass + DWC3 init" alone is not shown sufficient.
- **VBUS and the PD controller (tipd).** A device plugged before boot works only if iBoot or the PD controller already set the port role and VBUS. A port that was a sink or unpowered at hand-off may **never deliver VBUS**, and nothing in this route would fix it without driving tipd over I2C [hypothesis]. No hot-plug and no cable-orientation handling without tipd.
- **ATC USB2 PHY.** NTASP skips the ATC USB2 PHY setup and so relies on whatever state iBoot left [verified: NTASP-mu raw `AppleUsbTypeCBringupDxe.c`: no PHY writes beyond the DWC3's own PHY reset bits]. Our own state at hand-off is to be read (M6, section 6.1).

## 2. DART: registers, page size, bypass, errata

### 2.1 t8103 (family T8020) facts

[verified: asahi-linux `drivers/iommu/apple-dart.c`, read 2026-11-29 via WebFetch, unless noted]
- Hardware description `apple_dart_hw_t8103`: output address size (OAS) 36 bit (`.oas = 36`), 16 streams, **4 TTBRs per stream**, `tcr_bypass = BYPASS_DAPF | BYPASS_DART`. The **32-bit input address size (IAS) is not in that struct**: it is set at probe for the `DART_T8020` / `DART_T6000` types (`dart->ias = 32`) [verified: apple-dart.c, raw read by the verifier]. The variant `apple_dart_hw_t8103_usb4` (Thunderbolt DART) has 64 streams and **`tcr_bypass = 0`** (no bypass); it is selected by the compatible **`apple,t8103-usb4-dart`** (apple-dart.c around line 1765) [verified: apple-dart.c raw]. The dwc3 DARTs use the plain `apple,t8103-dart`, hence the bypass variant [verified: dtsi].
- Page size: `PARAMS1[27:24]` ("page shift"); `PARAMS2[0]` = bypass supported. Linux reads both at probe. An LKML cover letter says this IOMMU has a 16 KB page [hypothesis for "hard-wired": LKML only, via search snippet, https://lore.kernel.org/all/YOxJRw9H08pwnRgc@maud/T/; Linux itself reads the value from PARAMS1 at runtime, so the page size must be **measured**, not assumed]. U-Boot hard-codes 16 KB too [verified: R:`re/m3b-usb-display-windows.md` section 3].
- Register map (offsets in the DART window): `PARAMS1` 0x00, `PARAMS2` 0x04, `STREAM_COMMAND` 0x20 (BUSY bit 2, INVALIDATE bit 20), `STREAM_SELECT` 0x34, `ERROR` 0x40 (flag bit 31, stream bits 27:24, code bits 11:0: NO_TTBR bit 0, NO_PMD bit 1, NO_PTE bit 2, WRITE_FAULT bit 3, READ_FAULT bit 4), `ERROR_ADDR_LO/HI` 0x50 / 0x54, `CONFIG` 0x60 (**LOCK = bit 15**), `STREAMS_ENABLE` 0xfc, `TCR(sid)` 0x100 + 4*sid (translate enable bit 7, BYPASS_DART bit 8, BYPASS_DAPF bit 12, remap enable bit 24), `TTBR(sid, i)` 0x200 + sid*16 + i*4 (bit 31 = valid, value = physical address >> 12). The USB4 variant moves TTBR to 0x400.
- The page-table format is a **non-standard PTE** ("not fully compatible with io-pgtable-arm"; the top 24 bits are used for sub-page protection) and the DART "always requires three levels with the first level stored in four MMIO registers" [verified: LKML snippets, https://lore.kernel.org/all/20220916094152.87137-3-j@jannau.net/ and the "Move Apple DART support to its own file" thread]. The exact PTE bit layout was not read; it is HF-34 / task P3-0 of the bench (R:`docs/design/m1-like-bench/TASKS.md`).
- **Bypass is only the per-stream TCR bits.** There is no bypass-address register and no offset; the Linux source carries no comment that bypass is limited to 32 bits and none that it passes 36 [verified: apple-dart.c read; absence of evidence]. `attach_dev_identity` fails if bypass is unsupported **or the DART is locked**.
- Default domain: identity when the DART page is larger than the CPU page; DMA translation when bypass is unsupported or the DART is locked [verified: apple-dart.c `apple_dart_def_domain_type`].
- A device with several DARTs needs bypass on **every** one (Linux ANDs `supports_bypass` over its iommus) [verified: apple-dart.c `of_xlate`]. The dwc3 node has two iommus: `<&dwc3_0_dart_0 0>, <&dwc3_0_dart_1 1>` (stream 0 on the first DART, stream 1 on the second) [verified: dtsi].
- Locked DARTs "are set up by the bootloader"; Linux skips reset and cannot restore them [verified: apple-dart.c comments].
- Errata: none about bypass found in the source read. The SoC bus node carries `dma-ranges = <0 0 0 0 0xffffffff 0xffffc000>` with the comment **"Required to get >32-bit DMA via DARTs"** [verified: dtsi lines 474-475]. That comment concerns the translating path (32-bit IOVA, 36-bit output gives DMA above 4 GB); it says nothing about bypass.

### 2.2 What each project does with the DART

| Project | DART handling | Source |
|---|---|---|
| NTASP `AppleDartIoMmuDxe` (~390 lines) | **Bypass, no page tables.** For each `dart-usb<N>`: write TCR = 0 and TTBR = 0 on every stream, flush TLB, then if PARAMS2 reports bypass, write the bypass TCR value to every stream. **It never reads the CONFIG lock bit 15** (the bit is defined in its header and unused). DARTs 0, 1, 4, 5 skipped (DFU/UART proxy). The page-table code and the EDK2 `EDKII_IOMMU_PROTOCOL` registration are commented out, the header stating that bypass-capable DARTs intentionally do not register the protocol so UEFI assumes direct DMA. Notes that PCIe DARTs do not support bypass. A translation mode was never enabled; its commented DMA window is 32-bit | [verified: NTASP-mu raw `AppleDartIoMmuDxe` and its header] |

What this implies about locks: NTASP's result implies only "**not locked, or already in bypass**" on the state NTASP tested. It is **no evidence about locked DARTs**: a locked DART may ignore or fault those writes and their driver would not notice [hypothesis]. Our route must therefore measure CONFIG bit 15 itself (section 5(a), section 6.1).
| m1n1 | Bypass bits as the "disabled" state on shutdown; locks only dart-disp0 | [verified: R:`re/m3b-usb-display-windows.md` sections 1, 3] |
| Linux | Identity (bypass) default for 4 KB kernels on a 16 KB DART; real translation otherwise | [verified: apple-dart.c] |
| U-Boot | A `bypass` mode returning the address unchanged | [verified: R:`re/m3b-usb-display-windows.md` section 3] |
| AppleWOA, Snapintosh, m1n1_windows | Nothing readable on USB DART | section 1.4 |

No project found uses a real IOMMU driver for USB DMA in a Windows or UEFI setting. **Windows has no driver for the Apple DART** [hypothesis: nothing suggests otherwise]; a translating route can only be "the layer programs it, Windows sees plain DMA".

## 3. The decisive unknown: does bypass carry 36 bits?

### 3.1 The question
DART input is 32 bit; RAM, and so all guest DMA buffers, sit at 0x8_0000_0000 and above. Bypass could (i) pass the 36-bit address through, (ii) truncate it to 32 bits, (iii) fault. No source states it (R:`docs/design/m1-like-bench/HARDWARE-FACTS.md` HF-32 is an assumption).

### 3.2 What the Linux evidence says
Linux's identity default for 4 KB kernels on a 16 KB DART means such a kernel would run DMA at 0x8_xxxx_xxxx through bypass and would have been noticed if it truncated. Weak, because 4 KB Asahi kernels are rare and the common 16 KB kernel uses translation [hypothesis, as R:`re/m3b-usb-display-windows.md` section 3 already says].

### 3.3 New: NTASP and the empty low 4 GB
On the M1 **no RAM exists below 4 GB** (RAM base 0x8_0000_0000) [verified: R:`re/m3a-ehw0-measurements.md` memory map, a measurement in this repo; it is not from the DT and not from CLAUDE.md]. NTASP sets bypass and reports USB-C input and partial storage working in UEFI [verified: R:`re/ntasp-analysis.md:69`; bypass per section 2.2]. The inference "bypass passes the full address" stays **[hypothesis, medium-low]**, for these reasons:
1. **No evidence that NTASP's DMA buffers were above 4 GB.** That depends on where EDK2 allocated them and on `HCCPARAMS1.AC64`.
2. **The 36-bit output width matters only if the DWC3's AXI master drives more than 32 address bits.** The bus address width is in `GHWPARAMS0`; it is added to the read-only measurements (section 6.1, M5). If the master is 32-bit, no DART setting can carry a 0x8_xxxx_xxxx buffer.
3. **"Input only and partial storage" is itself consistent with a DMA-width or coherency problem**, so the status can as well be read against full-address DMA working.
4. The status table is NTASP's own claim; we have not run their firmware. Their DART driver was also not shown to be the only thing touching the DART (m1n1 leaves the used stream in bypass anyway, the same end state).
Corollary [hypothesis]: the xHCI must advertise `HCCPARAMS1.AC64 = 1`, or EDK2 could not have allocated usable buffers. DWC3 normally does; **to be read** (section 6).

### 3.4 What it means for isolation
The DART is a DMA path and is **not** subject to the CPU's stage 2 (R: same, section 3). **Bypass gives the controller DMA access to all RAM, including the layer's own memory**: once the guest drives the controller, it can write any RAM including the layer's carve-out. The project treats the layer as not a security boundary against the guest [hypothesis stated there]; the ADR that picks the route must record it.

## 4. Windows side

1. **Binding.** Microsoft: on SoC platforms the USB host controller can be enumerated by ACPI with a vendor `_HID`, `_CID PNP0D10` for xHCI, and `_CRS`; Windows includes inbox drivers for EHCI/XHCI-compliant controllers; vendors with non-compliant hardware write a UCX-based driver [verified: https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/other-acpi-namespace-objects ("USB host controllers and devices") and https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/developing-windows-drivers-for-usb-host-controllers, both as quoted in R:`re/m3b-usb-display-windows.md` sections 2.4 and 4]. So no vendor driver is needed **if** the DWC3 xHCI is spec compliant [hypothesis, to be proven on hardware].
2. **Does any project run inbox xHCI on M1?** None found. NTASP's Windows loader hangs before the kernel (section 1.3); AppleWOA is archived with no USB notes; the Asahi-hosted VM project is a KVM guest. **No evidence about dwc3 quirks under USBXHCI.** [verified-negative for the sources read]
3. **64-bit addressing.** Microsoft's "USB xHCI Register Test" expects 64-bit addressing support as in the xHCI spec [verified: https://technet.microsoft.com/en-us/jj123677(v=vs.85), search snippet only]. NetBSD's ACPI glue picks 64- or 32-bit DMA tags from `HCCPARAMS1.AC64` [verified: https://nxr.netbsd.org/xref/src/sys/dev/acpi/xhci_acpi.c, snippet], a model of what a driver does. With no RAM below 4 GB, a controller with AC64 = 0 cannot work with Windows' 64-bit addresses; with AC64 = 1 Windows can hand it any address [hypothesis].
4. **Describing DMA to Windows.** For ACPI devices behind an IOMMU, Windows ARM64 learns stream mapping from the IORT (`IOMMU_DEVICE_CREATION_CONFIGURATION_ACPI`, "required for ACPI devices on ARM64"), per R:`re/m3b-ans-windows.md` 2.3. If the DART is **not** in the IORT, Windows treats DMA addresses as physical [hypothesis, as in R:`re/m3b-usb-display-windows.md` section 4]. A search for a Microsoft page on `_DMA`/IORT named components returned only Arm and Linux material [verified: search 2026-11-29]; Linux treats IORT and `_DMA` as the description of address limits [verified: lore.kernel.org snippets; Linux, not Windows]. **What Windows does with `_DMA` for an xHCI is unknown.**
5. **`_CCA`.** Linux DT says non-coherent for the DWC3 (`dma-coherent` only on PCIe); NTASP registers coherent but hedges with its own "if this doesn't work, try non-coherent" comment (both quoted in section 1.2). A wrong `_CCA` gives silent corruption or hangs. The bench cannot settle it (no cache model); only a hardware test (section 6.2) [hypothesis].
6. **Resources.** `_CRS`: one 64-bit memory range 0x3_8228_0000 length 0x8000 and one level interrupt (GSIV 809 via vSPI) [verified: R:`re/m3b-usb-display-windows.md` section 4]; root-hub child and `_UPC/_PLD` per the same page.
7. **Hand-off.** An xHCI used by EDK2 must be halted and quiet at ExitBootServices; Windows then reinitialises it (R: same, section 4). A debug-capable xHCI would also meet Microsoft's debug-port requirement [hypothesis].

## 5. Route options

All routes assume the xHCI window is mapped to the guest as Device (first 0x8000 bytes only, so PRTCAPDIR at 0xc110 and the Apple vendor block stay hidden) and AIC 777 is forwarded as vSPI 809; both are already designed (R:`re/m3b-usb-display-windows.md` section 6).

### (a) DART bypass, guest RAM at its real IPA (= PA)
- **What the layer or EDK2 does:** check CONFIG lock (bit 15) on both DARTs of the controller; write the two bypass bits to each enabled stream's TCR (stream 0 on `dart_0`, stream 1 on `dart_1`); keep DART IRQ 781 denied. One-time, a few register writes: what NTASP's driver does (section 2.2).
- **Feasibility:** high if bypass carries 36 bits (indirect evidence, section 3.3); **zero** if it truncates or faults.
- **Risks:** (1) width unknown; (2) **CONFIG bit 15 (lock) must be measured before ANY write, mandatory** (NTASP never checked it, section 2.2): if set, no change is possible and translation stays on with empty tables, so DMA faults, and a blind write may be ignored without notice; (3) DMA reaches all RAM including the layer; (4) coherency unknown; (5) the 16 KB vs 4 KB page mismatch does not matter in bypass (an advantage).
- **Layer scope:** minimal. The DART MMIO windows can stay with the layer or go to EDK2 (option C of the earlier note, section 5).

### (b) Guest RAM (or a bounce window of it) shown **below 4 GB** by stage 2; the DART translates
- **Idea (11/24 plan):** the guest's IPA for the DMA-able RAM is < 4 GB; the 32-bit DART input can name it; the DART maps IOVA = guest IPA to the real PA above 0x8_0000_0000, using tables the layer built.
- **What the layer does:** build the DART's three-level 16 KB-granule tables (Apple's non-standard PTE), program the four TTBRs of both streams, set TCR translate enable, invalidate, handle DART errors on IRQ 781; keep the tables in layer memory.
- **Feasibility:** medium to low. (i) A DART table builder with a format not yet read (HF-34). (ii) **The IPA window below 4 GB (minus I/O holes) is the maximum DMA-able RAM**; a Windows machine with several GB cannot have all RAM there, and Windows cannot be told which part is DMA-able (no known IORT/`_DMA` route, section 4). (iii) The guest IPA map stops being identity, which changes the stage-2, the ACPI/UEFI memory map and the Windows RAM disk design (`docs/design/watari-winram/`). (iv) 16 KB DART pages vs Windows' 4 KB: xHCI buffers sharing a page share protection, probably acceptable [hypothesis].
- **Risks:** high complexity, breaks the existing memory design; unclear that Windows tolerates it.

### (c) Layer programs DART tables **mirroring stage-2**
- (b) generalised: for each stage-2 RAM mapping make an IOVA mapping of the same address.
- **Not viable on its own** [hypothesis, follows from the 32-bit IAS of section 2.1]: guest addresses are at or above 0x8_0000_0000 (IPA = PA), which a 32-bit IOVA cannot name; mirroring works only for the part of the IPA space below 4 GB, which is empty (section 3.3), unless (b)'s rebase is applied, and then it is (b).

### (d) EDK2 initialises USB before ExitBootServices (the NTASP approach)
- **What it is:** an EDK2 DXE driver brings the DWC3 up (~200 lines), sets bypass (~390 lines in NTASP, mostly unused), registers a `NonDiscoverableDevice` xHCI so EDK2's `XhciDxe` gives a keyboard and USB mass storage to the boot manager; at ExitBootServices it halts and resets the xHCI and hands it to Windows.
- **Role:** a **bring-up location** (option C of the earlier note), not an alternative DMA route: it still needs the DART in bypass or translation underneath. It is also the **best proving ground**: a keyboard and a stick in the EDK2 shell answer the bypass-width and `_CCA` questions before any Windows boot.
- **Risks:** extra stage-2 windows for PHY, pipehandler, DART, maybe I2C0 (a per-window ADR, earlier note); NTASP's hang at handoff shows a half-quiesced controller is a real hazard.

### Comparison

| | (a) bypass | (b) below-4 GB + DART tables | (c) mirror | (d) EDK2 bring-up |
|---|---|---|---|---|
| Layer code | tiny | large (DART table builder) | not viable | none (guest side) |
| Needs unknown fact | bypass width, lock bit, AC64 | PTE format, IPA<4 GB plan, `_DMA` | as (b) | as (a) |
| Isolation | none | yes | yes | none |
| Fits the existing memory design | yes | no | no | yes |
| Windows must know anything | no | maybe (`_DMA`) | maybe | no |

## 6. Recommendation [hypothesis] and what to measure first (read-only)

**Recommended route: (a) with the bring-up code in EDK2 (d), USB2 only, devices plugged before boot.** Reasons: it is the only route with direct precedent (NTASP: bypass + DWC3 core init, USB2 host, reported working for input and partial storage), it keeps the IPA = PA design, and its main unknown (bypass width) is one cheap measurement away. (b) stays the **fallback** if the measurement shows truncation; build it only then, and meanwhile design the DART table builder against the bench model. Everything is subject to Marco's explicit approval of USB bring-up and DMA by bypass (R:`docs/sessions/2026-11-24-marco-02.md`, plan step 6).

### 6.1 Read-only measurements on the M1 (no writes, no I2C, no PHY)

First, **power gating**: reading a register of an unpowered block can hang or SError the machine (the layer needs a guard; EDK2 should use the ADT). Read the PMGR power-state word of `ps_atc0_usb` (offset 0x98) and `ps_atc0_usb_aon` (0x88), and the ATC1 ones (0xa0 and its aon), before touching anything [verified: offsets from the pmgr dtsi; PMGR base from the ADT, not read today]. Only then:

| # | Where | What | Why |
|---|---|---|---|
| M1 | DART 0x3_82f0_0000 and 0x3_82f8_0000 (and the ATC1 twins) | `PARAMS1` (0x00), `PARAMS2` (0x04), `CONFIG` (0x60; **bit 15 first, mandatory before any write**), `STREAMS_ENABLE` (0xfc), `ERROR` (0x40), `ERROR_ADDR` (0x50/0x54) | page size, bypass supported, **lock bit**, enabled streams, a leftover error from m1n1's run |
| M2 | same | `TCR(sid)` for sid 0..15 (0x100 + 4*sid) | what m1n1 left: bypass bits, translate enable, remap |
| M3 | same | `TTBR(sid, 0..3)` for sid 0 and 1 (0x200 + 16*sid + 4*i) | empty or stale tables |
| M4 | DWC3 0x3_8228_0000 | xHCI capability: `CAPLENGTH` (0x00), `HCIVERSION`, `HCSPARAMS1` (0x04), `HCCPARAMS1` (0x10) bit 0 = **AC64**, `DBOFF`, `RTSOFF`; operational `USBCMD`, `USBSTS` (halted?), `PORTSC` of the root ports | standard layout, 64-bit capable, halted |
| M5 | DWC3 +0xc100..0xc1ff | `GSNPSID` (0xc120), `GCTL` (0xc110; PRTCAPDIR expected = device after m1n1), `GHWPARAMS0..8` (core.h puts them from 0xc140 [hypothesis: from memory]); **GHWPARAMS0 bus address width** | core ID, current mode, **whether the AXI master drives more than 32 address bits** (section 3.3, point 2), DMA configuration |
| M6 | ATC0 pipehandler 0x3_82a8_4000 | `MUX_CTRL`, `AON_GEN`, `NONSELECTED_OVERRIDE` (offsets in R:`re/m3b-usb-display-windows.md` 2.2) | confirm the DUMMY state |
| M7 | ADT | `dart-usb0/1`, `atc-phy0/1`, `usb-drd0/1`: `reg`, `iommu` properties, any lock/bypass/coherency property | which DART and streams, the ADT's own coherency hint, which port is the DFU/proxy one |
| M8 | memory map (ADT/EDK2) | Any usable RAM below 4 GB? (expected: none) | confirms the premise of 3.3 |

Not read (writes, transactions or unknown side effects): I2C0/tipd, PHY power-up registers, the Apple vendor block (reads that may clear state are unknown), TLB/STREAM_COMMAND. (Amended 2026-12-22 for a closed list of PHY and CD3217 status reads: `docs/adr/draft-usb-port-reads.md`.)

### 6.2 Second step (writes, needs its own approval)
After M1-M8: set bypass on the controller's two streams, run the EDK2 xHCI with a keyboard (DMA buffers above 4 GB by construction), then a stick, a copy test with checksums, and a coherency probe (the same buffer read with and without cache maintenance). A failure with all buffers above 4 GB and no DART fault points at truncation or non-coherency; a DART fault (ERROR flag, IRQ 781) points at the stream or the lock.

## 7. What the QEMU M1-like bench (part 3) must model

R:`docs/adr/draft-m1-bench-dart-model.md` and R:`docs/design/m1-like-bench/TASKS.md` part 3 already plan `watari-dart` as an IOMMU region in front of QEMU's `sysbus-xhci`, with bypass variants `full36` / `trunc32` / `fault`, translate mode with 16 KB pages, an error status and IRQ 781. That structure is right. Additions from this research:

1. **Register-accurate DART front end** (section 2.1): PARAMS1/2, TCR bits (7, 8, 12), TTBR with valid bit 31 and address >> 12, STREAMS_ENABLE, ERROR with flag / stream / code fields, ERROR_ADDR, CONFIG lock bit 15, STREAM_COMMAND with BUSY/INVALIDATE. **Two DART instances per controller** (stream 0 and stream 1), each with its own window, sharing IRQ 781.
2. **Initial states**: unlocked-bypass, unlocked-translate-empty, locked-translate-empty (the "what m1n1 left" scenarios). The test: our code detects the lock and does **not** claim bypass.
3. **No RAM below 4 GB** (already true of the machine): the xHCI test driver (B10-B12) uses buffers above 4 GB in bypass mode; a below-4 GB buffer exists only as a translated bounce window in the (b) scenarios.
4. **`HCCPARAMS1.AC64` as a parameter** (0 and 1). With AC64 = 0 and RAM above 4 GB the correct outcome is "fail early and say so". QEMU's xHCI sets it; make it patchable.
5. **Window layout**: xHCI at 0x3_8228_0000 with only 0x8000 bytes visible to the guest; the Apple vendor block and `GCTL` at 0xc110 hidden (B12 already planned).
6. **Coherency**: QEMU has no cache model, so `_CCA` cannot be tested; print this limit in the test output instead of passing silently.
7. **Fault routing**: a DART fault asserts IRQ 781; the layer's guard denies it to the guest (as designed) and logs it.
8. **ACPI variant check** (documentation, not behaviour): the DART present or absent in an IORT; QEMU cannot model what Windows does with it.

What the bench cannot answer: the real bypass width (HF-32, measured in 6.1/6.2), Apple's PTE bits unless P3-0 reads them, USBXHCI's reaction to a DWC3, coherency.

## 8. Open questions for Marco

- Approve the **read-only** measurements of 6.1 on the next M1 day (a read of an unpowered block can hang the machine, so the power-state read comes first)?
- Approve, later and separately, the write step of 6.2 (bypass bits), and that the code lives in EDK2?
- Which port is the DFU/proxy port on j293 (so we know which controller NTASP-style code must skip and which one a stick can use)?

## 9. Sources not reachable or only partly reached

- `AsahiLinux/docs` `hw/soc/dart.md`: 404; DART facts rest on Linux source and LKML snippets.
- `NT-for-ASi/m1n1_windows`: README only; `src/` not read.
- NTASP DXE sources: first read as WebFetch summaries, then re-read raw by the verifier (see the revision note). One 429 (rate limit) on a raw fetch of `t8103.dtsi`, worked around with `gh api` (read-only).
- Microsoft Learn pages on IORT/`_DMA` for Windows ARM64: none found by search.
- `aurorasilicon.org`, `Snapintosh`, `AppleWOAProject`, `asahi-windows-arm-vm`: reached; no USB/DART facts.
- The ATC1 PHY-block addresses (not the DWC3 and DART ones, now verified from the dtsi) were not re-read.
