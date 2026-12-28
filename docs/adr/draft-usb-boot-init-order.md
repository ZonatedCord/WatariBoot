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
