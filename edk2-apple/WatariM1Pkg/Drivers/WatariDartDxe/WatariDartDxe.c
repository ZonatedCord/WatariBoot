/** @file
  Watari Boot, watari-usb G5-FR-7: WatariDartDxe (the `--usbboot` DART bypass + DWC3 host init + xHCI registration).

  --usbboot FLAVOUR ONLY (-D WATARI_M1_USBBOOT=TRUE). At entry, and only when the layer's /watari-usb node says `watari,mode` = "dma":
  DART verdict (read only) -> DWC3 host init (no xHCI register written) -> AC64 check -> DART bypass on both instances -> xHCI window
  registered as a NonDiscoverable device. Then EDK2's XhciDxe sets USBCMD.R/S (this module never does), UsbBusDxe enumerates, and the guarded
  mass-storage driver exposes only disks the guard approved. At ExitBootServices XhciDxe halts the controller (it does not reset it) [verified:
  G5-ARCHITECTURE 4, XhciDxe/Xhci.c]; this module adds nothing there. The DART bypass stays set for Windows.

  Safety: no storage access of any kind here (no Block I/O, no SCSI, no write path); in every other mode nothing is touched and no xHCI is
  registered, so XhciDxe never binds. The gate token (`wel2.usb=dma` only with `gate=G5`) is enforced by the layer, which is what produces
  the node; the node carries no gate field, so this module cannot and does not check it [verified: WatariUsbPlatformLib.h WATARI_USB_NODE].
  Output goes to the debug console only (no panel: the boot manager paints the screen in this flavour).

  Design: docs/design/watari-usb/G5-PRD.md FR-7, G5-ARCHITECTURE.md.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>

#include <Library/DebugLib.h>
#include <Library/WatariUsbPlatformLib.h>
#include <Library/WatariUsbDmaBringupLib.h>

STATIC
VOID
EFIAPI
EmitLine (
  IN CONST CHAR8  *Text
  )
{
  DEBUG ((DEBUG_ERROR, "%a\n", Text));
}

EFI_STATUS
EFIAPI
WatariDartEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS          Status;
  WATARI_USB_NODE     Node;
  WATARI_DMA_BRINGUP  Bring;

  Status = WatariUsbGetNode (&Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: g5 nothing to do (node %r)\n", Status));
    return EFI_SUCCESS;
  }

  Status = WatariDmaBringUp ("g5", &Node, EmitLine, &Bring);
  DEBUG ((DEBUG_ERROR, "USB: g5 bring-up %r, xhci %a\n", Status, Bring.Registered ? "registered" : "not registered"));
  return EFI_SUCCESS;
}
