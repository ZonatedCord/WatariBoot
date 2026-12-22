/** @file
  Watari Boot, watari-usb U-38: the EDK2 part of the write proof (gate G5a). TEST BUILD ONLY. All decisions, the pattern, the range
  check and the printed lines are in WatariUsbWriteTestCore.c (host-tested); this file finds the Block I/O of the approved disk and
  gives the core its callbacks. Writes go through EFI_BLOCK_IO_PROTOCOL.WriteBlocks of the guarded mass-storage driver, so the
  unit gate (identity re-checked before every write) applies on top of the core's own range check.
  No SYNCHRONIZE CACHE is sent (the mass-storage driver has none): the disk must stay powered for a while after the last line
  before power-off [hypothesis: a stick's volatile cache].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/BlockIo.h>
#include <Protocol/DevicePath.h>
#include <Protocol/WatariUsbDiskGuard.h>
#include <Protocol/WatariUsbWriteTest.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include "WatariUsbWriteTestCore.h"

#if !defined (WATARI_USBWRITE_MIB)
#error "WATARI_USBWRITE_MIB comes from the DSC (tools/build-edk2-m1.sh --usbwrite)"
#endif

typedef struct {
  EFI_BLOCK_IO_PROTOCOL                *BlockIo;
  WATARI_USB_DISK_APPROVED_PROTOCOL    *Approved;
} TARGET_DISK;

STATIC
int
TdRead (
  VOID    *Ctx,
  UINT64  Lba,
  UINT32  Count,
  VOID    *Buf
  )
{
  TARGET_DISK  *T = Ctx;

  return EFI_ERROR (T->BlockIo->ReadBlocks (T->BlockIo, T->BlockIo->Media->MediaId, Lba, (UINTN)Count * WWT_SECTOR, Buf));
}

STATIC
int
TdWrite (
  VOID        *Ctx,
  UINT64      Lba,
  UINT32      Count,
  CONST VOID  *Buf
  )
{
  TARGET_DISK  *T = Ctx;

  return EFI_ERROR (T->BlockIo->WriteBlocks (T->BlockIo, T->BlockIo->Media->MediaId, Lba, (UINTN)Count * WWT_SECTOR, (VOID *)Buf));
}

STATIC
int
TdApproved (
  VOID  *Ctx
  )
{
  TARGET_DISK  *T = Ctx;

  return T->Approved->StillApproved (T->Approved);
}

STATIC
VOID
TdWriteBack (
  VOID    *Ctx,
  VOID    *Buf,
  UINT32  Bytes
  )
{
  WriteBackDataCacheRange (Buf, Bytes);
}

STATIC
VOID
TdInvalidate (
  VOID    *Ctx,
  VOID    *Buf,
  UINT32  Bytes
  )
{
  InvalidateDataCacheRange (Buf, Bytes);
}

STATIC
VOID
TdFence (
  VOID  *Ctx
  )
{
  MemoryFence ();
}

STATIC
VOID
TdPrint (
  VOID        *Ctx,
  CONST CHAR8  *Line
  )
{
  AsciiPrint ("%a\n", Line);
}

//
// The whole-disk Block I/O of exactly the approved unit: not a logical partition, and its device path is the approved one.
//
STATIC
EFI_BLOCK_IO_PROTOCOL *
FindApprovedBlockIo (
  CONST WATARI_USB_DISK_IDENT  *Ident
  )
{
  EFI_HANDLE                *Handles = NULL;
  UINTN                     N = 0, I, Hits = 0;
  EFI_BLOCK_IO_PROTOCOL     *BlockIo, *Found = NULL;
  EFI_DEVICE_PATH_PROTOCOL  *Path;

  if ((Ident->PathLen == 0) || (Ident->PathLen > WATARI_USB_DISK_PATH_MAX) ||
      EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid, NULL, &N, &Handles)))
  {
    return NULL;
  }

  for (I = 0; I < N; I++) {
    Path = DevicePathFromHandle (Handles[I]);
    if ((Path == NULL) || (GetDevicePathSize (Path) != (UINTN)Ident->PathLen + sizeof (EFI_DEVICE_PATH_PROTOCOL)) ||
        (CompareMem (Path, Ident->Path, Ident->PathLen) != 0) ||
        EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiBlockIoProtocolGuid, (VOID **)&BlockIo)) ||
        BlockIo->Media->LogicalPartition || !BlockIo->Media->MediaPresent || (BlockIo->Media->BlockSize != WWT_SECTOR) ||
        (BlockIo->Media->LastBlock + 1 != Ident->TotalLba) || (BlockIo->Media->IoAlign > EFI_PAGE_SIZE))
    {
      continue;
    }

    Found = BlockIo;
    Hits++;
  }

  FreePool (Handles);
  return (Hits == 1) ? Found : NULL;
}

STATIC
VOID
EFIAPI
Run (
  VOID
  )
{
  TARGET_DISK  Disk;
  WWT_IO       Io = { &Disk, TdRead, TdWrite, TdApproved, TdWriteBack, TdInvalidate, TdFence, TdPrint };
  WWT_REPORT   Report;
  UINT8        *Chunk, *Expect, *Entries;

  gBS->SetWatchdogTimer (0, 0, 0, NULL);   // 1 GiB at USB 2 speed takes minutes
  AsciiPrint ("USBWT: WATARI USB G5a WRITE TEST (writes only inside WATARI-SCRATCH), size limit %d MiB\n", WATARI_USBWRITE_MIB);
  if (EFI_ERROR (gBS->LocateProtocol (&gWatariUsbDiskApprovedProtocolGuid, NULL, (VOID **)&Disk.Approved)) ||
      !Disk.Approved->StillApproved (Disk.Approved))
  {
    AsciiPrint ("USBWT: REFUSED (no approved disk): nothing written\n");
    return;
  }

  Disk.BlockIo = FindApprovedBlockIo (&Disk.Approved->Ident);
  if (Disk.BlockIo == NULL) {
    AsciiPrint ("USBWT: REFUSED (no Block I/O of the approved disk): nothing written\n");
    return;
  }

  Chunk   = AllocatePages (EFI_SIZE_TO_PAGES (WWT_CHUNK_BYTES));
  Expect  = AllocatePages (EFI_SIZE_TO_PAGES (WWT_CHUNK_BYTES));
  Entries = AllocatePages (EFI_SIZE_TO_PAGES (WWT_ENTRY_BYTES));
  if ((Chunk == NULL) || (Expect == NULL) || (Entries == NULL)) {
    AsciiPrint ("USBWT: REFUSED (out of memory): nothing written\n");
  } else {
    WwtRun (
      &Io,
      Disk.BlockIo->Media->LastBlock + 1,
      Disk.BlockIo->Media->BlockSize,
      (UINT64)WATARI_USBWRITE_MIB * 2048u,
      WwtMixSeed (GetPerformanceCounter (), Disk.Approved->Ident.DiskGuid),   // per run: the counter and the disk GUID
      Chunk,
      Expect,
      Entries,
      &Report
      );
    Disk.BlockIo->FlushBlocks (Disk.BlockIo);
  }

  if (Chunk != NULL) {
    FreePages (Chunk, EFI_SIZE_TO_PAGES (WWT_CHUNK_BYTES));
  }

  if (Expect != NULL) {
    FreePages (Expect, EFI_SIZE_TO_PAGES (WWT_CHUNK_BYTES));
  }

  if (Entries != NULL) {
    FreePages (Entries, EFI_SIZE_TO_PAGES (WWT_ENTRY_BYTES));
  }
}

STATIC WATARI_USB_WRITE_TEST_PROTOCOL  mTest = { Run };

EFI_STATUS
EFIAPI
WatariUsbWriteTestEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_HANDLE  Handle = NULL;

  return gBS->InstallProtocolInterface (&Handle, &gWatariUsbWriteTestProtocolGuid, EFI_NATIVE_INTERFACE, &mTest);
}
