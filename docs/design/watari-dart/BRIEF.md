<!-- SPDX-License-Identifier: MIT -->
# Design brief: a dedicated DART driver for USB DMA (watari-dart)

- Task G2-9 · Date: 2026-12-13 · Status: **brief for a morasca-agent design session; not the design.** Nothing here approves any write or DMA.
- Tags: [verified: file] cites a file in this repo (which itself cites its upstream source); [hypothesis] is unproven.

## 1. Purpose
The definitive route chosen by Marco on 2026-12-11 is a dedicated driver that programs the DART properly, "built to be the best possible" [verified: `docs/adr/draft-usb-dma-route.md` item 7]. It must:
- translate DMA for the DWC3/xHCI so that Windows' USB stack works **without bypass** (the internal keyboard is a later goal, no USB keyboard; Windows must see USB DMA working, per project memory);
- isolate: a device or a buggy driver cannot write the layer's carve-out, the pmlog ring, the RAM-disk image or other layer-owned RAM, which bypass leaves reachable [verified: `docs/adr/draft-usb-bypass-isolation.md` "What bypass DMA can reach"].
Bypass stays the provisional route for gate days G3 and the first install [verified: dma-route item 7].

## 2. What we know
- Both controllers (G1 both: ciani-01 line 15; G1b read controller 1 only: line 16): DART `CONFIG` lock bit 15 clear, bypass supported (`PARAMS2` bit 0), `STREAMS_ENABLE` 0xffff, `TCR` 0x80080 (DART1 TCR1 0x80), bypass not active; verdict `can-set-bypass` on both, enabled streams [verified: `docs/sessions/2026-12-11-ciani-01.md` line 21 and G1b row; `docs/sessions/2026-12-11-marco-01.md` line 7, line 16].
- DWC3: GSNPSID 0x33313130, GCTL 0x30c12004 (device mode); no RAM below 4 GB [verified: ciani-01 line 21].
- Register map: `PARAMS1` 0x00 (page shift bits 27:24), `PARAMS2` 0x04, `STREAM_COMMAND` 0x20 (INVALIDATE bit 20), `ERROR` 0x40, `ERROR_ADDR` 0x50/0x54, `CONFIG` 0x60, `STREAMS_ENABLE` 0xfc, `TCR(sid)` 0x100+4*sid (translate bit 7, BYPASS_DART bit 8, BYPASS_DAPF bit 12), `TTBR(sid,i)` 0x200+sid*16+i*4 (bit 31 valid, PA>>12) [verified: `re/usb-route.md` 2.1 line 86, citing the Linux driver; the probe uses only the subset up to `TCR`: `WatariUsbProbeCore.h` lines 38-52].
- t8103 DART: 16 streams, 32-bit input, 36-bit output, 4 TTBR per stream, three levels with the first stored in the TTBRs, 16 KB pages [verified: `re/usb-route.md` lines 22, 84, 87; the hard-wired 16 KB is [hypothesis] at line 85]. Page size must be **measured** from `PARAMS1`, not assumed [verified: same, line 85].
- The PTE bit layout is **not yet read** (non-standard PTE, "not fully compatible with io-pgtable-arm") [verified: `re/usb-route.md` line 87; bench task P3-0].
- Stream 0 is on `dart@0x3_82f0_0000`, stream 1 on `0x3_82f8_0000`, 0x4000 each; DART IRQ 781 stays denied in the layer [verified: `docs/design/watari-usb/ARCHITECTURE.md` lines 21, 130-131].
- The DART is not under the CPU's stage 2, so stage 2 alone cannot protect RAM from DMA [verified: usb-route 3.4; bypass-isolation Context].
- Unknown: whether bypass carries 36 bits (Q-U1) [verified: dma-route Context, line 9]; TTBR/TCR contents after m1n1 beyond the G1 values; coherency (`_CCA`) [verified: RISKS R-4].

## 3. Where it could live (compare, do not decide)
**(a) In the Watari EL2 layer** (layer owns tables; guest sees plain DMA, IPA = PA or a different map).
- Pros: guest needs no DART knowledge, matches "Windows has no driver for the DART" [hypothesis: usb-route line 106], so the layer would program it and Windows see plain DMA; layer owns the isolation; fits the existing `watari,route = "layer"` slot [verified: dma-route item 6, ARCHITECTURE line 193].
- Cons: grows the "minimal" layer (a table builder, DART error handling, IRQ 781 policy); with IPA = PA the 32-bit IOVA cannot name RAM at 0x8_0000_0000 [verified: dma-route Alternatives (c)], so either a low-IOVA bounce/window design or a changed memory map is needed; sound only if Windows is never given a DMA address outside what is mapped [hypothesis].
- Cost: large (table builder with an unread PTE format, invalidate logic, tests on the bench's `watari-dart` model [verified: ARCHITECTURE line 24]); the old low-window idea cut guest RAM to about 3 GB [hypothesis: dma-route item 5], and touched ACPI and the RAM-disk design [verified: dma-route item 5]; Marco chose neither.

**(b) Windows side** (a Windows driver or an IORT-described IOMMU).
- What Windows would need: an IORT/IOMMU description it understands; the Linux-style `dma-ranges`/`_DMA` description exists, but what Windows does with `_DMA` for an xHCI is unknown [verified: usb-route line 132]. Whether the in-box stack accepts a non-SMMU IOMMU described this way is [hypothesis: unlikely]; M1's DART cannot be described by a standard IORT [hypothesis: `re/f0-acpi-windows-requirements.md` line 21].
- Pros: if it worked, the DART logic leaves the layer. Cons: needs a Windows kernel-mode DMA-remapping driver (no Microsoft code or binaries may be used or analysed); the layer still has to guard the DART registers, or the guest can reprogram them. Cost: unknown, likely the highest risk.

**(c) UEFI-side setup, then layer protection.**
- Idea: an EDK2 DXE driver (like the designed, not yet built, `WatariDartDxe` [verified: ARCHITECTURE line 15, a design row]) builds translation tables and programs TTBR/TCR; at ExitBootServices the layer makes the DART windows read-only/unmapped (the release hypercall of G4 [verified: ARCHITECTURE line 176]), freezing the config.
- Pros: reuses existing driver slot and lock-free DART; layer stays small. Cons: tables live in guest-visible RAM unless the layer carve-out holds them; Windows cannot add or change mappings after ExitBootServices, so the tables must be static for all RAM Windows might use (a large static identity-like map of 36-bit output with 32-bit input is impossible) [hypothesis]; same IOVA-below-4 GB problem as (a).
- Cost: medium for static tables, high if dynamic mapping is needed.

## 4. Constraints
- No macOS underneath; only the minimal EL2 layer (vGIC, PSCI, timer, IPI) is allowed, everything else native [verified: `CLAUDE.md` "Allowed architecture"].
- No Microsoft code or binaries, no analysis of them; no copying from Linux, m1n1 >= 2.0, KVM or NTASP [verified: `CLAUDE.md` line 36; NTASP independence: `docs/adr/0007-independent-from-ntasp.md`]; facts and ordering only [verified: `docs/design/watari-usb/TASKS.md` U-0]. Our code is MIT.
- The M1 has an Apple DART, **not an ARM SMMU** [hypothesis: the usb-route DART section and f0-acpi line 21 imply it, f0-acpi tags it so]; ARM SMMU or generic IORT recipes may not carry over.
- Every register or PTE fact must be read from public hardware descriptions and tagged; the PTE layout (HF-34) comes first.
- No download, install or hardware step without Marco's backup confirmation; no write mode on the M1 without a gate.

## 5. Open questions for Marco
1. Which location (a), (b), (c), or a mix, does he want the session to favour?
2. Is a reduced-RAM USB mode acceptable at all, or should a failed bypass end the USB work for now? [verified: DESIGN-STATUS Q-7]
3. May the layer grow to hold DART table code and error handling, or must it stay as small as now?
4. Is real isolation (protecting the layer from device DMA) a hard requirement or a "best effort"? Is the optional canary (U-22) enough meanwhile?
5. Scope: USB only (two controllers) or all DART-fronted devices later (display, NVMe/ANS, internal keyboard path)?
6. May the design sessions study the Apple DART PTE format from public driver sources (read-only), per the licence rule?
7. After ExitBootServices, who watches DART `ERROR` (RISKS R-17)?

## 6. Inputs for the morasca session
`docs/adr/draft-usb-dma-route.md`, `docs/adr/draft-usb-bypass-isolation.md`, `docs/adr/draft-m1-bench-dart-model.md`, `docs/design/watari-usb/` (PRD, ARCHITECTURE, RISKS, DESIGN-STATUS, DESIGN-IN-THE-SMALL DART section), `re/usb-route.md` (sections 2, 3, 4, 5), `re/m3b-usb-display-windows.md`, `re/f0-acpi-windows-requirements.md`, `docs/sessions/2026-12-11-marco-01.md`, `docs/sessions/2026-12-11-ciani-01.md`, `edk2-apple/WatariM1Pkg/Drivers/WatariUsbProbeDxe/WatariUsbProbeCore.h`, `docs/design/watari-el2/`, `docs/design/watari-winram/`.
