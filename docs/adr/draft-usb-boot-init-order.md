<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): DWC3 init order of the `--usbboot` firmware (issue 125, F-56)

Status: proposed.

## Context
On the M1 on 2026-12-27 the ladder's rung A (the U-Boot order) saw devices on `PORT0`; G2 with the default order saw none [verified: `docs/sessions/2026-12-27-marco-01.md`]. The cause is not isolated (F-56). The Windows path (`WatariDartDxe`) still used the default order.

## Decision
The order is an explicit build setting of `tools/build-edk2-m1.sh --usbboot`: `WATARI_M1_USB_ORDER=uboot` (default) or `g2`, recorded as `usb_order=` in the firmware manifest, checked against the compiled driver, shown by the loader in its plan output and by the driver on screen. The G2, G3 read-only and ladder flavours are unchanged (`WUH_PROFILE_DEFAULT`, or the rung's own profile).

The layer and the loader need no new condition: a `usbboot=1` bundle already carries the G3 test layer and runs with `--usb dma --gate G5` (issue 114); every other build still refuses `wel2.usb=dma`.

## Consequences
- What the U-Boot order leaves behind (`SUSPHY` bits as found, PHY soft reset done) has been seen to work only until EDK2's own xHCI reset; after Windows' reset it is a [hypothesis].
- QEMU does not tell the two orders apart in behaviour: only the list of registers written differs. `g2` stays available to compare on the M1.

## Also here: the controller that Windows gets
The m1n1 proxy uses controller 0 on this M1 [verified: G1 of 2026-12-27], so the USB disk is on controller 1. Before this change the layer published GSIV 809 for both controllers and the SSDT described controller 0 only, so Windows would have been pointed at a controller nobody had initialised. Now the layer publishes 809 (AIC 777) or 889 (AIC 857), and `WatariUsbSsdtDxe` builds the table of the controller in the `/watari-usb` node, or no table when ctl, base and GSIV do not agree. Checked on the host against iasl; never run on hardware.

## Guards around the reset, and port power
- With the U-Boot order the Windows path now refuses to reset a controller that is neither halted nor in device mode with Run/Stop = 0, as ladder rung A does (`WuhResetAllowed`).
- Root ports are powered after EDK2's `HCRST` and Run, from a notify on `EFI_USB2_HC_PROTOCOL`, the point where rung A does it; EDK2's `XhciDxe` never writes `PORTSC.PP` itself. Windows' own reset comes later: that its USB stack powers the ports again is a [hypothesis].

## `_CID` and `_CCA` for the M1 test build
Decided by the lead (2026-12-28) for the test build only: `_CID=PNP0D10`, `_CCA=1`. Q-3 and Q-4 stay open for an install run, so the manifest still says `usb_inputs=placeholder`.
- Evidence: PNP0D10 is the design default; on 2026-12-27 rung A, with the layer's default `coherent` DMA type, enumerated devices and read the same 64 MiB three times with equal hashes [verified: `docs/sessions/2026-12-27-marco-01.md`].
- Not evidence: equal hashes of repeated reads do not show that the data matches the stick, so they do not prove coherent DMA [hypothesis]. Asahi's `t8103.dtsi` does not mark the DWC3 nodes `dma-coherent` [verified: `re/usb-route.md` 1.2].
- Risk: a wrong `_CCA` corrupts data silently, on reads and writes, with no error from Windows.
- Condition: **before Windows uses the stick on the day, record the coherency line with a patterned stick** (known content written on a Mac, read by the firmware, compared with that content).
- Check: `WatariUsbSsdtDxe` installs no table when `_CCA` disagrees with `watari,dma-type`.

## What the bench does not show
The QEMU model raises AIC 857 for controller 1 (patch 0016), but no bench guest enables the xHCI interrupt (EDK2 polls), so delivery of GSIV 889 to a guest is not proven.
