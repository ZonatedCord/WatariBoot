/** @file
  Watari Boot, watari-usb U-1: the EDK2 glue of WatariUsbPlatformLib: WatariUsbGetNode (FdtClientProtocol -> the pure parser) and
  WatariUsbRealOps (volatile MMIO, a DSB after each write). The parser itself is in WatariUsbPlatformCore.c.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/FdtClient.h>

#include <Library/ArmLib.h>
#include <Library/DebugLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/WatariUsbPlatformLib.h>

#define WATARI_USB_COMPATIBLE  "watari,usb-host"

/* The node sits directly under the root; the layer writes #address-cells = #size-cells = 2 there [verified: el2/vgic/fdt_build.c:381-382].
 * FDT_CLIENT_PROTOCOL has no parent accessor [hypothesis: from the protocol's member list, as used by the sibling drivers], so the
 * values are passed as constants and the parser still refuses anything else if this ever changes. */
#define WATARI_ROOT_CELLS  2

STATIC
UINT32
RealRead32 (
  IN UINTN  Address
  )
{
  return MmioRead32 (Address);
}

STATIC
VOID
RealWrite32 (
  IN UINTN   Address,
  IN UINT32  Value
  )
{
  MmioWrite32 (Address, Value);
  ArmDataSynchronizationBarrier ();
}

STATIC
VOID
RealDelayUs (
  IN UINTN  Microseconds
  )
{
  gBS->Stall (Microseconds);
}

STATIC CONST WATARI_MMIO_OPS  mRealOps = {
  RealRead32,
  RealWrite32,
  RealDelayUs
};

CONST WATARI_MMIO_OPS *
WatariUsbRealOps (
  VOID
  )
{
  return &mRealOps;
}

EFI_STATUS
WatariUsbGetNode (
  OUT WATARI_USB_NODE  *Node
  )
{
  EFI_STATUS           Status;
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                FdtNode;
  CONST VOID           *Prop;
  UINT32               Size;
  WUPL_NODE_PROPS      P;

  if (Node == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;                       /* no FDT client: no node can be read */
  }

  Status = FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &FdtNode);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;
  }

  P.CompatFound  = TRUE;
  P.AddressCells = WATARI_ROOT_CELLS;
  P.SizeCells    = WATARI_ROOT_CELLS;

  P.Mode = NULL; P.ModeSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,mode", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.Mode = (CONST CHAR8 *)Prop; P.ModeSize = Size;
  }

  P.Ctl = NULL; P.CtlSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,ctl", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.Ctl = Prop; P.CtlSize = Size;
  }

  P.Gsiv = NULL; P.GsivSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,gsiv", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.Gsiv = Prop; P.GsivSize = Size;
  }

  P.Powered = NULL; P.PoweredSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,powered", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.Powered = Prop; P.PoweredSize = Size;
  }

  P.Reg = NULL; P.RegSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "reg", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.Reg = Prop; P.RegSize = Size;
  }

  P.RegNames = NULL; P.RegNamesSize = 0;
  Status = FdtClient->GetNodeProperty (FdtClient, FdtNode, "reg-names", &Prop, &Size);
  if (!EFI_ERROR (Status)) {
    P.RegNames = (CONST CHAR8 *)Prop; P.RegNamesSize = Size;
  }

  return WuplParseNode (&P, Node);
}
