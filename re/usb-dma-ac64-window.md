<!-- SPDX-License-Identifier: MIT -->
# USB DMA: a 32-bit low window instead of full translation (idea, not decided)

Tag key: **[verified: source]** read in a source; **[hypothesis]** reasoning or guess, not measured. Sources on branch `origin/marco/m3a-night1`: `docs/adr/draft-usb-dma-route.md` (ADR-DMA), `re/usb-route.md` (UR), `docs/procedures/m3a-day5-ciani.md` (D5), `tools/m3a/README.md` (ehw3 section), `docs/procedures/m3a-usb-g1b.md` (G1b), `docs/adr/draft-m1-bench-dart-model.md` (BENCH-DART).

## 1. Status
Idea raised by Marco and Claude in the study session of 2026-12-04. **It is NOT a decision.** The ADR is unchanged. Marco's stance: bypass first, to measure; route (b) as written is unwanted, because the guest would keep under 4 GB of RAM for good.

## 2. Problem recap
- The DART in front of the DWC3 has a 32-bit input and a 36-bit output, 4 TTBRs per stream, 16 KB pages, a lock bit (CONFIG bit 15) [verified: UR 2.1]. Guest RAM starts at 0x8_0000_0000 and there is no RAM below 4 GB [verified: ADR-DMA Context]. So a DMA buffer has an address the DART input cannot name.
- Route (b), translation, is sound only if **all** guest RAM the controller might be given lies below 4 GB, because Windows cannot be told which RAM is DMA-able (no known IORT or `_DMA` route) [verified: ADR-DMA Decision 5; hypothesis in UR 4.4]. ADR-DMA states the price: at most about 3 GB visible to the guest in the USB mode [hypothesis, ADR-DMA]. Its sentence "a window of some low RAM is not enough" is the point this note questions.
- Linux/NetBSD-style drivers choose 32- or 64-bit DMA from `HCCPARAMS1.AC64` [verified: UR 4.3, NetBSD glue, snippet only]. That is the lever of this idea.

## 3. The idea
1. The layer traps the guest read of xHCI `HCCPARAMS1` (a stage-2 hole on that MMIO page, as for other emulated registers) and returns the value with AC64 = 0 (no 64-bit addressing).
2. Stage 2 shows the guest a small RAM window (size TBD, e.g. 64-256 MB) at IPA below 4 GB, backed by real RAM, declared to Windows as ordinary memory in the ACPI/UEFI memory map.
3. The DART translates only that window (IOVA = IPA in the window, to the real PA); everything else faults.
4. The rest of guest RAM stays identity-mapped above 0x8_0000_0000, so the guest keeps about 8 GB.
5. Windows' DMA layer, seeing a 32-bit-only controller, is expected to allocate DMA buffers below 4 GB or bounce through low memory.

Points 1-4 are design choices of ours. **Point 5 and the whole idea's soundness are [hypothesis].**

## 4. What it would give, and what it costs
- Gives: layer memory (the 32 MB carve-out, RAM disk, shadow) outside USB reach, which bypass does not give [verified: `draft-usb-bypass-isolation.md`: bypass reaches all RAM]; and no halving of guest RAM, unlike (b).
- Costs: copies (bounce) when large transfers use high memory [hypothesis]; one trap per `HCCPARAMS1` read (rare, at driver start) [hypothesis]; a DART table builder for a small fixed window (the PTE format is still unread, see U3); the guest map stops being pure identity below 4 GB; the window must be carved out of low IPA space and reconciled with the Windows RAM-disk design.

## 5. Unknowns (all [hypothesis]; each with how to settle it)
- **U1.** Does Windows' inbox xHCI driver honour AC64 = 0 for ALL its DMA (rings, device contexts, scratchpad, data buffers)? Settle: the xHCI spec behaviour is public, but the Windows driver can only be observed in a bench Windows VM (QEMU xHCI with AC64 forced to 0, DMA trace) and finally on the M1. No Microsoft binary analysis.
- **U2.** Does Windows' DMA layer bounce correctly on ARM64 when no IOMMU is described? Settle: same bench test with a transfer larger than the window.
- **U3.** Is the DART unlocked (CONFIG bit 15 = 0) and able to translate a window? Needs PARAMS (page size, bypass flag), TTBR state, and the PTE format (HF-34 stays an assumption; the bench source read P3-0 found no public PTE text [verified: bench TASKS, row P3-0 "HF-34 stays ASM"]).
- **U4.** Is the IPA range below 4 GB free on the j293 guest map (no MMIO window, GIC, framebuffer or ACPI table collides)? Settle: check the acpigen j293 model and the stage-2 map in the layer sources. Not done in this note.
- **U5.** Does any other controller structure need addresses outside the window (event ring segment table, MSI/doorbell target, the layer's own use of the controller)? Settle: bench DMA trace over a full enumeration and a stick read.

## 6. How to test, in order
- **B1, bench QEMU first:** `qemu-xhci` with the guest seeing AC64 = 0 (through the layer trap, or a QEMU property if one exists [hypothesis]); BENCH-DART already lists `HCCPARAMS1.AC64` as a patchable parameter (0 and 1) [verified: UR bench additions, item 4]. Trace the xHCI DMA addresses. Pass = every DMA address is below 4 GB during a USB stick read.
- **B2, bench with a DART model:** `watari-dart` (IOMMU region, translate mode with 16 KB pages) from BENCH-DART, with the window as the only mapping [verified: BENCH-DART Decision 1-2]. Note its stated limit: it shows the behaviour of our software, never "works on the M1" [verified: BENCH-DART Decision 4].
- **M1, only later,** with Marco's go and a new gate. Nothing here approves any USB write.

## 7. What the next M1 day (day 5, G1 and G1b, read-only) already gives
Day 5 needs **NO change** for this idea. The readings already planned feed the unknowns as follows (`ehw3.py --ctl 1`, then `--ctl 0`; G1b in guest) [verified: D5 sections 2-3, ehw3 section]:
- **U3:** DART `CONFIG` bit 15 on both instances (row M1, `state-independent`); `PARAMS1`/`PARAMS2` (M1: page size field PARAMS1[27:24], bypass flag PARAMS2 bit 0 [verified: UR 2.1]); `TCR` of streams 0 and 1 and `STREAMS_ENABLE`, `ERROR` (M2, `pre-shutdown`); `TTBR` of streams 0 and 1 (M3, `pre-shutdown`, in the ehw3 step order; D5's row list names M1/M2 only, so check M3 is in the printed report). TCR/TTBR are m1n1's leftover state; the post-hand-over values come from G1b (TCR only: G1b prints PARAMS, CONFIG lock, STREAMS_ENABLE, ERROR, TCR of streams 0 and 1, not TTBR [verified: G1b section]).
- **Real controller width:** `GHWPARAMS0` bus address width (M5, `state-independent`, offset itself a hypothesis) tells whether the AXI master drives more than 32 bits. This is also G1b's read.
- **HCCPARAMS1.AC64:** row M4, **read only if PRTCAPDIR = host**; after m1n1 the controller is expected in device mode, so the report will likely say `not valid in device mode` [verified: ehw3 section for the rule; the expected mode is [hypothesis]]. Do not count on AC64 from day 5. G1b does not read `HCCPARAMS1` [verified: G1b section]. For this idea AC64 is anyway what the layer would **present**, not what the hardware advertises; the real value is informational.
- Optional extra read-only register, for Marco to approve, not added to any procedure: none needed. Page size and TTBR count are covered by PARAMS1 and the TTBR rows above.

## 8. Relation to the ADR
This would be a route (c') between (a) bypass and (b) translation: translation, but of a small window only, made sound by the AC64 = 0 trap instead of by moving all RAM below 4 GB. ADR-DMA's "a window of some low RAM is not enough" holds only while Windows can hand the controller any RAM; AC64 = 0 is what could change that, and whether it does is U1/U2. The ADR's switch criteria to (b) (G3a failure, 32-bit AXI master, Windows needing a DMA description) would also be the triggers to examine this idea first [hypothesis]. Recording it in the ADR needs Marco's OK; until then this file is the only place it lives.
