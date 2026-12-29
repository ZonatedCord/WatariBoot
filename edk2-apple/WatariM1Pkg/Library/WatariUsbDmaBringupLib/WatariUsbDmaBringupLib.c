/** @file
  Watari Boot, watari-usb G5-FR-7: WatariUsbDmaBringupLib. See Include/Library/WatariUsbDmaBringupLib.h.
  Moved from WatariUsbRoReadDxe.c (G3) without a change of behaviour; split into prepare / host init / register for the ladder
  (docs/adr/draft-usb-host-ladder.md). WatariDmaBringUp is the three in a row.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/FdtClient.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>

#include <Library/WatariUsbPlatformLib.h>
#include <Library/WatariUsbDmaBringupLib.h>

#include "../../Drivers/WatariDwc3HostDxe/WatariDwc3HostCore.h"
#include "../../Drivers/WatariUsbRoReadDxe/WatariDartCore.h"

#define LINE_SIZE     80u
#define XHCI_WINDOW   0x8000u                  /* what XhciDxe gets: the xHCI part below the DWC3 globals */

STATIC_ASSERT (WATARI_DMA_DART_INSTANCES == WDA_INSTANCES, "DART instance count");

typedef struct {
  WATARI_DMA_LINE_FN  Emit;
} LINE_CTX;

STATIC
UINT32
CoreRd (
  IN VOID    *Ctx,
  IN UINT64  Address
  )
{
  return WatariUsbRealOps ()->Read32 ((UINTN)Address);
}

STATIC
VOID
CoreWr (
  IN VOID    *Ctx,
  IN UINT64  Address,
  IN UINT32  Value
  )
{
  WatariUsbRealOps ()->Write32 ((UINTN)Address, Value);
}

STATIC
VOID
CoreDelay (
  IN VOID      *Ctx,
  IN unsigned  Us
  )
{
  gBS->Stall (Us);
}

STATIC CONST WDA_IO  mDartIo = { CoreRd, CoreWr, CoreDelay, NULL };

STATIC
VOID
EFIAPI
Line (
  IN WATARI_DMA_LINE_FN  Emit,
  IN CONST CHAR8         *Format,
  ...
  )
{
  VA_LIST  Args;
  CHAR8    Text[LINE_SIZE];

  VA_START (Args, Format);
  AsciiVSPrint (Text, sizeof Text, Format, Args);
  VA_END (Args);
  Emit (Text);
}

VOID
WatariDmaDartLines (
  IN CONST CHAR8               *When,
  IN CONST WATARI_DMA_BRINGUP  *State,
  IN WATARI_DMA_LINE_FN        Emit
  )
{
  WDA_SNAPSHOT  Snap[WDA_INSTANCES];
  UINTN         I;

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, State->DartBase[I], &Snap[I]);
    Line (
      Emit,
      "USB: dart%d %a p2=%x cfg=%x en=%x err=%08x@%x_%08x tcr=%x,%x",
      (INT32)I,
      When,
      Snap[I].Params2,
      Snap[I].Config,
      Snap[I].StreamsEnable,
      Snap[I].Error,
      Snap[I].ErrorAddrHi,
      Snap[I].ErrorAddrLo,
      Snap[I].Tcr[0],
      Snap[I].Tcr[1]
      );
  }
}

//
// Noncoherent DMA only: EDK2's NonDiscoverablePciIo allocates the controller's common buffers as uncached memory and refuses when
// the RAM's GCD capabilities have neither WC nor UC, which is how this firmware declares its RAM; XhciDxe then ASSERTs [verified:
// bench 2026-12-21, XhciSched.c]. Add the WC capability to system memory, in the build that has the bypass and only for this DMA type.
//
STATIC
VOID
AllowUncachedRam (
  IN WATARI_DMA_LINE_FN  Emit
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  *Map;
  UINTN                            Count;
  UINTN                            I;
  UINTN                            Failed;

  if (EFI_ERROR (gDS->GetMemorySpaceMap (&Count, &Map))) {
    Line (Emit, "USB: noncoherent FAIL no memory map");
    return;
  }

  Failed = 0;
  for (I = 0; I < Count; I++) {
    if ((Map[I].GcdMemoryType == EfiGcdMemoryTypeSystemMemory) && ((Map[I].Capabilities & EFI_MEMORY_WC) == 0) &&
        EFI_ERROR (gDS->SetMemorySpaceCapabilities (Map[I].BaseAddress, Map[I].Length, Map[I].Capabilities | EFI_MEMORY_WC)))
    {
      Failed++;
    }
  }

  FreePool (Map);
  if (Failed != 0) {
    Line (Emit, "USB: noncoherent FAIL %d RAM ranges refuse WC", (INT32)Failed);
  }
}

EFI_STATUS
WatariDmaPrepare (
  IN  CONST CHAR8            *Tag,
  IN  CONST WATARI_USB_NODE  *Node,
  IN  WATARI_DMA_LINE_FN     Emit,
  OUT WATARI_DMA_BRINGUP     *Out
  )
{
  EFI_STATUS           Status;
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                FdtNode;
  CONST VOID           *Prop;
  UINT32               Size;
  WDA_SNAPSHOT         Snap[WDA_INSTANCES];
  WDA_VERDICT          Verdict;
  UINTN                I;

  if ((Tag == NULL) || (Node == NULL) || (Emit == NULL) || (Out == NULL)) {
    return EFI_INVALID_PARAMETER;
  }

  ZeroMem (Out, sizeof *Out);
  if (Node->Mode != WATARI_USB_MODE_DMA) {
    DEBUG ((DEBUG_ERROR, "USB: %a mode=%u is not dma: nothing touched, no xHCI registered\n", Tag, Node->Mode));
    return EFI_UNSUPPORTED;
  }

  if (((Node->PoweredMask & 0x7) != 0x7) || (Node->DartBase[0] == 0) || (Node->DartBase[1] == 0) || (Node->Dwc3Len < WUH_DWC3_MIN_LEN)) {
    DEBUG ((DEBUG_ERROR, "USB: %a FAIL node (powered=%x, three windows needed): nothing touched\n", Tag, Node->PoweredMask));
    return EFI_UNSUPPORTED;
  }

  //
  // DMA type: absent or unknown means noncoherent (EDK2 then does the cache maintenance).
  //
  Out->Coherent = FALSE;
  if (!EFI_ERROR (gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient)) &&
      !EFI_ERROR (FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &FdtNode)) &&
      !EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,dma-type", &Prop, &Size)) &&
      (Size == sizeof "coherent") && (AsciiStrCmp (Prop, "coherent") == 0))
  {
    Out->Coherent = TRUE;
  }

  Out->Dwc3Base    = Node->Dwc3Base;
  Out->DartBase[0] = Node->DartBase[0];
  Out->DartBase[1] = Node->DartBase[1];
  Status           = WatariUsbMapWindow (Node->Dwc3Base, Node->Dwc3Len);
  for (I = 0; (I < WDA_INSTANCES) && !EFI_ERROR (Status); I++) {
    Status = WatariUsbMapWindow (Out->DartBase[I], SIZE_16KB);
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: %a FAIL map %r\n", Tag, Status));
    return EFI_DEVICE_ERROR;
  }

  Line (Emit, "USB: %a ctl=%u dwc3=%lx dma-type=%a", Tag, Node->Ctl, Node->Dwc3Base, Out->Coherent ? "coherent" : "noncoherent");

  //
  // Verdict first (reads only): a locked or faulted DART means the controller is not even reset.
  //
  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, Out->DartBase[I], &Snap[I]);
  }

  Verdict = WdaDecide (Snap);
  WatariDmaDartLines ("pre", Out, Emit);
  Line (Emit, "USB: dart verdict=%a", WdaVerdictName (Verdict));
  if ((Verdict != WdaCanSetBypass) && (Verdict != WdaAlreadyBypass)) {
    Line (Emit, "USB: %a STOP (dart): no DMA, no xHCI registered", Tag);
    return EFI_SUCCESS;
  }

  Out->DartOk = TRUE;
  return EFI_SUCCESS;
}

STATIC
VOID
CoreSetup (
  IN  CONST WATARI_USB_NODE  *Node,
  IN  INT32                  Profile,
  OUT WUH_CFG                *Cfg,
  OUT WUH_IO                 *Io
  )
{
  ZeroMem (Cfg, sizeof *Cfg);
  Cfg->ModeIsHost = 1;                        /* dma includes everything host does */
  Cfg->Powered    = Node->PoweredMask;
  Cfg->HaveDwc3   = 1;
  Cfg->HaveDart0  = 1;
  Cfg->HaveDart1  = 1;
  Cfg->Dwc3Base   = Node->Dwc3Base;
  Cfg->Dwc3Len    = Node->Dwc3Len;
  Cfg->Profile    = Profile;
  Io->Read32      = CoreRd;
  Io->Write32     = CoreWr;
  Io->Delay       = CoreDelay;
  Io->Ctx         = NULL;
}

STATIC
VOID
EmitAll (
  IN CONST WUH_RESULT    *Result,
  IN WATARI_DMA_LINE_FN  Emit
  )
{
  UINTN  I;

  for (I = 0; I < Result->NumLines; I++) {
    Line (Emit, "%a", Result->Lines[I]);
  }
}

VOID
WatariDmaPowerPorts (
  IN CONST WATARI_USB_NODE  *Node,
  IN WATARI_DMA_LINE_FN     Emit
  )
{
  WUH_CFG            Cfg;
  WUH_IO             Io;
  STATIC WUH_RESULT  Result;

  CoreSetup (Node, WUH_PROFILE_DEFAULT, &Cfg, &Io);
  ZeroMem (&Result, sizeof Result);
  WuhPowerPorts (&Cfg, &Io, &Result);
  EmitAll (&Result, Emit);
}

BOOLEAN
WatariDmaHostInit (
  IN     CONST CHAR8            *Tag,
  IN     CONST WATARI_USB_NODE  *Node,
  IN     INT32                  Profile,
  IN     WATARI_DMA_LINE_FN     Emit,
  IN OUT WATARI_DMA_BRINGUP     *Out
  )
{
  WUH_CFG            Cfg;
  WUH_IO             Io;
  STATIC WUH_RESULT  Result;
  UINTN              I;

  if (!Out->DartOk) {
    return FALSE;
  }

  CoreSetup (Node, Profile, &Cfg, &Io);
  WuhRun (&Cfg, &Io, &Result);
  for (I = 0; I < Result.NumLines; I++) {
    DEBUG ((DEBUG_ERROR, "%a\n", Result.Lines[I]));
  }

  Line (Emit, "%a", (Result.NumLines != 0) ? Result.Lines[Result.NumLines - 1] : "USB: host init FAIL");
  if (!Result.Ok) {
    Line (Emit, "USB: %a STOP (host init): no DMA, no xHCI registered", Tag);
    return FALSE;
  }

  if ((Result.Hccparams1 & 1) == 0) {
    Line (Emit, "USB: %a STOP AC64=0 (no RAM below 4 GB on this machine): no DMA", Tag);
    return FALSE;
  }

  return TRUE;
}

BOOLEAN
WatariDmaRegister (
  IN     CONST CHAR8            *Tag,
  IN     CONST WATARI_USB_NODE  *Node,
  IN     WATARI_DMA_LINE_FN     Emit,
  IN OUT WATARI_DMA_BRINGUP     *Out
  )
{
  EFI_STATUS  Status;
  EFI_HANDLE  Handle;
  int         Rc;

  Out->Registered = FALSE;
  Out->XhciHandle = NULL;
  if (!Out->DartOk) {
    return FALSE;
  }

  Rc = WdaApplyBypass (&mDartIo, Out->DartBase, 1);
  if (Rc != WDA_OK) {
    Line (Emit, "USB: %a STOP dart bypass rc=%d: no xHCI registered", Tag, Rc);
    return FALSE;
  }

  if (!Out->Coherent) {
    AllowUncachedRam (Emit);
  }

  Handle = NULL;
  Status = RegisterNonDiscoverableMmioDevice (
             NonDiscoverableDeviceTypeXhci,
             Out->Coherent ? NonDiscoverableDeviceDmaTypeCoherent : NonDiscoverableDeviceDmaTypeNonCoherent,
             NULL,
             &Handle,
             1,
             (UINTN)Node->Dwc3Base,
             (UINTN)XHCI_WINDOW
             );
  Line (Emit, "USB: bypass set, xhci registered %r", Status);
  Out->Registered = !EFI_ERROR (Status);
  Out->XhciHandle = Handle;
  return Out->Registered;
}

BOOLEAN
WatariDmaDartError (
  IN CONST WATARI_DMA_BRINGUP  *State
  )
{
  WDA_SNAPSHOT  Snap;
  UINTN         I;

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, State->DartBase[I], &Snap);
    if ((Snap.Error & WDA_ERROR_FLAG) != 0) {
      return TRUE;
    }
  }

  return FALSE;
}

//
// Around something that must not disturb the DARTs (the ladder's PHY cycle): take their registers before, compare after.
//
STATIC WDA_SNAPSHOT  mRemembered[WDA_INSTANCES];

VOID
WatariDmaDartRemember (
  IN CONST WATARI_DMA_BRINGUP  *State
  )
{
  UINTN  I;

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, State->DartBase[I], &mRemembered[I]);
  }
}

BOOLEAN
WatariDmaDartUnchanged (
  IN CONST WATARI_DMA_BRINGUP  *State
  )
{
  WDA_SNAPSHOT  Snap;
  UINTN         I;

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, State->DartBase[I], &Snap);
    if (CompareMem (&Snap, &mRemembered[I], sizeof Snap) != 0) {
      return FALSE;
    }
  }

  return !WatariDmaDartError (State);
}

EFI_STATUS
WatariDmaBringUp (
  IN  CONST CHAR8            *Tag,
  IN  CONST WATARI_USB_NODE  *Node,
  IN  INT32                  Profile,
  IN  WATARI_DMA_LINE_FN     Emit,
  OUT WATARI_DMA_BRINGUP     *Out
  )
{
  EFI_STATUS  Status;

  Status = WatariDmaPrepare (Tag, Node, Emit, Out);
  if (EFI_ERROR (Status) || !Out->DartOk) {
    return Status;
  }

  if (Profile == WUH_PROFILE_UBOOT) {                /* G3 passes DEFAULT; the ladder has its own check and calls HostInit */
    WUH_CFG            Cfg;
    WUH_IO             Io;
    STATIC WUH_RESULT  Result;
    BOOLEAN            Allowed;

    CoreSetup (Node, Profile, &Cfg, &Io);
    ZeroMem (&Result, sizeof Result);
    Allowed = WuhResetAllowed (&Cfg, &Io, &Result) != 0;
    EmitAll (&Result, Emit);
    if (!Allowed) {
      Line (Emit, "USB: %a STOP (not halted): no reset, no xHCI registered", Tag);
      return EFI_SUCCESS;
    }
  }

  if (WatariDmaHostInit (Tag, Node, Profile, Emit, Out)) {
    WatariDmaRegister (Tag, Node, Emit, Out);
  }

  return EFI_SUCCESS;
}
