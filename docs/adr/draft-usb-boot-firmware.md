<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): A boot firmware flavour with the EDK2 USB stack

- Date: 2026-12-14 · Status: **proposed**. Number assigned at merge. Design: `docs/design/watari-usb/G5-*.md`. Amends point 7 of `draft-usb-bringup-location.md` for gate G5 only.

## Context
`draft-usb-bringup-location.md` keeps EDK2's stock xHCI and USB stack in test builds and forbids it in production. Booting from a USB disk needs firmware Block I/O for the EFI system partition and the Windows partition [verified: Microsoft Learn, UEFI requirements, "Local storage boot"].

## Decision (proposed)
1. A third flavour, `--usbboot`, adds `NonDiscoverablePciDeviceDxe`, `XhciDxe`, `UsbBusDxe`, `UsbMassStorageDxe` (no keyboard driver), the bring-up drivers, the SSDT driver and the disk guard.
2. The default production build does not change; build checks and a negative test keep it so.
3. The DMA type given to EDK2 is the measured one; the controller must report 64-bit addressing, otherwise the flavour stops (no RAM below 4 GiB to bounce through) [verified: EDK2 `NonDiscoverablePciDeviceIo.c`].
4. At `ExitBootServices` `XhciDxe` halts the controller [verified: EDK2 `XhciDxe/Xhci.c`]; DART bypass and DWC3 host role are deliberately left in place for Windows.

## Consequences
- One more firmware artifact; more EDK2 code in the guest, none in the layer.
- UAS devices are read through BOT by the firmware.
- The guard becomes part of the only path that exposes USB storage to Windows in this flavour.

## Alternatives
- **Boot manager and BCD on the RAM disk, Windows partition on USB:** `winload` still reads through firmware Block I/O [hypothesis], so it needs the same stack and adds a second source of truth.
- **Put the stack in every build:** removes the guarantee that ordinary firmware cannot touch USB storage.
- **A custom minimal mass-storage driver:** new code where a tested one exists.
