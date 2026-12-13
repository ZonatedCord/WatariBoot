/** @file
  Watari Boot, watari-usb gate G2: WatariDwc3HostInit, the DXE glue. The logic is WatariDwc3HostCore.c (host-tested).

  Steps:
    1. find /watari-usb (compatible "watari,usb-host") in the guest FDT; no node: one debug line, return;
    2. read watari,mode (must be exactly "host"), watari,powered and the reg-names; the core refuses to touch anything unless the mode
       is host and the mask covers the DWC3 and both DARTs (it then makes no MMIO access at all);
    3. only then: make the DWC3 window device memory for EDK2's own MMU (GCD AddMemorySpace + SetMemorySpaceAttributes UC). The DART
       windows are NOT mapped by this driver and never read: the layer keeps them read-only, a write would be fatal;
    4. WuhRun(): reset, PRTCAPDIR, wait for HCH/CNR, read the xHCI registers. No write to USBCMD or any xHCI register, ever;
    5. print the lines through DEBUG at once, and through Print() + the F-46 on-screen block at ReadyToBoot, held ~20 s.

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

#include "WatariDwc3HostCore.h"
#include "../WatariUsbProbeDxe/WatariUsbProbeBlock.h"

#define WATARI_USB_NODE   "watari,usb-host"
#define HOLD_SECONDS      20
#define TICKS_PER_SECOND  10
#define BLOCK_MAX_SCALE   3
#define BLOCK_TITLE       "WATARI DWC3 HOST G2 (NO RUN/STOP)"

STATIC WUH_RESULT mResult;                    /* ~2 KB, static: lives until ReadyToBoot */
STATIC EFI_EVENT  mReadyToBootEvent;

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
WUH_U32
MmioRd (
  IN VOID      *Ctx,
  IN WUH_U64   Address
  )
{
  return MmioRead32 ((UINTN)Address);
}

STATIC
VOID
MmioWr (
  IN VOID      *Ctx,
  IN WUH_U64   Address,
  IN WUH_U32   Value
  )
{
  MmioWrite32 ((UINTN)Address, Value);
}

STATIC
VOID
DelayUs (
  IN VOID      *Ctx,
  IN UINT32    Us
  )
{
  gBS->Stall (Us);
}

/** Make [Base, Base+Length) device memory for the firmware's own page tables (as the probe does). */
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
    return EFI_ACCESS_DENIED;
  }

  return gDS->SetMemorySpaceAttributes (Base, Length, EFI_MEMORY_UC);
}

STATIC
VOID
SetFooter (
  OUT CHAR8  *Footer,
  IN  UINTN  Seconds
  )
{
  AsciiSPrint (Footer, WUH_LINE_SIZE, "USB: HOST G2 DONE, HOLDING %d S", (INT32)Seconds);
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
  CHAR8                          Footer[WUH_LINE_SIZE];

  gBS->CloseEvent (Event);
  for (I = 0; I < mResult.NumLines; I++) {
    Print (L"%a\n", mResult.Lines[I]);
  }

  Print (L"USB: host init done, holding %d s\n", HOLD_SECONDS);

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
    Scale  = WupBlockScale ((unsigned)Width, (unsigned)Height, (unsigned)mResult.NumLines, WUH_LINE_SIZE - 1, BLOCK_MAX_SCALE);
    if (Scale != 0) {
      BlockH = WupBlockHeight ((unsigned)mResult.NumLines, (unsigned)Scale);
      Pixels = AllocatePool (Width * BlockH * sizeof (WUP_U32));
    }
  }

  for (I = 0; I < HOLD_SECONDS; I++) {
    SetFooter (Footer, HOLD_SECONDS - I);
    if (Pixels != NULL) {
      WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, BLOCK_TITLE, &mResult.Lines[0][0], WUH_LINE_SIZE, (unsigned)mResult.NumLines, Footer);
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
    WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, BLOCK_TITLE, &mResult.Lines[0][0], WUH_LINE_SIZE, (unsigned)mResult.NumLines, Footer);
    Gop->Blt (Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Pixels, EfiBltBufferToVideo, 0, 0, 0, Height - BlockH, Width, BlockH, 0);
    FreePool (Pixels);
  }
}

EFI_STATUS
EFIAPI
WatariDwc3HostEntry (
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
  WUH_CFG              Cfg;
  WUH_IO               Io;
  UINT32               I;

  Status = gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient);
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_NODE, &Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: no-node (wel2.usb is off)\n"));
    return EFI_SUCCESS;
  }

  ZeroMem (&Cfg, sizeof Cfg);

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,mode", &Prop, &Size);
  Cfg.ModeIsHost = (!EFI_ERROR (Status) && (Size == 5) && (AsciiStrCmp ((CONST CHAR8 *)Prop, "host") == 0)) ? 1 : 0;

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,powered", &Prop, &Size);
  if (!EFI_ERROR (Status) && (Size == 4)) {
    Cfg.Powered = ReadBe32 (Prop);
  }

  //
  // The windows: reg is 2 address + 2 size cells per window only if the root says so (the layer's FDT does: #address-cells = #size-cells = 2).
  // The parse itself (names bounded, no duplicate, as many names as windows) is the core's WuhParseNode. Nothing is mapped yet.
  //
  {
    CONST VOID  *Cells;
    UINT32      CellsSize;
    BOOLEAN     CellsOk;

    CellsOk = FALSE;
    if (!EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, 0, "#address-cells", &Cells, &CellsSize)) && (CellsSize == 4) &&
        (ReadBe32 (Cells) == 2) &&
        !EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, 0, "#size-cells", &Cells, &CellsSize)) && (CellsSize == 4) &&
        (ReadBe32 (Cells) == 2))
    {
      CellsOk = TRUE;
    }

    Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg", &Prop, &Size);
    if (!CellsOk) {
      Cfg.ParseError = "refused node-bad-cells";
    } else if (EFI_ERROR (Status)) {
      Cfg.ParseError = "refused node-bad-reg";
    } else {
      CONST VOID  *RegProp  = Prop;
      UINT32      RegSize   = Size;

      Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg-names", (CONST VOID **)&Names, &NamesSize);
      if (EFI_ERROR (Status)) {
        Cfg.ParseError = "refused node-bad-names";
      } else {
        Cfg.ParseError = WuhParseNode (&Cfg, (CONST UINT8 *)RegProp, RegSize, (CONST CHAR8 *)Names, NamesSize);
      }
    }
  }

  //
  // Map the DWC3 window only when every precondition holds (WuhCheck, the same one WuhRun applies); a failed map means "no window".
  //
  if (WuhCheck (&Cfg) == NULL) {
    Status = MapWindow (Cfg.Dwc3Base, Cfg.Dwc3Len);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "USB: dwc3 FAIL map %r base=%lx len=%lx\n", Status, Cfg.Dwc3Base, Cfg.Dwc3Len));
      Cfg.HaveDwc3 = 0;
    }
  }

  Io.Read32  = MmioRd;
  Io.Write32 = MmioWr;
  Io.Delay   = DelayUs;
  Io.Ctx     = NULL;
  WuhRun (&Cfg, &Io, &mResult);
  for (I = 0; I < mResult.NumLines; I++) {
    DEBUG ((DEBUG_ERROR, "%a\n", mResult.Lines[I]));
  }

  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &mReadyToBootEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL ready-to-boot event %r (the lines above are all there is)\n", Status));
  }

  return EFI_SUCCESS;
}
