<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Bypass DMA over the layer's RAM: what is exposed and what we do about it

- Date: 2026-11-29 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-usb/`.
- Context documents: `re/usb-route.md` 3.4, `re/m3b-usb-display-windows.md` 3, `docs/design/watari-el2-m1boot/DESIGN.md` D-2 (the 32 MB carve-out), `docs/adr/draft-plan-b-el2-layer.md`.
- **Accepted as provisional by Marco on 2026-12-11** (Decision item 5). Before that: **Marco had not accepted this consequence.** Accepting it is part of gate G3 of the PRD, and of gate G2 when the DART verdict is `AlreadyBypass` (see Context). Nothing here approves DMA by bypass.

## Context
The layer's stage 2 protects its own memory from the **CPU** of the guest: the carve-out (one 32 MB, 32 MB-aligned block on the M1, not in the guest map [verified: R: `docs/design/watari-el2-m1boot/DESIGN.md` D-2]) is simply not mapped. The DART sits on the **DMA** path and is not under the CPU's stage 2 [verified: usb-route 3.4, m3b-usb 3]. With both bypass bits set, the controller reaches every physical address it is told to use, including the carve-out. **The bits may already be set before any of our writes:** m1n1's USB shutdown writes the used stream's TCR to the two bypass bits and zeroes the TTBRs [verified: m3b-usb section 1, line 38], so at G2 the exposure exists if `WatariDartDecide` returns `AlreadyBypass`; the acceptance then moves from G3 to G2. The design keeps Run/Stop at 0 in `host`, so only a driver bug could use it. The project already treats the layer as not a security boundary against the guest [hypothesis: stated in m3b-usb 3]; this ADR makes that explicit for DMA.

## What bypass DMA can reach (not only the carve-out)
Bypass reaches all physical RAM the controller is told to use, so besides the 32 MB layer carve-out it also reaches: the pmlog ring, the fbshadow buffer (the colour-conversion shadow carved from guest RAM), the RAM-disk image (`wel2.ramdisk`), the guest FDT, the EDK2 image, and any RAM reserved by firmware or m1n1 (the m1n1 image, spin table and stacks, which stay in use after hand-over [verified: R: `docs/design/watari-el2-m1boot/DESIGN.md` line 125]). The RAM-disk image is the one a Windows boot depends on, so a stray DMA write there is the likeliest visible damage.

## What can actually go wrong
- The xHCI DMA addresses come from the guest's xHCI driver (EDK2's `XhciDxe` or Windows' USBXHCI). Windows' allocator should never hand out an address in the carve-out, because the layer removes it from the memory declared to EDK2 (FDT `/memory` trim [verified: R: `docs/design/watari-el2/ARCHITECTURE.md` section 5]) and so from what EDK2 reports to Windows [hypothesis: the second step follows from EDK2 building its map from that FDT]. So an overwrite needs a driver or controller **bug** that produces a wrong address; it is not an attack surface a USB device can use on its own [hypothesis: an attached USB device cannot make the host controller DMA to an address the driver did not write into a TRB].
- A malicious or buggy guest driver (not in scope here: Windows is trusted by the user, who installs it on their own machine) could use the DMA path to write the layer. Same trust level as before the USB work: the guest already has the CPU, and the layer is not claimed to defend against it.

## Decision (proposed)
1. **Accept and record** the exposure for the single-OS first boot: M3b/M4 on Marco's own M1. It is written in the PRD (non-goal "security isolation") and shown to Marco at gate G3.
2. **Reduce the chance of an accidental hit, no new EL2 driver:**
   - the DART windows are read-only in stage 2 until mode `dma`, and `dma` is only run on gate days (ADR bringup-location);
   - **optional canary** (cost under 100 lines [hypothesis]): the layer already does time-sliced work for the band; it can add a CRC of its own text, rodata and stage-2 root tables once per second and print `LAYER CRC BAD` in the catch band if it changes. It detects, it does not prevent; it is built only if Marco asks (task U-22).
3. **Real isolation = route (b)** (DART translation with tables the layer builds, only the mapped RAM reachable). It is the fallback of `draft-usb-dma-route.md`, not built now.
4. **Mark the state on screen:** the layer's boot log prints `USB dma mode: bypass, layer RAM reachable by DMA` when mode `dma` is used, so a photo shows it.

5. **Marco's decision of 2026-12-11:** bypass is accepted **only as a provisional route** (gate days G3 and the first install on his own M1); the definitive route is a dedicated DART driver (`draft-usb-dma-route.md` item 7). Until then stray DMA writes are to be avoided as far as the provisional route allows: bypass only in mode `dma` behind gate G3, never by default; the on-screen line of item 4; the layer canary of item 2 (task U-22) proposed together with the G2 work, so a write into the layer is seen at once instead of as an unexplained hang.

## Consequences
- With bypass the guest owns all RAM by DMA; the layer's integrity depends on the guest drivers being correct.
- A debugging session that suspects layer corruption (a hang with no print) must first check whether `dma` mode was active; the log line makes that cheap.
- A security-oriented user later has a documented path (route (b)) and a documented reason it was not taken first.

## Alternatives
- **Prevent with the DART in translate mode now:** needs route (b); large; breaks the identity memory design; rejected for the first run.
- **Move the carve-out to a place the controller's 36-bit output cannot reach:** the output is 36 bits and RAM is at 0x8_0000_0000..; there is no such place [verified: usb-route 3.3].
- **A hardware memory firewall (a second stage on the DMA path):** none found on the t8103 in the sources read [hypothesis: absence of evidence]; not planned.
- **Disable DMA after Windows enumerates the stick:** impossible; the install needs it.
