/** @file
  Watari Boot, watari-usb gate G2: WatariDwc3HostInit, the DXE glue. The logic is WatariDwc3HostCore.c (host-tested).

  Steps:
    1. find /watari-usb (compatible "watari,usb-host") in the guest FDT; no node: one debug line, return;
    2. read watari,mode (must be exactly "host"), watari,powered and the reg-names; the core refuses to touch anything unless the mode
       is host and the mask covers the DWC3 and both DARTs (it then makes no MMIO access at all);
    3. only then: make the DWC3 window device memory for EDK2's own MMU (GCD AddMemorySpace + SetMemorySpaceAttributes UC). The DART
       windows are NOT mapped by this driver and never read: the layer keeps them read-only, a write would be fatal;
    4. WuhRun(): reset, PRTCAPDIR, wait for HCH/CNR, read the xHCI registers. No write to USBCMD or any xHCI register, ever;
    5. print the lines through DEBUG at once, and through Print() + the F-46 on-screen block at ReadyToBoot, held ~20 s;
    6. F-56: WatariDwc3PortWatch.c reads every PORTSC again every 250 ms from a timer until ReadyToBoot, 500 ms after host init, and
       about once a second during the hold (reads only, never a write).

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
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>

#include <Library/WatariUsbPlatformLib.h>

#include "WatariDwc3PortWatch.h"
#include "../WatariUsbProbeDxe/WatariUsbProbeBlock.h"

#define HOLD_SECONDS      20
#define TICKS_PER_SECOND  10
#define BLOCK_MAX_SCALE   3
#define BLOCK_TITLE       "WATARI DWC3 HOST G2 (NO RUN/STOP)"

STATIC WUH_RESULT mResult;                    /* ~2 KB, static: lives until ReadyToBoot */
STATIC WUH_WATCH  mWatch;                     /* the screen lines with the port watch (F-56) */
STATIC WUH_CFG    mCfg;                       /* kept for the port reads during the hold */
STATIC WUH_IO     mIo;
STATIC UINT64     mStart;                     /* performance counter right after host init */
STATIC EFI_EVENT  mWatchTimer;                /* reads the ports between the driver and the hold */
STATIC EFI_EVENT  mReadyToBootEvent;

STATIC
WUH_U32
MmioRd (
  IN VOID      *Ctx,
  IN WUH_U64   Address
  )
{
  return WatariUsbRealOps ()->Read32 ((UINTN)Address);
}

STATIC
VOID
MmioWr (
  IN VOID      *Ctx,
  IN WUH_U64   Address,
  IN WUH_U32   Value
  )
{
  WatariUsbRealOps ()->Write32 ((UINTN)Address, Value);
}

STATIC
VOID
DelayUs (
  IN VOID      *Ctx,
  IN UINT32    Us
  )
{
  WatariUsbRealOps ()->DelayUs (Us);
}

#define FIRST_REREAD_US     500000
#define WATCH_PERIOD_100NS  2500000        /* 250 ms */

//
// F-56: read every PORTSC again (reads only) and report each port that changed. The block picks the new lines up on its next repaint.
// Called from the entry point, the timer and ReadyToBoot: at TPL_CALLBACK, so the timer cannot interrupt another call.
//
STATIC
VOID
WatchPorts (
  VOID
  )
{
  EFI_TPL   OldTpl;
  UINTN     I;
  unsigned  Changed;

  OldTpl  = gBS->RaiseTPL (TPL_CALLBACK);
  Changed = WuwSample (&mCfg, &mIo, &mResult, &mWatch,
                       (UINT32)DivU64x32 (GetTimeInNanoSecond (GetPerformanceCounter () - mStart), 1000000));
  for (I = 0; I < mWatch.Ports; I++) {
    if ((Changed & (1u << I)) != 0) {
      DEBUG ((DEBUG_ERROR, "%a\n", mWatch.Lines[mWatch.SummaryLine + 1 + 2 * I]));
      DEBUG ((DEBUG_ERROR, "%a\n", mWatch.Lines[mWatch.SummaryLine + 2 + 2 * I]));
    }
  }

  gBS->RestoreTPL (OldTpl);
}

STATIC
VOID
EFIAPI
OnWatchTimer (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  WatchPorts ();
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
  if (mWatchTimer != NULL) {
    gBS->CloseEvent (mWatchTimer);                     /* from here the hold loop reads the ports */
    mWatchTimer = NULL;
  }

  WatchPorts ();
  for (I = 0; I < mWatch.NumLines; I++) {
    Print (L"%a\n", mWatch.Lines[I]);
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
    Scale  = WupBlockScale ((unsigned)Width, (unsigned)Height, (unsigned)mWatch.NumLines, WUH_LINE_SIZE - 1, BLOCK_MAX_SCALE);
    if (Scale != 0) {
      BlockH = WupBlockHeight ((unsigned)mWatch.NumLines, (unsigned)Scale);
      Pixels = AllocatePool (Width * BlockH * sizeof (WUP_U32));
    }
  }

  for (I = 0; I < HOLD_SECONDS; I++) {
    if (I != 0) {
      WatchPorts ();                                   /* about once a second through the whole hold */
    }

    SetFooter (Footer, HOLD_SECONDS - I);
    if (Pixels != NULL) {
      WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, BLOCK_TITLE, &mWatch.Lines[0][0], WUH_LINE_SIZE, (unsigned)mWatch.NumLines, Footer);
    }

    for (Tick = 0; Tick < TICKS_PER_SECOND; Tick++) {
      if (Pixels != NULL) {
        Gop->Blt (Gop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)Pixels, EfiBltBufferToVideo, 0, 0, 0, Height - BlockH, Width, BlockH, 0);
      }

      gBS->Stall (1000000 / TICKS_PER_SECOND);
    }
  }

  WatchPorts ();
  if (Pixels != NULL) {
    SetFooter (Footer, 0);
    WupBlockRender (Pixels, (unsigned)Width, (unsigned)Scale, BLOCK_TITLE, &mWatch.Lines[0][0], WUH_LINE_SIZE, (unsigned)mWatch.NumLines, Footer);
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
  UINT32               I;

  Status = gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient);
  if (EFI_ERROR (Status)) {
    return EFI_SUCCESS;
  }

  Status = FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: no-node (wel2.usb is off)\n"));
    return EFI_SUCCESS;
  }

  ZeroMem (&mCfg, sizeof mCfg);

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,mode", &Prop, &Size);
  mCfg.ModeIsHost = (!EFI_ERROR (Status) && (Size == 5) && (AsciiStrCmp ((CONST CHAR8 *)Prop, "host") == 0)) ? 1 : 0;

  Status = FdtClient->GetNodeProperty (FdtClient, Node, "watari,powered", &Prop, &Size);
  if (!EFI_ERROR (Status) && (Size == 4)) {
    mCfg.Powered = WatariUsbReadBe32 (Prop);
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
        (WatariUsbReadBe32 (Cells) == 2) &&
        !EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, 0, "#size-cells", &Cells, &CellsSize)) && (CellsSize == 4) &&
        (WatariUsbReadBe32 (Cells) == 2))
    {
      CellsOk = TRUE;
    }

    Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg", &Prop, &Size);
    if (!CellsOk) {
      mCfg.ParseError = "refused node-bad-cells";
    } else if (EFI_ERROR (Status)) {
      mCfg.ParseError = "refused node-bad-reg";
    } else {
      CONST VOID  *RegProp  = Prop;
      UINT32      RegSize   = Size;

      Status = FdtClient->GetNodeProperty (FdtClient, Node, "reg-names", (CONST VOID **)&Names, &NamesSize);
      if (EFI_ERROR (Status)) {
        mCfg.ParseError = "refused node-bad-names";
      } else {
        mCfg.ParseError = WuhParseNode (&mCfg, (CONST UINT8 *)RegProp, RegSize, (CONST CHAR8 *)Names, NamesSize);
      }
    }
  }

  //
  // Map the DWC3 window only when every precondition holds (WuhCheck, the same one WuhRun applies); a failed map means "no window".
  //
  if (WuhCheck (&mCfg) == NULL) {
    Status = WatariUsbMapWindow (mCfg.Dwc3Base, mCfg.Dwc3Len);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "USB: dwc3 FAIL map %r base=%lx len=%lx\n", Status, mCfg.Dwc3Base, mCfg.Dwc3Len));
      mCfg.HaveDwc3 = 0;
    }
  }

  mIo.Read32  = MmioRd;
  mIo.Write32 = MmioWr;
  mIo.Delay   = DelayUs;
  mIo.Ctx     = NULL;
  WuhRun (&mCfg, &mIo, &mResult);
  mStart = GetPerformanceCounter ();
  WuwStart (&mCfg, &mIo, &mResult, &mWatch);
  for (I = 0; I < mWatch.NumLines; I++) {
    DEBUG ((DEBUG_ERROR, "%a\n", mWatch.Lines[I]));
  }

  if (mResult.Ok) {
    Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnWatchTimer, NULL, &mWatchTimer);
    if (!EFI_ERROR (Status)) {
      Status = gBS->SetTimer (mWatchTimer, TimerPeriodic, WATCH_PERIOD_100NS);
    }

    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "USB: no port timer %r (the summary line shows the gap)\n", Status));
    }

    gBS->Stall (FIRST_REREAD_US);                      /* a USB attach takes 100 ms or more to show (F-56) */
    WatchPorts ();
  }

  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &mReadyToBootEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL ready-to-boot event %r (the lines above are all there is)\n", Status));
  }

  return EFI_SUCCESS;
}
