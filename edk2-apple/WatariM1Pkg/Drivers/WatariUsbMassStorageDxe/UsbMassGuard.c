/** @file
  Watari Boot, watari-usb U-32b: the glue between this guarded copy of UsbMassStorageDxe and the guard core (WatariUsbGuardCore).
  Not part of the upstream driver. Classification uses raw READ commands only (UsbBootReadWriteBlocks with Write = FALSE); the one
  write command in the whole driver is the Write callback below, reachable only through WgcUnitWrite.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "UsbMass.h"
#include "UsbMassImpl.h"

STATIC_ASSERT (sizeof (WATARI_USB_DISK_IDENT) == sizeof (WGC_IDENT), "ident layout");

STATIC
int
GuardRead (
  IN VOID    *Ctx,
  IN UINT64  Lba,
  IN UINT32  Count,
  OUT VOID   *Buf
  )
{
  USB_MASS_DEVICE  *UsbMass = (USB_MASS_DEVICE *)Ctx;
  EFI_STATUS       Status;

  if (UsbMass->Cdb16Byte) {
    Status = UsbBootReadWriteBlocks16 (UsbMass, FALSE, Lba, Count, Buf);
  } else {
    Status = UsbBootReadWriteBlocks (UsbMass, FALSE, (UINT32)Lba, Count, Buf);
  }

  return EFI_ERROR (Status) ? 1 : 0;
}

/* The only call of the WRITE command in this driver. */
STATIC
int
GuardRawWrite (
  IN VOID        *Ctx,
  IN UINT64      Lba,
  IN UINT32      Count,
  IN CONST VOID  *Buf
  )
{
  USB_MASS_DEVICE  *UsbMass = (USB_MASS_DEVICE *)Ctx;
  EFI_STATUS       Status;

  if (UsbMass->Cdb16Byte) {
    Status = UsbBootReadWriteBlocks16 (UsbMass, TRUE, Lba, Count, (VOID *)Buf);
  } else {
    Status = UsbBootReadWriteBlocks (UsbMass, TRUE, (UINT32)Lba, Count, (VOID *)Buf);
  }

  return EFI_ERROR (Status) ? 1 : 0;
}

STATIC
int
GuardApproval (
  IN VOID              *Ctx,
  IN CONST WGC_IDENT   *Ident
  )
{
  WATARI_USB_DISK_GUARD_PROTOCOL  *G = (WATARI_USB_DISK_GUARD_PROTOCOL *)Ctx;

  return G->IsApproved (G, (CONST WATARI_USB_DISK_IDENT *)Ident) ? 1 : 0;
}

STATIC
VOID
GuardRevoke (
  IN VOID              *Ctx,
  IN CONST WGC_IDENT   *Ident
  )
{
  WATARI_USB_DISK_GUARD_PROTOCOL  *G = (WATARI_USB_DISK_GUARD_PROTOCOL *)Ctx;

  G->Revoke (G, (CONST WATARI_USB_DISK_IDENT *)Ident);
}

/**
  Classify the unit and report the result to the guard. TRUE only for an approved unit: the caller installs Block I/O only then.
**/
BOOLEAN
UsbMassGuardClassify (
  IN USB_MASS_DEVICE            *UsbMass,
  IN EFI_DEVICE_PATH_PROTOCOL   *UnitPath
  )
{
  WATARI_USB_DISK_GUARD_PROTOCOL  *G = NULL;
  WDC_WORK                        *Work;
  WATARI_DISK_VERDICT             V = DiskUnreadable;
  UINTN                           PathLen;
  BOOLEAN                         Ok;

  ZeroMem (&UsbMass->GuardUnit, sizeof (UsbMass->GuardUnit));
  if (EFI_ERROR (gBS->LocateProtocol (&gWatariUsbDiskGuardProtocolGuid, NULL, (VOID **)&G)) || (G == NULL) || (UnitPath == NULL)) {
    return FALSE;   // no guard, no Block I/O
  }

  if (!UsbMass->BlockIoMedia.MediaPresent || (UsbMass->BlockIoMedia.BlockSize != WDC_SECTOR_SIZE)) {
    G->ReportUnit (G, UnitPath, FALSE, NULL);
    return FALSE;
  }

  Work = AllocateZeroPool (sizeof (WDC_WORK));
  if (Work == NULL) {
    G->ReportUnit (G, UnitPath, FALSE, NULL);
    return FALSE;
  }

  PathLen = GetDevicePathSize (UnitPath) - sizeof (EFI_DEVICE_PATH_PROTOCOL);   // up to the end node
  V       = WgcUnitInit (
              &UsbMass->GuardUnit,
              GuardRead,
              GuardRawWrite,
              UsbMass,
              UsbMass->BlockIoMedia.LastBlock + 1,
              UsbMass->BlockIoMedia.BlockSize,
              (CONST UINT8 *)UnitPath,
              (UINT32)PathLen,
              GuardApproval,
              GuardRevoke,
              G,
              Work
              );
  FreePool (Work);

  Ok = (V == DiskApproved) && WgcUnitMayExpose (&UsbMass->GuardUnit);
  G->ReportUnit (G, UnitPath, Ok, Ok ? (CONST WATARI_USB_DISK_IDENT *)&UsbMass->GuardUnit.Ident : NULL);
  DEBUG ((DEBUG_INFO, "UsbMassGuardClassify: %a (%a)\n", WatariDiskVerdictName (V), WatariDiskReasonName (UsbMass->GuardUnit.Reason)));
  return Ok;
}

EFI_STATUS
UsbMassGuardWrite (
  IN USB_MASS_DEVICE  *UsbMass,
  IN EFI_LBA          Lba,
  IN UINTN            TotalBlock,
  IN VOID             *Buffer
  )
{
  if (TotalBlock > MAX_UINT32) {
    return EFI_INVALID_PARAMETER;
  }

  switch (WgcUnitWrite (&UsbMass->GuardUnit, UsbMass->BlockIoMedia.LastBlock + 1, UsbMass->BlockIoMedia.BlockSize, Lba, (UINT32)TotalBlock, Buffer)) {
    case WgcWriteOk:
      return EFI_SUCCESS;
    case WgcWriteBadRange:
      return EFI_INVALID_PARAMETER;
    case WgcWriteDeviceError:
      return EFI_DEVICE_ERROR;
    default:
      return EFI_WRITE_PROTECTED;
  }
}
