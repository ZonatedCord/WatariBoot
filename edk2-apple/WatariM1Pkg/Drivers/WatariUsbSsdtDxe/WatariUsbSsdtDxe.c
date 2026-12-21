/** @file
  Watari Boot, watari-usb G5 U-40: WatariUsbSsdtDxe. At EndOfDxe it installs the xHCI SSDT only when the disk guard's approved protocol exists and its
  StillApproved says yes; no approval, no table (a log line says which). _CID and _CCA are BUILD INPUTS (WATARI_USB_CID, WATARI_USB_CCA, from
  -D WATARI_M1_USB_CID / WATARI_M1_USB_CCA of tools/build-edk2-m1.sh): this file does not compile without them.
  Not yet gated on a bring-up result: the xHCI ready protocol does not exist yet (hypothesis: the approval itself proves the controller enumerated the disk;
  the ready gate is added with the DWC3 driver's protocol).
  Design: docs/design/watari-usb/G5-ARCHITECTURE.md 2.3, 4.1; DESIGN-IN-THE-SMALL 3.4.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/AcpiTable.h>
#include <Protocol/WatariUsbDiskGuard.h>
#include <Guid/EventGroup.h>

#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include "WatariUsbSsdtCore.h"

#ifndef WATARI_USB_CID
#error "WATARI_USB_CID is a required build input (WUS_CID_PNP0D10 or WUS_CID_PNP0D15)"
#endif
#ifndef WATARI_USB_CCA
#error "WATARI_USB_CCA is a required build input (0 or 1)"
#endif

STATIC
VOID
EFIAPI
OnEndOfDxe (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                         Status;
  WATARI_USB_DISK_APPROVED_PROTOCOL  *Approved;
  EFI_ACPI_TABLE_PROTOCOL            *AcpiTable;
  UINT8                              Table[WUS_SSDT_LEN];
  unsigned long                      Len;
  UINTN                              Key;
  WUS_DECISION                       Decision;

  gBS->CloseEvent (Event);

  Approved = NULL;
  Status   = gBS->LocateProtocol (&gWatariUsbDiskApprovedProtocolGuid, NULL, (VOID **)&Approved);
  if (EFI_ERROR (Status)) {
    Approved = NULL;
  }

  Decision = WusDecide (Approved != NULL, (Approved != NULL) && (Approved->StillApproved != NULL) && Approved->StillApproved (Approved));
  if (Decision == WusSkipNoApproval) {
    DEBUG ((DEBUG_INFO, "USB: ssdt skipped (no approved disk)\n"));
    return;
  }

  if (Decision == WusSkipRevoked) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt skipped (approval revoked)\n"));
    return;
  }

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiTable);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt skipped (no ACPI table protocol: %r)\n", Status));
    return;
  }

  Len = 0;
  if (WusBuildSsdt (WATARI_USB_CID, WATARI_USB_CCA, Table, sizeof (Table), &Len) != 0) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt build FAIL\n"));
    return;
  }

  Key    = 0;
  Status = AcpiTable->InstallAcpiTable (AcpiTable, Table, (UINTN)Len, &Key);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt install FAIL %r\n", Status));
    return;
  }

  DEBUG ((DEBUG_INFO, "USB: ssdt installed (%u bytes, _CID 0x%x, _CCA %u)\n", (UINT32)Len, (UINT32)WATARI_USB_CID, (UINT32)WATARI_USB_CCA));
}

EFI_STATUS
EFIAPI
WatariUsbSsdtEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;

  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnEndOfDxe, NULL, &gEfiEndOfDxeEventGroupGuid, &Event);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt driver: CreateEventEx FAIL %r\n", Status));
  }

  return EFI_SUCCESS;                           /* never block the boot */
}
