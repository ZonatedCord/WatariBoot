<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Modelling the DART in front of xHCI to compare bypass and translation

- Date: 2026-11-28 · Status: **proposed**, part 3 only (night 4). The number is assigned at merge.
- Context documents: `re/m3b-usb-display-windows.md` sections 3 and 5, `docs/sessions/2026-11-24-marco-02.md` plan step 6.
- **This ADR does not approve USB bring-up or DMA by bypass.** Marco has not approved either (session of 2026-11-24). It only decides how a model of the question is built.

## Context
The USB controller (DWC3, xHCI part at 0x382280000) sits behind two DART streams with a 32-bit input address and a 36-bit output
[verified: `re/m3b-usb-display-windows.md` section 3, from Linux `apple-dart.c`]. Guest RAM is at 0x8_0000_0000. Two designs are open: (i) DART in
hardware bypass, the controller uses physical addresses; (ii) real translation (an IOVA below 4 GB mapped to guest RAM above 32 GB). Q-U1: does bypass carry the
36-bit address at all? Only the M1 answers.

## Decision (proposed)
1. The DART is a QOM device `watari-dart` exposing an **IOMMUMemoryRegion** (QEMU's IOMMU API). The xHCI is QEMU's
   `sysbus-xhci` at the real DWC3 address, its `dma` link property pointing at the DART's region.
   [hypothesis: the `dma` link of the sysbus xHCI exists in 11.1.2; it appears in 2020-2021 patch threads (https://lore.kernel.org/all/20210819142039.2825366-6-philmd@redhat.com/).
   The first step of task P3-0 is to read the 11.1.2 source; if it differs, fall back to a PCI xHCI behind `pci_setup_iommu`, or to a DMA-proxy device.]
2. The model has **three bypass variants** (HF-32): `full36` (assumed), `trunc32` (upper address bits dropped), `fault`
   (error flag set, transaction aborted), and a **translate** mode driven by page tables that the guest builds (format from HF-34, read from public documents in P3-0).
3. A small test-guest driver (checks B10-B12) issues an xHCI NOOP command and a transfer with the DMA buffer first below and then above 4 GiB (IPA), in every
   mode. The output is a **matrix of behaviours of our software**: does the buffer arrive, does the layer's guard see a DART fault (IRQ 781), does the layer's
   stage-2 window of 0x8000 bytes hide the DWC3 global registers. It is **not** a performance comparison (TCG timing is meaningless for that) and **not**
   an answer to Q-U1.
4. Bench PASS for part 3 means "the matrix matches the declared expectations", never "bypass works on the M1".

## Consequences
The result prepares the M1 day (which DART registers to read, what to log) and shows whether the "guest RAM seen below 4 GB by stage 2" idea
(plan step 6, second way) needs layer changes. Cost: the largest piece of the series after the CPU model; first to be cut when time runs out (TASKS cut lines).

## Alternatives
- A DMA-proxy device that rewrites addresses without the IOMMU API: simpler, but does not exercise QEMU's translation path and says nothing about fault reporting.
- Skip the DART until the M1 day has read PARAMS/TCR/lock bit (planned, read-only): possible; part 3 then moves after that day. Marco decides (PRD section 9).

## Amendment 2026-11-29 (part 3 written, patch 0010)
- The controller has **two** DART instances (stream 0 on the first, stream 1 on the second: `re/usb-route.md` section 2.1), so the IOMMU region does not belong to one DART. It belongs to the DWC3 model (`watari-dwc3-iommu`), which asks both `watari-dart` devices for every access (ledger row HF-54: both must pass, the output address is the first one's; alternative `dart0-only`). A `watari-dart` is a register block plus the function `wm1_dart_access()`.
- The sysbus xHCI `dma` link exists in 11.1.2 (SOURCE-READ section 7): no fallback needed.
- Translate mode is kept but **simplified**: the Apple PTE format was not read (HF-34 stays ASM), the model uses a documented three-level 16 KB format; a consumer that builds Apple-format tables would not be understood by it. The cut-line variant `no-translate` makes every walk fault, which is what a part-3 run without translation would look like.
- Observation without the layer: the matrix is run by a bare EL2 probe (`el2/guest/bench/usbprobe.c`), so B10 and B11 are judged from the probe's lines; B12 and the layer's guard counting IRQ 781 need the layer and a USB driver and remain for the window after the driver exists.
