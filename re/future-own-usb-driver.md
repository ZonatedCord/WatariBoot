<!-- SPDX-License-Identifier: MIT -->
# Future work: our own USB host-controller driver for Windows on the M1 (not planned)

Tag key: **[verified: source]** read in a source; **[hypothesis]** reasoning or guess, not measured.
Sources are files on branch `origin/marco/m3a-night1`: `re/usb-route.md` (UR),
`re/m3b-usb-display-windows.md` (M3B), `re/usb-dma-ac64-window.md` (AC64),
`docs/adr/draft-usb-dma-route.md` (ADR-DMA), `docs/adr/draft-usb-bypass-isolation.md` (ADR-ISO); and
`docs/adr/0005-no-microsoft-binaries-in-repo.md` (ADR-0005).

## 1. Status
Future work. **Not planned, no owner, no date.** Raised by Marco in the study session of 2026-12-04
("sooner or later someone will do it"). This note exists only so the idea is not lost. It approves
nothing: no USB bring-up, no DMA, no driver work.

## 2. Why anyone would want it
Windows' inbox xHCI driver (USBXHCI, bound through `_CID PNP0D10`) is written for standard
controllers [verified: UR section 4, citing Microsoft Learn pages]. The Apple DART in front of the
DWC3 is not a standard IOMMU, and no IORT or `_DMA` route that would let Windows learn about it is
known [verified: UR 4.4 and ADR-DMA Decision 5; the absence is "no Microsoft page found", so it is
[hypothesis] that none exists]. Every current route therefore works around the DART:
- **Bypass (a):** simple, but the controller can reach all RAM, including the layer's 32 MB
  carve-out, the RAM-disk image and the pmlog ring; there is no isolation [verified: ADR-ISO].
- **Translation (b):** isolation, but all guest RAM the controller might be given must lie below 4
  GB, so the guest keeps about 3 GB in USB mode [verified: ADR-DMA Decision 5 states the price; the
  3 GB figure is [hypothesis] there].
- **AC64 = 0 low window:** keeps about 8 GB and hides the layer, but costs bounce copies and rests
  on Windows honouring AC64 = 0 for all its DMA [verified: AC64 sections 3-5; soundness is
  [hypothesis], unknowns U1 and U2].

A driver that knows the DART could program it itself, or allocate DMA buffers only where the DART
translates. That could give isolation, the full RAM and no bounce copies [hypothesis: nothing here
has been designed or measured].

## 3. What it means in practice
The Windows USB stack is layered: a host-controller driver at the bottom, a hub/port driver above
it, then class drivers (mass storage, HID and others) [hypothesis: general knowledge of the
architecture; Microsoft documents a UCX-based model for vendors whose hardware is not
xHCI-compliant, see UR section 4]. Replacing the bottom layer means a full xHCI host-controller
driver: command, event and transfer rings, device contexts, scratchpad buffers, port handling,
interrupts. It would be written from the public xHCI specification [hypothesis: the spec is the
intended source; not yet re-read for this note]. On top of that come the DWC3 core and Apple ATC PHY
specifics that firmware (m1n1) leaves behind and that a standard driver does not handle [verified:
UR section 1, M3B: ATC PHY state, DWC3 host mode and PMGR domains are set up before the controller
works]. Rough size: months of work for one person [hypothesis, a guess without a comparable project
to measure against].

## 4. Obstacles
- **Driver signing.** Windows loads signed kernel drivers; a test-signing mode exists but is awkward
  during Setup [hypothesis: general knowledge, no source consulted here].
- **Chicken and egg.** The driver must be present before Windows can use USB, so it would have to be
  injected into the boot image or the RAM-disk image, or loaded by a path that needs no USB
  [hypothesis].
- **Development loop.** Kernel debugging needs two machines and a debug channel; a bug in a
  host-controller driver can take the very device the debugger or the storage depends on down with
  it [hypothesis].
- **Licence rule.** No Microsoft code, no analysis of Microsoft binaries, no copying from Linux,
  KVM, m1n1 or NTASP; write from specifications and keep provenance [verified: ADR-0005 and
  `CLAUDE.md` code conventions; `docs/adr/draft-el2-license.md` for the GPL concern]. The Windows
  Driver Kit's public documentation would be read as documentation only, and any sample code stays
  out [hypothesis: a policy reading of the rules, to confirm with Marco before any start].

## 5. Prerequisites before anyone starts
A stable Windows desktop on the M1; working storage that does not depend on the USB driver being
developed; and a debug channel. The current routes, bypass first and then the AC64 low window if
Marco chooses it, are the stepping stones: they are what would give a Windows with working USB (and
so a way to install, update and debug a driver) before a custom driver exists [hypothesis].

## 6. Relation to current decisions
This note does not change `docs/adr/draft-usb-dma-route.md` (bypass first, translation as fallback).
The AC64 window note (`re/usb-dma-ac64-window.md` on `marco/m3a-night1`) is the interim route Marco
prefers over route (b) as written [verified: AC64 section 1, "Marco's stance"; it is an idea, not a
decision].

## 7. Open questions
- Does Windows allow a replacement host-controller driver to bind to a controller that inbox USBXHCI
  would otherwise claim, and under which signing conditions?
- Is a UCX-style (vendor controller) model enough for an xHCI-compatible DWC3 behind a DART, or is a
  full replacement of the xHCI function needed?
- Can the driver program the DART at all, or is the lock bit (CONFIG bit 15) set on the controller,
  which would make the whole idea moot [verified: ADR-DMA Decision 4 for the lock-bit risk; the real
  state awaits the G1 readings]?
- Where does the driver get the DART PTE format, which is still unread publicly [verified: AC64 U3,
  HF-34 stays an assumption]?
- Would the maintenance cost (tracking Windows updates, signing) outweigh the benefit compared with
  the AC64 low window?
