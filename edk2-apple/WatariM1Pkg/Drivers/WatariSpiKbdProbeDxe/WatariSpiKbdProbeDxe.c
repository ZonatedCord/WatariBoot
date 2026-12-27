/** @file
  Watari Boot, watari-spi-kbd K-8: WatariSpiKbdProbeDxe, the EFI glue. TEST BUILD ONLY (-D WATARI_M1_SPIKBD, tools/build-edk2-m1.sh --spikbd).

  What it does, by the mode of the layer's /watari-spi-kbd node (everything else is in WatariSpiKbdProbeCore.c, host-tested):
    probe  (gate G1b): READ-ONLY. Pin levels of the two keyboard pins and, in a build with -D WATARI_M1_SPIKBD_WORDS_ALL, the 13 controller
                       words of the whitelist. A guard refuses (and counts) any write. Prints `SPIKBD: probe <offset>=<value>`.
                       Both runs also print the function select of SPI3 pins 46-49 (`probe pinfunc ... ok|WRONG`).
    poll   (gates G2, G3): only in a build with -D WATARI_M1_SPIKBD_G2 (deliberate, unmeasured rows, Marco's G2 scope decision): local usable
                       copies of the register-map and pin tables, ref clock and bus rate from -D WATARI_SPIKBD_REFCLK_HZ / _BUS_HZ, enable-pin
                       pin-function check (wrong: nothing written), reset pulse, discovery (if it fails on answers or silence: raw read fallback that sends nothing), then key echo for 60 s or until Esc, then chip select released. Without the G2 define it prints
                       that the rows are unmeasured and touches nothing.
    off, irq, unknown, no node, bad node: one line, nothing touched.
  Everything runs at ReadyToBoot, results go to DEBUG (the hypercall console: the layer's log and ticker) and, as a block repainted for the
  whole hold, straight into the bottom rows of the GOP framebuffer (F-46; the block renderer is the one of WatariUsbProbeDxe, compiled
  from its source, no copy). At ExitBootServices the chip select is released again (idempotent).
  Design: docs/design/watari-spi-kbd/ DESIGN-IN-THE-SMALL 2.1-2.4, 4, 5; ARCHITECTURE 8; docs/procedures/m3a-spikbd-g1b.md.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Guid/EventGroup.h>
#include <Protocol/GraphicsOutput.h>

#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/PrintLib.h>
#include <Library/TimerLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/WatariSpiKbdPlatformLib.h>

#include "WatariSpiKbdProbeCore.h"
#include "../WatariUsbProbeDxe/WatariUsbProbeBlock.h"

#ifndef WATARI_SPIKBD_G2
#define WATARI_SPIKBD_G2  0
#endif
#ifndef WATARI_SPIKBD_WORDS_ALL
#define WATARI_SPIKBD_WORDS_ALL  0
#endif
#ifndef WATARI_SPIKBD_REFCLK_HZ
#define WATARI_SPIKBD_REFCLK_HZ  0
#endif
#ifndef WATARI_SPIKBD_BUS_HZ
#define WATARI_SPIKBD_BUS_HZ  0
#endif

#if WATARI_SPIKBD_G2 && (WATARI_SPIKBD_REFCLK_HZ == 0 || WATARI_SPIKBD_BUS_HZ == 0)
#error "WATARI_M1_SPIKBD_G2 needs WATARI_M1_SPIKBD_REFCLK_HZ and WATARI_M1_SPIKBD_BUS_HZ (the G1 A5 reference clock): no literal frequency is built in"
#endif

#define HOLD_SECONDS      20
#define TICKS_PER_SECOND  10
#define BLOCK_MAX_SCALE   3
#define SHOWN_LINES       (SPK_LINES + 2)

typedef struct {
  UINTN Base;
} WIN_CTX;

STATIC spk_run                         mRun;
STATIC spk_real                        mReal;
STATIC spk_hw                          mHw;
STATIC wsh_io                          mIo[3];
STATIC WIN_CTX                         mCtx[3];
STATIC EFI_EVENT                       mReadyEvent;
STATIC EFI_EVENT                       mExitEvent;
STATIC EFI_GRAPHICS_OUTPUT_BLT_PIXEL   *mPixels;
STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL    *mGop;
STATIC UINTN                           mWidth, mHeight, mScale, mBlockH;
STATIC CHAR8                           mShown[SHOWN_LINES][SPK_LINE_SIZE];
STATIC CHAR8                           mFooter[SPK_LINE_SIZE];
STATIC CONST CHAR8                     *mTitle = "WATARI SPI KBD";
STATIC UINT64                          mT0;

STATIC uint32_t Rd (VOID *C, uint64_t Off)  { return MmioRead32 (((WIN_CTX *)C)->Base + (UINTN)Off); }
STATIC VOID   Wr (VOID *C, uint64_t Off, uint32_t V)  { MmioWrite32 (((WIN_CTX *)C)->Base + (UINTN)Off, V); ArmDataSynchronizationBarrier (); }
STATIC uint64_t NowUs (VOID *C)  { return GetTimeInNanoSecond (GetPerformanceCounter ()) / 1000; }
STATIC VOID   StallUs (VOID *C, uint32_t Us)  { gBS->Stall (Us); }

/* Repaint the block from the run's lines (+ the typed and the report lines while echoing). */
STATIC
VOID
Repaint (
  VOID
  )
{
  UINTN  N;
  UINTN  I;
  UINTN  J;

  if ((mPixels == NULL) || (mGop == NULL)) {
    return;
  }

  N = 0;
  for (I = 0; I < mRun.nline; I++) {
    CopyMem (mShown[N++], mRun.line[I], SPK_LINE_SIZE);
  }

  if (mRun.nreports != 0) {
    for (J = 0; J < 2; J++) {
      AsciiSPrint (mShown[N], SPK_LINE_SIZE, J == 0 ? "SPIKBD: rep %a" : "SPIKBD: typed %a", J == 0 ? mRun.rep : mRun.typed);
      N++;
    }
  }

  WupBlockRender ((UINT32 *)mPixels, (unsigned)mWidth, (unsigned)mScale, mTitle, &mShown[0][0], SPK_LINE_SIZE, (unsigned)N, mFooter);
  mGop->Blt (mGop, mPixels, EfiBltBufferToVideo, 0, 0, 0, mHeight - mBlockH, mWidth, mBlockH, 0);
}

STATIC
VOID
Sink (
  VOID        *Ctx,
  CONST CHAR8 *Line
  )
{
  DEBUG ((DEBUG_ERROR, "%a\n", Line));
  Repaint ();
}

STATIC
VOID
Tick (
  VOID  *Ctx
  )
{
  UINT64  S;

  S = (NowUs (NULL) - mT0) / 1000000;
  AsciiSPrint (mFooter, SPK_LINE_SIZE, "SPIKBD: RUNNING %d S (ESC ENDS THE ECHO)", (INT32)S);
  Repaint ();
}

STATIC
VOID
SetupBlock (
  VOID
  )
{
  EFI_STATUS  Status;

  mPixels = NULL;
  mGop    = NULL;
  Status  = gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop);
  if (!EFI_ERROR (Status) && (mGop->Mode != NULL) && (mGop->Mode->Info != NULL)) {
    mWidth  = mGop->Mode->Info->HorizontalResolution;
    mHeight = mGop->Mode->Info->VerticalResolution;
    mScale  = WupBlockScale ((unsigned)mWidth, (unsigned)mHeight, SHOWN_LINES, SPK_LINE_SIZE - 1, BLOCK_MAX_SCALE);
    if (mScale != 0) {
      mBlockH = WupBlockHeight (SHOWN_LINES, (unsigned)mScale);
      mPixels = AllocatePool (mWidth * mBlockH * sizeof (EFI_GRAPHICS_OUTPUT_BLT_PIXEL));
    }
  }
}

STATIC
VOID
SetWindow (
  IN  CONST WATARI_SPIKBD_NODE  *Node,
  IN  UINT32                    Role,
  IN  UINTN                     Slot,
  OUT spk_win                   *W
  )
{
  CONST WATARI_SPIKBD_WINDOW  *Win;
  EFI_STATUS                  Status;

  W->io   = NULL;
  W->len  = 0;
  W->rw   = FALSE;
  W->name = WskpRoleName (Role);
  Win     = WskpFindWindow (Node, Role);
  if (Win == NULL) {
    return;
  }

  Status = WatariSpiKbdMapWindow (Win->Base, Win->Size);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: map %a FAIL %r\n", W->name, Status));
    return;
  }

  mCtx[Slot].Base = (UINTN)Win->Base;
  mIo[Slot].ctx      = &mCtx[Slot];
  mIo[Slot].rd32     = Rd;
  mIo[Slot].wr32     = Wr;
  mIo[Slot].now_us   = NowUs;
  mIo[Slot].stall_us = StallUs;
  W->io  = &mIo[Slot];
  W->len = (UINT32)Win->Size;
  W->rw  = Win->Rw;                              /* the layer's permission for this mode: the core's guard lets a write through only here */
}

STATIC
VOID
EFIAPI
OnExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  spk_quiesce (&mRun);                           /* chip select inactive; a second call does nothing */
}

STATIC
VOID
EFIAPI
OnReadyToBoot (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS          Status;
  WATARI_SPIKBD_NODE  Node;
  UINTN               I;
  UINTN               Tk;
  CHAR8               Msg[SPK_LINE_SIZE];

  gBS->CloseEvent (Event);
  spk_run_init (&mRun, Sink, NULL);
  mRun.tick     = Tick;
  mRun.tick_ctx = NULL;

  Status = WatariSpiKbdGetNode (&Node);
  if (Status == EFI_NOT_FOUND) {
    DEBUG ((DEBUG_INFO, "SPIKBD: no node\n"));
    return;
  }

  SetupBlock ();
  mT0 = NowUs (NULL);
  AsciiSPrint (mFooter, SPK_LINE_SIZE, "SPIKBD: STARTING");
  if (EFI_ERROR (Status)) {
    AsciiSPrint (Msg, sizeof Msg, "badnode %r", Status);
    spk_say (&mRun, Msg);
  } else if ((Node.Mode != WATARI_SPIKBD_MODE_PROBE) && (Node.Mode != WATARI_SPIKBD_MODE_POLL)) {
    spk_say (&mRun, "mode irq: this driver does not handle it, nothing touched");
  } else {
    ZeroMem (&mHw, sizeof (mHw));
    SetWindow (&Node, WATARI_SPIKBD_ROLE_SPI3, 0, &mHw.spi);
    SetWindow (&Node, Node.EnableRole, 1, &mHw.en);
    SetWindow (&Node, Node.ReadyRole, 2, &mHw.rd);
    mHw.enable_pin = Node.EnablePin;
    mHw.ready_pin  = Node.ReadyPin;
    mHw.ref_clk_hz = WATARI_SPIKBD_REFCLK_HZ;
    mHw.bus_hz     = WATARI_SPIKBD_BUS_HZ;
    if ((Node.Mode == WATARI_SPIKBD_MODE_POLL) && !WskpNodeOsUsable (&Node)) {
      //
      // A write to a window the layer maps read-only is a fatal stage-2 fault: poll is refused unless every window needed is present,
      // powered and the enable pin's window (and SPI3) read/write in this mode.
      //
      spk_say (&mRun, "poll refused: node not usable (a window missing or read-only, or not all blocks powered); nothing touched");
    } else if (Node.Mode == WATARI_SPIKBD_MODE_PROBE) {
      spk_probe (&mRun, &mHw, WATARI_SPIKBD_WORDS_ALL != 0);
    } else {
      spk_poll (&mRun, &mReal, &mHw, WATARI_SPIKBD_G2 != 0, SPK_ECHO_US_DEFAULT);
    }
  }

  if (!EFI_ERROR (gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnExitBootServices, NULL, &gEfiEventExitBootServicesGuid, &mExitEvent))) {
    /* registered only now: the session has already released the chip select, this covers a hold that ends in ExitBootServices */
  }

  for (I = 0; I < mRun.nline; I++) {
    Print (L"%a\n", mRun.line[I]);
  }

  for (I = 0; I < HOLD_SECONDS; I++) {
    AsciiSPrint (mFooter, SPK_LINE_SIZE, "SPIKBD: DONE, HOLDING %d S", (INT32)(HOLD_SECONDS - I));
    for (Tk = 0; Tk < TICKS_PER_SECOND; Tk++) {
      Repaint ();
      gBS->Stall (1000000 / TICKS_PER_SECOND);
    }
  }

  if (mPixels != NULL) {
    AsciiSPrint (mFooter, SPK_LINE_SIZE, "SPIKBD: DONE");
    Repaint ();
  }
}

EFI_STATUS
EFIAPI
WatariSpiKbdProbeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnReadyToBoot, NULL, &gEfiEventReadyToBootGuid, &mReadyEvent);
  return EFI_SUCCESS;                            /* never blocks the boot */
}
