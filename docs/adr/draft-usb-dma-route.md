<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): DMA route for USB on the M1: DART bypass first, translation as the fallback

- Date: 2026-11-29 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-usb/`.
- Context documents: `re/usb-route.md` (sections 3, 5, 6), `re/m3b-usb-display-windows.md` section 3, `docs/adr/draft-m1-bench-dart-model.md`, `docs/sessions/2026-11-24-marco-02.md` plan step 6.
- **This ADR does not approve USB bring-up writes or DMA by bypass.** Marco has approved neither. It records which route the design prepares and when it changes. The writes sit behind gates G2 and G3 of the PRD.

## Context
The USB controller (DWC3) sits behind two DART streams, 32-bit input, 36-bit output [verified: usb-route 2.1]. Guest RAM starts at 0x8_0000_0000, and there is no RAM below 4 GB [verified: R: `re/m3a-ehw0-measurements.md`]. So every DMA buffer has an address the DART input cannot name. Two routes exist: (a) hardware bypass (two TCR bits per stream), (b) real translation with page tables and guest RAM shown below 4 GB by stage 2. Whether bypass carries 36 bits is unknown (Q-U1); NTASP reports USB working in UEFI with bypass, which is weak indirect evidence [hypothesis, medium-low: usb-route 3.3].

## Decision (proposed)
1. **Route (a), bypass, is the route the design prepares.** It is tiny (a few register writes in EDK2), keeps the IPA = PA memory design, and its main unknown is one cheap measurement away. The route is **not** chosen as final until the G1 read-only day has graded the facts below.
2. **Order:** G1 read-only measurement before any write. The decisive readings: DART `CONFIG` bit 15 (lock) on both instances of the controller; `PARAMS2` bit 0 (bypass supported); `TCR`/`TTBR` left by m1n1; `GHWPARAMS0` bus address width; `HCCPARAMS1.AC64`.
3. **Switch criteria to route (b)** (any one, after Marco's decision):
   - the G3a keyboard test fails with the DART `ERROR` flag set or with no DART error but data truncated, while every buffer is above 4 GB and coherency variants were tried (the bench matrix has shown how our software reports each case: `trunc32`, `fault`);
   - `GHWPARAMS0` says the AXI master drives only 32 address bits (bypass cannot work; translation with IOVA < 4 GB can);
   - Windows needs a DMA description that bypass cannot give (a failure at G4 pointing at DMA addressing).
4. **Dead end for both routes:** if `CONFIG` bit 15 is set on a controller and its streams are translating, the DART cannot be reprogrammed by either route [hypothesis: the lock blocks TCR/TTBR changes as Linux's `attach_dev_identity` refusal suggests, usb-route 2.1]. Response: try the other controller (ATC1); if both are locked, USB stays closed and Marco is told. No lock-clearing method is planned.
5. **Route (b) in one paragraph (design only, not built):** a layer module `usb-dart-xlat` programs the two DART instances (TTBR of 4 registers per stream, 16 KB pages, Apple's non-standard PTE [verified: usb-route 2.1; PTE bits not yet read, bench task P3-0]); the guest sees DMA-able RAM at IPA below 4 GB; the DART maps IOVA = IPA to the real PA. Soundness needs **all** guest RAM the controller might be given to lie below 4 GB, because Windows cannot be told which RAM is DMA-able (no known IORT or `_DMA` route [hypothesis: usb-route 4.4]); a window of "some" low RAM is not enough. That means the guest sees at most about 3 GB for the USB-capable boot mode [hypothesis], which changes the stage-2 map, the ACPI memory map and the RAM-disk design (`docs/design/watari-winram/`). Hence it is a fallback with a stated price, built only after a new gate and a new design.
6. **Interface slot (free now, so the later switch edits nothing):** the guest FDT property `watari,route = "bypass" | "layer"`; `WatariDartDxe` writes nothing when the route is `layer`.

7. **Marco's decision of 2026-12-11** (`docs/sessions/2026-12-11-marco-01.md`): G1 and G1b graded the facts: DART `CanSetBypass` on both controllers (lock clear, bypass supported, bypass not active) [verified: `ehw3-ctl{0,1}.txt`, G1b video]. **Bypass (route (a)) is the provisional route**, for the gate days G3 and the first install. **The definitive route is a dedicated driver** that programs the DART properly, built to be the best possible (its design is a later subsystem with its own design session; neither route (b) above nor the low-window idea is chosen). Stray DMA writes under bypass are a risk to avoid: `draft-usb-bypass-isolation.md` lists the provisional mitigations.

## Consequences
- The layer keeps no DART code in route (a); the DART MMIO is a guest window whose permission is set per mode (read-only until G3).
- Bypass gives the controller DMA access to all RAM including the layer's carve-out (see `draft-usb-bypass-isolation.md`).
- If (b) is needed the project accepts a reduced-RAM USB mode, or looks for a third route; both are new decisions.

## Alternatives
- **(c) mirror stage 2 in the DART:** not viable alone: guest addresses are at or above 0x8_0000_0000 and a 32-bit IOVA cannot name them [verified: usb-route 5(c)].
- **Start with (b):** large (a DART table builder with a PTE format not yet read), breaks the identity memory design, and needs a fact we can measure first; rejected as the first step.
- **A bounce buffer owned by the layer (the layer copies DMA data):** puts EL2 in the data path and needs trapping of ring contents; rejected.
- **Skip the DART measurement and test bypass directly:** a write without the lock-bit reading could be silently ignored and produce a misleading failure (NTASP never read the bit [verified: usb-route 2.2]); rejected.
