/** @file
  Watari Boot, watari-usb G3 ladder: the UEFI side of the rung engine (docs/adr/draft-usb-host-ladder.md). Included ONCE, by
  WatariUsbRoReadDxe.c, only in the ladder test build (-DWATARI_USB_LADDER): it uses that file's screen, scan and stick code.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_LADDER_GLUE_H_
#define WATARI_USB_LADDER_GLUE_H_

#define LADDER_CTL          1u                  /* controller 1 only (ADR, decision 5) */
#define LADDER_DWC3_BASE    0x502280000ULL
#define LADDER_DART0_BASE   0x502f00000ULL      /* controller 1's two DART instances [verified: re/usb-route.md 1.2] */
#define LADDER_DART1_BASE   0x502f80000ULL
#define MAX_DEVICE_LINES    5u

STATIC WATARI_USB_NODE  mNode;
STATIC WUL_SELECT       mSelect;
STATIC CONST CHAR8      *mRefusal;              /* why no rung may run; NULL = run */
STATIC CHAR8            mResult[LINE_SIZE];
STATIC CHAR8            mFooter[LINE_SIZE];
STATIC BOOLEAN          mNotHalted;             /* RunG3 never returns */
STATIC UINT32           mGsnpsid;               /* as read at the entry of the first rung */

STATIC
UINT32
Reg (
  IN UINT32  Offset
  )
{
  return WatariUsbRealOps ()->Read32 ((UINTN)mDwc3Base + Offset);
}

STATIC
VOID
LadderLine (
  IN VOID        *Ctx,
  IN const char  *Text
  )
{
  Line ("%a", Text);
  Paint (mFooter);
}

STATIC
VOID
LadderKeep (
  IN VOID        *Ctx,
  IN const char  *Text
  )
{
  mLineCap = WulLineCap (1);
  LadderLine (Ctx, Text);
  mLineCap = WulLineCap (0);
}

STATIC
VOID
LadderLog (
  IN VOID        *Ctx,
  IN const char  *Text
  )
{
  DEBUG ((DEBUG_ERROR, "%a\n", Text));
}

//
// The host init and prepare lines: on screen only when they say why something failed.
//
STATIC
VOID
EFIAPI
QuietLine (
  IN CONST CHAR8  *Text
  )
{
  if ((AsciiStrStr (Text, "FAIL") != NULL) || (AsciiStrStr (Text, "STOP") != NULL) || (AsciiStrStr (Text, "mismatch") != NULL)) {
    Line ("%a", Text);
    Paint (mFooter);
  }
}

STATIC
VOID
OpRegs (
  IN VOID        *Ctx,
  IN const char  *Rung
  )
{
  AsciiSPrint (mFooter, sizeof mFooter, "USB: RUNG %a RUNNING", Rung);
  if (mGsnpsid == 0) {
    mGsnpsid = Reg (WUH_DWC3_GSNPSID);
  }

  Line (
    "USB: %a regs gctl=%08x u2=%08x u3=%08x",
    Rung,
    Reg (WUH_DWC3_GCTL),
    Reg (WUH_DWC3_GUSB2PHYCFG),
    Reg (WUH_DWC3_GUSB3PIPECTL)
    );
  Paint (mFooter);
}

STATIC
int
OpHostMode (
  IN VOID  *Ctx
  )
{
  return ((Reg (WUH_DWC3_GCTL) & WUH_GCTL_PRTCAPDIR_MASK) >> WUH_GCTL_PRTCAPDIR_SHIFT) == WUH_PRTCAPDIR_HOST;
}

STATIC
VOID
OpStatus (
  IN  VOID     *Ctx,
  OUT WUL_U32  *Usbcmd,
  OUT WUL_U32  *Usbsts
  )
{
  UINT32  Cap;

  Cap = Reg (0);
  if (Cap == MAX_UINT32) {
    *Usbcmd = MAX_UINT32;
    *Usbsts = MAX_UINT32;
    return;
  }

  *Usbcmd = Reg ((Cap & 0xff) + WUH_OP_USBCMD);
  *Usbsts = Reg ((Cap & 0xff) + WUH_OP_USBSTS);
}

STATIC
WPY_U32
PhyRd (
  IN VOID     *Ctx,
  IN WPY_U64  Address
  )
{
  return WatariUsbRealOps ()->Read32 ((UINTN)Address);
}

STATIC
VOID
PhyWr (
  IN VOID     *Ctx,
  IN WPY_U64  Address,
  IN WPY_U32  Value
  )
{
  WatariUsbRealOps ()->Write32 ((UINTN)Address, Value);
}

STATIC
const char *
OpPhyCycle (
  IN VOID  *Ctx
  )
{
  WPY_IO     Io;
  WPY_WORDS  W;
  unsigned   Bad;
  int        Rc;

  Io.Read32  = PhyRd;
  Io.Write32 = PhyWr;
  Io.Delay   = CoreDelay;
  Io.Ctx     = NULL;
  WpyRead (&Io, &W);
  Line ("USB: phy usbctl=%08x ctl=%08x sig=%08x misc=%08x", W.Usbctl, W.Ctl, W.Sig, W.Misctune);
  Line ("USB: pipe mux=%08x aon=%08x ovr=%08x", W.Mux, W.AonGen, W.Override);
  Paint ("USB: RUNG C: PHY CYCLE");
  WatariDmaDartRemember (&mBring);
  Rc = WpyCycle (&Io, &Bad);                   /* no DWC3 / xHCI / DART access, and no console output, until it returns */
  gBS->Stall (10000);
  WpyRead (&Io, &W);
  Line ("USB: phy after sig=%08x aon=%08x rc=%d bad=%u", W.Sig, W.AonGen, Rc, Bad);
  Paint (mFooter);
  if (Rc != 0) {
    return (Rc == -1) ? "PHY host field read-back" : "PHY write refused";
  }

  if (Reg (WUH_DWC3_GSNPSID) != mGsnpsid) {
    return "DWC3 ID after PHY cycle";
  }

  if (!WatariDmaDartUnchanged (&mBring)) {
    return "DART after PHY cycle";
  }

  return NULL;
}

STATIC
int
OpPrologue (
  IN VOID  *Ctx
  )
{
  WUH_CFG  Cfg;
  WUH_IO   Io;

  ZeroMem (&Cfg, sizeof Cfg);
  Cfg.Dwc3Base = mDwc3Base;
  Io.Read32    = PhyRd;
  Io.Write32   = PhyWr;
  Io.Delay     = CoreDelay;
  Io.Ctx       = NULL;
  return WuhPrologue (&Cfg, &Io) ? 0 : 1;
}

STATIC
int
OpHostInit (
  IN VOID  *Ctx,
  IN int   Profile
  )
{
  return WatariDmaHostInit ("g3", &mNode, Profile, QuietLine, &mBring) ? 0 : 1;
}

STATIC
int
OpRegister (
  IN VOID  *Ctx
  )
{
  if (!WatariDmaRegister ("g3", &mNode, EmitLine, &mBring)) {
    return 1;
  }

  mXhciHandle = mBring.XhciHandle;
  return 0;
}

STATIC
int
OpStart (
  IN VOID  *Ctx
  )
{
  EFI_STATUS  Status;

  Paint ("USB: WATCHING THE PORTS, 10 S");
  Status = gBS->ConnectController (mXhciHandle, NULL, NULL, TRUE);
  if (EFI_ERROR (Status)) {
    Line ("USB: connect %r", Status);
  }

  return EFI_ERROR (Status) ? 1 : 0;
}

STATIC
unsigned
OpNumPorts (
  IN VOID  *Ctx
  )
{
  return Reg (WUH_XHCI_HCSPARAMS1) >> 24;
}

STATIC
UINT32
PortOffset (
  IN unsigned  Port
  )
{
  return (Reg (0) & 0xff) + WUH_OP_PORTSC + 0x10 * Port;
}

STATIC
WUL_U32
OpReadPortsc (
  IN VOID      *Ctx,
  IN unsigned  Port
  )
{
  return Reg (PortOffset (Port));
}

STATIC
VOID
OpWritePortsc (
  IN VOID      *Ctx,
  IN unsigned  Port,
  IN WUL_U32   Value
  )
{
  EFI_TPL  OldTpl;

  OldTpl = gBS->RaiseTPL (TPL_NOTIFY);          /* XhciDxe's own port accesses run below this */
  WatariUsbRealOps ()->Write32 ((UINTN)mDwc3Base + PortOffset (Port), Value);
  gBS->RestoreTPL (OldTpl);
}

STATIC
unsigned
OpNowMs (
  IN VOID  *Ctx
  )
{
  return (unsigned)DivU64x32 (GetTimeInNanoSecond (GetPerformanceCounter ()), 1000000);
}

STATIC
VOID
OpDelayMs (
  IN VOID      *Ctx,
  IN unsigned  Ms
  )
{
  gBS->Stall (Ms * 1000);
}

STATIC
int
OpDartError (
  IN VOID  *Ctx
  )
{
  return WatariDmaDartError (&mBring) ? 1 : 0;
}

//
// The speed ID of a device, from the Slot Context the controller keeps for it (0 = not found): the root port and the route are
// the USB nodes of its device path.
//
STATIC
unsigned
DeviceSpeed (
  IN EFI_HANDLE  Handle
  )
{
  EFI_DEVICE_PATH_PROTOCOL  *Path;
  UINT32                    Route;
  UINT32                    CapLength, MaxSlots, Slot;
  UINT64                    Dcbaap;
  CONST UINT64              *Array;
  CONST UINT32              *Context;
  unsigned                  Tier, RootPort, Speed;

  if (EFI_ERROR (gBS->HandleProtocol (Handle, &gEfiDevicePathProtocolGuid, (VOID **)&Path))) {
    return 0;
  }

  Tier     = 0;
  RootPort = 0;
  Route    = 0;
  for ( ; !IsDevicePathEnd (Path); Path = NextDevicePathNode (Path)) {
    if ((DevicePathType (Path) != MESSAGING_DEVICE_PATH) || (DevicePathSubType (Path) != MSG_USB_DP)) {
      continue;
    }

    if (Tier == 0) {
      RootPort = ((USB_DEVICE_PATH *)Path)->ParentPortNumber + 1u;
    } else if (Tier <= 5) {
      Route |= (UINT32)((((USB_DEVICE_PATH *)Path)->ParentPortNumber + 1u) & 0xf) << (4 * (Tier - 1));
    }

    Tier++;
  }

  CapLength = Reg (0) & 0xff;
  MaxSlots  = Reg (WUH_XHCI_HCSPARAMS1) & 0xff;
  Dcbaap    = Reg (CapLength + 0x30) | LShiftU64 (Reg (CapLength + 0x34), 32);
  Array     = (CONST UINT64 *)(UINTN)(Dcbaap & ~0x3fULL);
  if (Array == NULL) {
    return 0;
  }

  for (Slot = 1; Slot <= MaxSlots; Slot++) {
    if (Array[Slot] == 0) {
      continue;
    }

    Context = (CONST UINT32 *)(UINTN)(Array[Slot] & ~0x3fULL);
    Speed   = WulSlotSpeed (Context[0], Context[1], RootPort, Route);
    if (Speed != 0) {
      return Speed;
    }
  }

  return 0;
}

//
// One line per device (the handle of its interface 0), storage or not: a board acting as a USB gadget is a device too.
//
STATIC
VOID
ListDevices (
  VOID
  )
{
  EFI_HANDLE                    *Handles;
  EFI_USB_IO_PROTOCOL           *UsbIo;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  EFI_USB_DEVICE_DESCRIPTOR     Device;
  UINTN                         Count, I, Found;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &Count, &Handles))) {
    return;
  }

  Found = 0;
  for (I = 0; I < Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiUsbIoProtocolGuid, (VOID **)&UsbIo)) ||
        EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &If)) || (If.InterfaceNumber != 0) ||
        EFI_ERROR (UsbIo->UsbGetDeviceDescriptor (UsbIo, &Device)))
    {
      continue;
    }

    if (++Found <= MAX_DEVICE_LINES) {
      Line (
        "USB: dev %04x:%04x speed=%a class=%02x if=%02x/%02x/%02x",
        Device.IdVendor,
        Device.IdProduct,
        WulSpeedName (DeviceSpeed (Handles[I])),
        Device.DeviceClass,
        If.InterfaceClass,
        If.InterfaceSubClass,
        If.InterfaceProtocol
        );
    }
  }

  if (Found > MAX_DEVICE_LINES) {
    Line ("USB: and %d more devices", (INT32)(Found - MAX_DEVICE_LINES));
  }

  FreePool (Handles);
}

STATIC
unsigned
OpEnumerate (
  IN VOID  *Ctx
  )
{
  STICK    Sticks[MAX_CANDIDATES];
  UINTN    NumSticks, Count, Hubs, I;
  EFI_TPL  OldTpl;

  Paint ("USB: LOOKING FOR DEVICES");
  WaitForSticks (Sticks);
  OldTpl = gBS->RaiseTPL (TPL_CALLBACK);      /* as RunG3: no hub timer may free the UsbIo we hold */
  ListDevices ();
  ScanUsb (&Count, &Hubs, Sticks, &NumSticks);
  if (NumSticks == 0) {
    Line ("USB: no mass storage: no stick test");
  }

  for (I = 0; I < NumSticks; I++) {
    Paint ("USB: READING");
    if (ReadStick (&Sticks[I])) {
      break;
    }
  }

  RingLines ();
  gBS->RestoreTPL (OldTpl);
  Paint (mFooter);
  return (unsigned)Count;
}

//
// Clear USBCMD.RS and nothing else; the engine polls HCH before OpStop.
//
STATIC
VOID
OpClearRun (
  IN VOID  *Ctx
  )
{
  UINT32  Cap, Cmd;

  Cap = Reg (0);
  if (Cap == MAX_UINT32) {
    return;
  }

  Cmd = Reg ((Cap & 0xff) + WUH_OP_USBCMD);
  if (Cmd != MAX_UINT32) {
    WatariUsbRealOps ()->Write32 ((UINTN)mDwc3Base + (Cap & 0xff) + WUH_OP_USBCMD, Cmd & ~(UINT32)WUH_USBCMD_RS);
  }
}

STATIC
int
OpStop (
  IN VOID  *Ctx
  )
{
  //
  // XhciDxe's Disable Slot commands fail at once on a halted controller (XhcCheckUrbResult tests XhcIsHalt first) [verified:
  // MdeModulePkg XhciSched.c]: its "Disable Slot Command Failed" debug lines are expected.
  //
  Paint ("USB: STOPPING THE USB DRIVER");
  return EFI_ERROR (gBS->DisconnectController (mXhciHandle, NULL, NULL)) ? 1 : 0;
}

STATIC
VOID
OpRelease (
  IN VOID  *Ctx
  )
{
  EFI_STATUS  Status;
  VOID        *Device;

  Status = gBS->HandleProtocol (mXhciHandle, &gEdkiiNonDiscoverableDeviceProtocolGuid, &Device);
  if (!EFI_ERROR (Status)) {
    Status = gBS->UninstallProtocolInterface (mXhciHandle, &gEdkiiNonDiscoverableDeviceProtocolGuid, Device);
  }

  if (EFI_ERROR (Status)) {
    Line ("USB: unregister FAIL %r", Status);
  }
}

STATIC CONST WUL_OPS  mLadderOps = {
  OpRegs,     OpHostMode,  OpStatus,      OpPhyCycle,   OpPrologue, OpHostInit, OpRegister, OpStart,  OpNumPorts, OpReadPortsc,
  OpWritePortsc, OpNowMs,  OpDelayMs,     OpDartError,  OpEnumerate, OpStop,    OpRelease,  LadderLine, LadderLog, LadderKeep, OpClearRun, NULL
};

//
// One optional string property of the layer's node: NULL when absent.
//
STATIC
CONST CHAR8 *
NodeString (
  IN  FDT_CLIENT_PROTOCOL  *FdtClient,
  IN  INT32                Node,
  IN  CONST CHAR8          *Name,
  OUT UINT32               *Size
  )
{
  CONST VOID  *Prop;

  if (EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, Node, Name, &Prop, Size))) {
    return NULL;
  }

  return Prop;
}

//
// The boot-argument side of the ladder (from the guest FDT) and the controller check. Sets mRefusal; touches no hardware.
//
STATIC
VOID
LadderConfig (
  VOID
  )
{
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                Node;
  CONST CHAR8          *Value;
  CONST UINT32         *Cells;
  CONST CHAR8          *Names;
  UINT32               Size, NamesSize, RegSize, Off, I;
  UINT64               Base, Len;
  UINT32               Windows;

  mRefusal = NULL;
  ZeroMem (&mSelect, sizeof mSelect);
  if ((mNode.Ctl != LADDER_CTL) || (mNode.Dwc3Base != LADDER_DWC3_BASE)) {
    mRefusal = "controller is not 1 at 0x502280000";
    return;
  }

  if ((mNode.DartBase[0] != LADDER_DART0_BASE) || (mNode.DartBase[1] != LADDER_DART1_BASE)) {
    mRefusal = "DARTs are not controller 1's";
    return;
  }

  if (EFI_ERROR (gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient)) ||
      EFI_ERROR (FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &Node)))
  {
    mRefusal = "no node";
    return;
  }

  Size  = 0;
  Value = NodeString (FdtClient, Node, "watari,rung", &Size);
  if (WulParseRung (Value, Size, &mSelect.Only) != 0) {
    mRefusal = "bad watari,rung";
    return;
  }

  Value = NodeString (FdtClient, Node, "watari,usb-phy", &Size);
  if (Value == NULL) {
    return;
  }

  if ((Size != sizeof "host") || (AsciiStrCmp (Value, "host") != 0)) {
    mRefusal = "bad watari,usb-phy";
    return;
  }

  //
  // Rung C: the two windows must be in the node, under their names and at controller 1's addresses.
  //
  Names = NodeString (FdtClient, Node, "reg-names", &NamesSize);
  Cells = (CONST UINT32 *)NodeString (FdtClient, Node, "reg", &RegSize);
  Windows = 0;
  if ((Names != NULL) && (Cells != NULL) && (NamesSize != 0) && (Names[NamesSize - 1] == 0)) {
    for (I = 0, Off = 0; (I < RegSize / 16) && (Off < NamesSize); I++, Off += (UINT32)AsciiStrLen (Names + Off) + 1) {
      Base = WatariUsbReadBe64 (Cells + 4 * I);
      Len  = WatariUsbReadBe64 (Cells + 4 * I + 2);
      if (Len != WPY_WINDOW_LEN) {
        continue;
      }

      if ((AsciiStrCmp (Names + Off, "usb2phy") == 0) && (Base == WPY_PHY_BASE)) {
        Windows |= 1;
      } else if ((AsciiStrCmp (Names + Off, "pipe") == 0) && (Base == WPY_PIPE_BASE)) {
        Windows |= 2;
      }
    }
  }

  if ((Windows != 3) || EFI_ERROR (WatariUsbMapWindow (WPY_PHY_BASE, WPY_WINDOW_LEN)) ||
      EFI_ERROR (WatariUsbMapWindow (WPY_PIPE_BASE, WPY_WINDOW_LEN)))
  {
    mRefusal = "PHY windows missing or wrong";
    return;
  }

  mSelect.PhyAllowed = 1;
}

//
// Entry: refusals and the DART verdict. Nothing is registered and nothing is written before RunG3.
//
STATIC
EFI_STATUS
LadderEntry (
  VOID
  )
{
  EFI_STATUS  Status;

  if (mNode.Mode == WATARI_USB_MODE_DMA) {
    LadderConfig ();
    if (mRefusal != NULL) {
      Line ("USB: ladder REFUSED: %a", mRefusal);
      return EFI_SUCCESS;
    }
  }

  Status = WatariDmaPrepare ("g3", &mNode, EmitLine, &mBring);
  if (!EFI_ERROR (Status)) {
    mCoherent = mBring.Coherent;
    mDwc3Base = mBring.Dwc3Base;
    if (!mBring.DartOk) {
      mRefusal = "DART verdict";
    }
  }

  return Status;
}

STATIC
VOID
LadderRun (
  VOID
  )
{
  WUL_RESULT  Result;

  if (mRefusal != NULL) {
    AsciiSPrint (mResult, sizeof mResult, "USB: RESULT no rung ran: %a", mRefusal);
    return;
  }

  ZeroMem (&Result, sizeof Result);
  mLineCap = WulLineCap (0);
  WulRun (&mLadderOps, &mSelect, &Result);
  mNotHalted = (BOOLEAN)(Result.NotHalted != 0);
  AsciiStrCpyS (mResult, sizeof mResult, Result.Text);
}

#endif
