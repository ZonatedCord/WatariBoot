/** @file
  Watari Boot, watari-usb gate G1b: the READ-ONLY USB probe reader. See WatariUsbProbeDxe.inf and WatariUsbProbeCore.h.

  Steps:
    1. find /watari-usb (compatible "watari,usb-host") in the guest FDT; no node: print nothing but one debug line, return;
    2. mode must be "probe": any other value means a later gate's layer and this driver refuses to run (it only reads);
    3. for every window in `reg` (names in `reg-names`): make the range device memory for EDK2's own MMU (GCD
       AddMemorySpace + SetMemorySpaceAttributes UC) and mark the window Present for the core;
    4. WupProbe(): the reads, the DART verdict;
    5. print the lines through DEBUG (the hypercall console: the layer's log and the panel ticker) at once, and through Print()
       at ReadyToBoot (the screen), then hold ~20 s so that the photo can be taken before the self-test paints over the screen.
       F-46: the console paths all end on the layer's one-row ticker, which the next console line wipes; so the result is also
       painted as a block straight into the bottom rows of the GOP framebuffer and repainted ten times a second for the whole hold.
  The stage-2 map under EDK2 is read-only: a write here would halt the layer (it never happens: the core has no write path).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Protocol/FdtClient.h>
#include <Protocol/GraphicsOutput.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include "WatariUsbProbeCore.h"
#include "WatariUsbProbeBlock.h"

#define WATARI_USB_NODE   "watari,usb-host"
#define MAX_LINES         16
#define LINE_SIZE         80
#define HOLD_SECONDS      20
#define TICKS_PER_SECOND  10                  /* the result block is repainted this often during the hold */
#define BLOCK_MAX_SCALE   3

STATIC CHAR8     mLines[MAX_LINES][LINE_SIZE];
STATIC UINTN     mNumLines;
STATIC EFI_EVENT mReadyToBootEvent;

STATIC
UINT32
ReadBe32 (
  IN CONST UINT32  *P
  )
{
  return SwapBytes32 (*P);
}

STATIC
UINT64
ReadBe64 (
  IN CONST UINT32  *P
  )
{
  return LShiftU64 ((UINT64)SwapBytes32 (P[0]), 32) | SwapBytes32 (P[1]);
}

STATIC
WUP_U32
EFIAPI
MmioRead (
  IN VOID      *Ctx,
  IN WUP_U64   Address
  )
{
  return MmioRead32 ((UINTN)Address);
}

/** Make [Base, Base+Length) device memory for the firmware's own page tables. The layer's stage 2 decides what the CPU
    may do there (read-only); this only gives EDK2 a mapping to read through. */
STATIC
EFI_STATUS
MapWindow (
  IN UINT64  Base,
  IN UINT64  Length
  )
{
  EFI_STATUS                       Status;
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  Gcd;

  Status = gDS->GetMemorySpaceDescriptor (Base, &Gcd);
  if (EFI_ERROR (Status)) {
    return Status;
  }

  if (Gcd.GcdMemoryType == EfiGcdMemoryTypeNonExistent) {
    Status = gDS->AddMemorySpace (EfiGcdMemoryTypeMemoryMappedIo, Base, Length, EFI_MEMORY_UC);
    if (EFI_ERROR (Status)) {
      return Status;
    }
  } else if (Gcd.GcdMemoryType != EfiGcdMemoryTypeMemoryMappedIo) {
    return EFI_ACCESS_DENIED;                 /* RAM or reserved memory: never touch it */
  }

  //
  // UC only: the GCD refuses attributes that are not in the capabilities given to AddMemorySpace (EFI_UNSUPPORTED), and the
  // ARM MMU library maps device memory never-executable anyway.
  //
  return gDS->SetMemorySpaceAttributes (Base, Length, EFI_MEMORY_UC);
}

STATIC
VOID
SetFooter (
  OUT CHAR8  *Footer,
  IN  UINTN  Seconds
  )
{
  AsciiSPrint (Footer, LINE_SIZE, "USB: PROBE DONE, HOLDING %d S", (INT32)Seconds);
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  UINTN                          I;
  UINTN                          Tick;
  EFI_STATUS                     Status;
  EFI_GRAPHICS_OUTPUT_PROTOCOL   *Gop;
  UINTN                          Width;
  UINTN                          Height;
  UINTN                          Scale;
  UINTN                          BlockH;
  WUP_U32                        *Pixels;
  CHAR8                          Footer[LINE_SIZE];

  gBS->CloseEvent (Event);
  for (I = 0; I < mNumLines; I++) {
    Print (L"%a\n", mLines[I]);
  }

  Print (L"USB: probe done, holding %d s\n", HOLD_SECONDS);

  //
  // The dedicated rows: the bottom of the guest's framebuffer, a block of title + result lines + footer, repainted for the whole hold
  // (F-46). Without a GOP, or if the block does not fit or cannot be allocated, only the plain hold below remains.
  //
  Pixels = NULL;
  Gop    = NULL;
  Scale  = 0;
  BlockH = 0;
  Width  = 0;
  Height = 0;
  Status = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&Gop);
  if (!EFI_ERROR (Status) && (Gop->Mode != NULL) && (Gop->Mode->Info != NULL)) {
    Width  = Gop->Mode->Info->HorizontalResolution;
    Height = Gop->Mode->Info->VerticalResolution;
    Scale  = WupBlockScale ((unsigned)Width, (unsigned)Height, (unsigned)mNumLines, LINE_SIZE - 1, BLOCK_MAX_SCALE);
    if (Scale != 0) {
      BlockH = WupBlockHeight ((unsigned)mNumLines, (unsigned)Scale);
      Pixels = AllocatePool (Width * BlockH * sizeof (WUP_U32));
    }
  }

  for (I = 0; I < HOLD_SECONDS; I++) {
    SetFooter (Footer, HOLD_SECONDS - I);
    if (Pixels != NULL) {
      WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, "WATARI USB PROBE G1B (READ-ONLY)", &mLines[0][0], LINE_SIZE, (unsigned)mNumLines, Footer);
    }

    for (Tick = 0; Tick < TICKS_PER_SECOND; Tick++) {
      if (Pixels != NULL) {
        Gop->Blt (Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Pixels, EfiBltBufferToVideo, 0, 0, 0, Height - BlockH, Width, BlockH, 0);
      }

      gBS->Stall (1000000 / TICKS_PER_SECOND);
    }
  }

  if (Pixels != NULL) {
    SetFooter (Footer, 0);
    WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, "WATARI USB PROBE G1B (READ-ONLY)", &mLines[0][0], LINE_SIZE, (unsigned)mNumLines, Footer);
    Gop->Blt (Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Pixels, EfiBltBufferToVideo, 0, 0, 0, Height - BlockH, Width, BlockH, 0);
    FreePool (Pixels);
  }
}

EFI_STATUS
EFIAPI
WatariUsbProbeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS           Status;
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                Node;
  CONST VOID           *Prop;
  UINT32               Size;
  CONST CHAR8          *Names;
  UINT32               NamesSize;
  WUP_RESULT           R;
  UINT32               I;
  UINT32               NumWin;
  UINT32               NameOff;
  UINTN                Count;

  Status = gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient);
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_NODE, &Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: no-node (wel2.usb is off)\n"));
    return EFI_SUCCESS;
  }

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,mode", &Prop, &Size);
  if (EFI_ERROR (Status) || (Size != 6) || (AsciiStrCmp ((CONST CHAR8 *)Prop, "probe") != 0)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL mode is not probe: this driver only reads\n"));
    return EFI_SUCCESS;
  }

  ZeroMem (&R, sizeof R);
  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,ctl", &Prop, &Size);
  if (!EFI_ERROR (Status) && (Size == 4)) {
    R.Ctl = ReadBe32 (Prop);
  }

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,powered", &Prop, &Size);
  if (!EFI_ERROR (Status) && (Size == 4)) {
    R.Powered = ReadBe32 (Prop);
  }

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg", &Prop, &Size);
  if (EFI_ERROR (Status) || (Size == 0) || ((Size % 16) != 0)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL badnode reg (%r, %u bytes)\n", Status, Size));
    return EFI_SUCCESS;
  }

  NumWin = Size / 16;
  {
    CONST UINT32  *Reg = (CONST UINT32 *)Prop;

    Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg-names", (CONST VOID **)&Names, &NamesSize);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "USB: FAIL badnode reg-names (%r)\n", Status));
      return EFI_SUCCESS;
    }

    NameOff = 0;
    for (I = 0; I < NumWin; I++) {
      CONST CHAR8  *Name;
      UINT64       Base;
      UINT64       Len;

      if (NameOff >= NamesSize) {
        break;
      }

      Name    = Names + NameOff;
      NameOff += (UINT32)AsciiStrLen (Name) + 1;
      Base    = ReadBe64 (Reg + 4 * I);
      Len     = ReadBe64 (Reg + 4 * I + 2);
      Status  = MapWindow (Base, Len);
      if (EFI_ERROR (Status)) {
        DEBUG ((DEBUG_ERROR, "USB: %a FAIL map %r base=%lx len=%lx\n", Name, Status, Base, Len));
        continue;
      }

      if (AsciiStrCmp (Name, "dwc3") == 0) {
        R.Dwc3.Base    = Base;
        R.Dwc3.Present = 1;
      } else if (AsciiStrCmp (Name, "dart0") == 0) {
        R.Dart[0].Base    = Base;
        R.Dart[0].Present = 1;
      } else if (AsciiStrCmp (Name, "dart1") == 0) {
        R.Dart[1].Base    = Base;
        R.Dart[1].Present = 1;
      }
    }
  }

  WupProbe (&R, MmioRead, NULL);
  Count = WupFormat (&R, &mLines[0][0], LINE_SIZE, MAX_LINES);
  mNumLines = Count;
  for (I = 0; I < Count; I++) {
    DEBUG ((DEBUG_ERROR, "%a\n", mLines[I]));
  }

  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &mReadyToBootEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL ready-to-boot event %r (the lines above are all there is)\n", Status));
  }

  return EFI_SUCCESS;
}
