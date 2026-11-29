<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Where the USB bring-up lives: EDK2 DXE drivers, stage-2 windows by mode

- Date: 2026-11-29 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-usb/`.
- Context documents: `re/m3b-usb-display-windows.md` section 5 (options A to D), `re/usb-route.md` 5(d) and 6, `docs/adr/draft-plan-b-el2-layer.md`, `docs/adr/draft-edk2-m1-platform.md`.
- **This ADR does not approve any hardware write.** It decides where code lives and how the gates are enforced.

## Context
Windows' inbox xHCI driver cannot do the DWC3 glue (host-mode switch, core reset, PHY pipe, DART). Something between m1n1 and Windows must. m3b-usb section 5 listed four places: the host Mac before hand-over (not viable: m1n1's tail resets DWC3 and rewrites the DART afterwards), inside the layer, an EDK2 DXE driver, or an m1n1 payload. The project rule allows only vGIC, PSCI, timer, IPI at EL2 [verified: R: `CLAUDE.md`]. The stack is already fixed: C11 freestanding for the layer, EDK2 `edk2-stable202608` with CLANGDWARF for the firmware, Python 3 for tools [verified: R: `CLAUDE.md`]; this ADR is the stack decision for this subsystem and chooses nothing new.

## Decision (proposed)
1. **The bring-up is native in the guest, as EDK2 DXE drivers** (option C): `WatariDartDxe`, `WatariDwc3HostDxe`, `WatariUsbSsdtDxe`, plus a small library. BSD-2-Clause-Patent for EDK2 modules, MIT elsewhere; written from specifications and public facts, not copied from Linux/Asahi (GPL-2.0), m1n1 >= 2.0 (GPL-2.0-or-later), KVM or NTASP [verified: R: `CLAUDE.md` code conventions, `docs/adr/draft-el2-license.md`].
2. **The layer only maps windows.** A declarative table in `el2/boot/usb_windows.c` maps the DWC3 and DART MMIO into guest stage 2 as **passthrough Device-nGnRnE** mappings, not traps, and writes a `/watari-usb` node into the guest FDT. Default mode `off`: nothing changes.
3. **The gates are enforced by stage-2 permissions, not only by trust.** Mode `probe`: all windows read-only; `host`: DWC3 read-write, DART read-only; `dma`: DART read-write. A write the mode does not allow faults to the layer's existing fault log. The loader additionally refuses a write mode without `--gate G2|G3`. Two independent checks, plus Marco's approval.
4. **The measurement day needs no new firmware.** Read-only state is read from the host Mac over the m1n1 proxy (`ehw3.py`), as `ehw0`/`ehw2` did [verified: R: `docs/STATUS.md` E-HW0], with PMGR power state read first.
5. **Not in the layer:** PHY, PD controller (I2C), PMGR, DART programming, interrupt emulation of the DWC3. **Interrupts:** AIC 777 is forwarded as level vSPI 809 by the existing machinery; 778-780, 736 and 781 stay denied [verified: R: `el2/vgic/intr_map.c`].
6. **Windows window shape:** the SSDT `_CRS` has only the first 0x8000 bytes, so Windows does not address the DWC3 globals or the Apple vendor block. An optional release call `WEL2_USB_RELEASE` (a vendor hypercall, next free id after `0xC6000005` [verified: R: `el2/include/wel2_hvc.h`: ids up to 0xC6000005 are used, later ids not re-read]) could shrink the mapping at ExitBootServices; **off by default** (option R), added only if G3/G4 give a reason.
7. **EDK2's stock xHCI/USB stack is a test-build feature** (`-D WATARI_M1_USB=TRUE`), a separate firmware file. The production build keeps the build check that forbids `Xhci`/`Usb` modules [verified: R: `tools/build-edk2-m1.sh` check 2]; the test build uses another check set.

## Consequences
- The layer grows by one table and a loop (under 200 lines [hypothesis]) and stays a minimal layer.
- The guest owns the DMA master and the DART: the isolation consequence is in `draft-usb-bypass-isolation.md`.
- A stage-2 window of four DWC3 granules is wider than what Windows needs; the release call is the optional cure.
- ATC PHY writes (tier 2 windows) are an additional per-window ADR if G2 shows they are needed.

## Alternatives
- **Inside the layer (option B):** adds a driver stack (PD, PHY, DWC3, DART) to EL2 and contradicts the allowed architecture. Rejected unless Marco prefers not to expose DART/PHY to the guest at all.
- **m1n1 payload before the layer (option D):** needs a custom m1n1 build or payload ordering not examined [hypothesis]; moves the code out of both but into an unaudited place.
- **Trap-and-emulate the DWC3 in the layer:** an EL2 emulator in the DMA path; no isolation gain; rejected.
- **Stage-2 windows all read-write, gates by process only:** simpler, but a driver bug could write where no gate allows; rejected, the read-only mapping costs nothing.
