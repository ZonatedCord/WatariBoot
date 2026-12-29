/** @file
  Watari Boot, watari-usb G5 U-40: WatariUsbSsdtDxe. When the disk guard installs the approved protocol (Guard->Decide(), after EndOfDxe) it installs the xHCI SSDT only when the disk guard's approved protocol exists and its
  StillApproved says yes; no approval, no table (a log line says which). _CID and _CCA are BUILD INPUTS (WATARI_USB_CID, WATARI_USB_CCA, from
  -D WATARI_M1_USB_CID / WATARI_M1_USB_CCA of tools/build-edk2-m1.sh): this file does not compile without them.
  A static one-shot state prevents a second table. Not yet gated on a bring-up result: the xHCI ready protocol does not exist yet (hypothesis: the approval itself proves the controller enumerated the disk;
  the ready gate is added with the DWC3 driver's protocol).
  Design: docs/design/watari-usb/G5-ARCHITECTURE.md 2.3, 4.1; DESIGN-IN-THE-SMALL 3.4.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/AcpiTable.h>
#include <Protocol/FdtClient.h>
#include <Protocol/WatariUsbDiskGuard.h>
#include <Guid/EventGroup.h>

#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Library/WatariUsbPlatformLib.h>

#include "WatariUsbSsdtCore.h"

#ifndef WATARI_USB_CID
#error "WATARI_USB_CID is a required build input (WUS_CID_PNP0D10 or WUS_CID_PNP0D15)"
#endif
#ifndef WATARI_USB_CCA
#error "WATARI_USB_CCA is a required build input (0 or 1)"
#endif

STATIC WUS_STATE  mState;
STATIC EFI_EVENT  mNotifyEvent;

/* Ordering note: this notify runs synchronously inside the guard's InstallProtocolInterface (Decide restores the TPL before installing), i.e. before
   the guard sets mApprovedInstalled. That is safe because StillApproved reads only the guard state and the protocol fields are filled before the install.
   That the notify really fires there is still to be seen on the bench (U-39).
   Runs when gWatariUsbDiskApprovedProtocolGuid is installed (by Guard->Decide(), after EndOfDxe, from the boot manager's WbsAskGuard) and once at
   entry in case it already exists. No protocol yet: silent return. */
STATIC
VOID
EFIAPI
OnApproved (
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
  WATARI_USB_NODE                    Node;
  FDT_CLIENT_PROTOCOL                *FdtClient;
  INT32                              FdtNode;
  CONST VOID                         *DmaType;
  UINT32                             Size;

  Approved = NULL;
  Status   = gBS->LocateProtocol (&gWatariUsbDiskApprovedProtocolGuid, NULL, (VOID **)&Approved);
  if (EFI_ERROR (Status) || (Approved == NULL)) {
    return;
  }

  Decision = WusOnApproval (&mState, 1, (Approved->StillApproved != NULL) && Approved->StillApproved (Approved));
  if (Decision == WusSkipAlready) {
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

  //
  // The table describes the controller the layer gave the firmware (watari,ctl), never a fixed one: a node that does not match is no table.
  //
  if (EFI_ERROR (WatariUsbGetNode (&Node)) || !WusCheckNode (Node.Ctl, Node.Dwc3Base, Node.Gsiv)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt skipped (no usable /watari-usb node)\n"));
    return;
  }

  //
  // _CCA is a build input, the DMA type the layer's: they must say the same, or Windows would do DMA the wrong way, silently.
  //
  DmaType = NULL;
  Size    = 0;
  if (!EFI_ERROR (gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient)) &&
      !EFI_ERROR (FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &FdtNode)) &&
      EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,dma-type", &DmaType, &Size)))
  {
    DmaType = NULL;
  }

  if (!WusCcaMatches (WATARI_USB_CCA, DmaType, Size)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt skipped (_CCA %u does not match watari,dma-type)\n", (UINT32)WATARI_USB_CCA));
    AsciiPrint ("USB: ssdt FAIL _CCA %u does not match the layer's dma-type: Windows gets no USB\n", (UINT32)WATARI_USB_CCA);
    return;
  }

  Len = 0;
  if (WusBuildSsdt (Node.Ctl, WATARI_USB_CID, WATARI_USB_CCA, Table, sizeof (Table), &Len) != 0) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt build FAIL\n"));
    return;
  }

  Key    = 0;
  Status = AcpiTable->InstallAcpiTable (AcpiTable, Table, (UINTN)Len, &Key);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt install FAIL %r\n", Status));
    return;
  }

  AsciiPrint ("USB: ssdt installed for Windows (ctl %u, PNP0D%x)\n", Node.Ctl, (UINT32)WATARI_USB_CID);
  WusMarkInstalled (&mState);
  if (mNotifyEvent != NULL) {
    gBS->CloseEvent (mNotifyEvent);             /* one table only: stop listening */
    mNotifyEvent = NULL;
  }

  DEBUG ((DEBUG_INFO, "USB: ssdt installed (%u bytes, ctl %u, _HID PNP0D%x, _CCA %u)\n", (UINT32)Len, Node.Ctl, (UINT32)WATARI_USB_CID, (UINT32)WATARI_USB_CCA));
}

EFI_STATUS
EFIAPI
WatariUsbSsdtEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  VOID  *Registration;

  mNotifyEvent = EfiCreateProtocolNotifyEvent (&gWatariUsbDiskApprovedProtocolGuid, TPL_CALLBACK, OnApproved, NULL, &Registration);
  if (mNotifyEvent == NULL) {
    DEBUG ((DEBUG_ERROR, "USB: ssdt driver: protocol notify FAIL (no table will be installed)\n"));
  } else {
    DEBUG ((DEBUG_INFO, "USB: ssdt waiting for a disk approval\n"));
  }

  OnApproved (NULL, NULL);                      /* the protocol may already exist */
  return EFI_SUCCESS;                           /* never block the boot */
}
