/** @file
  Watari Boot, watari-spi-kbd K-7: the EDK2 glue of WatariSpiKbdPlatformLib: WatariSpiKbdGetNode (FdtClientProtocol -> the pure parser),
  WatariSpiKbdRealOps (volatile MMIO, a DSB after each write) and WatariSpiKbdMapWindow. The parser itself is in WatariSpiKbdPlatformCore.c.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/FdtClient.h>

#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/WatariSpiKbdPlatformLib.h>

/* Root cells: the node sits directly under the root and the layer writes #address-cells = #size-cells = 2 there [verified:
 * el2/vgic/fdt_build.c root block]. A failed read or a wrong size returns 0, which the parser refuses (UNSUPPORTED). */
STATIC
UINT32
ReadRootCells (
  IN FDT_CLIENT_PROTOCOL  *FdtClient,
  IN CONST CHAR8          *Name
  )
{
  CONST UINT8  *P;
  VOID         *Prop;
  UINT32       Size;

  if (EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, 0, Name, (CONST VOID **)&Prop, &Size)) || (Size != 4)) {
    return 0;
  }

  P = (CONST UINT8 *)Prop;
  return ((UINT32)P[0] << 24) | ((UINT32)P[1] << 16) | ((UINT32)P[2] << 8) | P[3];
}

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

STATIC CONST WATARI_SPIKBD_MMIO_OPS  mRealOps = {
  RealRead32,
  RealWrite32,
  RealDelayUs
};

CONST WATARI_SPIKBD_MMIO_OPS *
WatariSpiKbdRealOps (
  VOID
  )
{
  return &mRealOps;
}

EFI_STATUS
WatariSpiKbdMapWindow (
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
    return EFI_ACCESS_DENIED;                   /* RAM or reserved memory: never touch it */
  }

  return gDS->SetMemorySpaceAttributes (Base, Length, EFI_MEMORY_UC);
}

/* Fetch one property; leaves *Out NULL and *Size 0 when absent. Returns whether it was present. */
STATIC
BOOLEAN
GetProp (
  IN  FDT_CLIENT_PROTOCOL  *FdtClient,
  IN  INT32                FdtNode,
  IN  CONST CHAR8          *Name,
  OUT CONST VOID           **Out,
  OUT UINT32               *Size
  )
{
  CONST VOID  *Prop;
  UINT32      Len;

  *Out  = NULL;
  *Size = 0;
  if (EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, FdtNode, Name, &Prop, &Len))) {
    return FALSE;
  }

  *Out  = Prop;
  *Size = Len;
  return TRUE;
}

EFI_STATUS
WatariSpiKbdGetNode (
  OUT WATARI_SPIKBD_NODE  *Node
  )
{
  EFI_STATUS           Status;
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                FdtNode;
  INT32                Other;
  CONST VOID           *Prop;
  UINT32               Size;
  WSKP_NODE_PROPS      P;

  if (Node == NULL) {
    return EFI_INVALID_PARAMETER;
  }

  Status = gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;                       /* no FDT client: no node can be read */
  }

  Status = FdtClient->FindCompatibleNode (FdtClient, WATARI_SPIKBD_COMPATIBLE, &FdtNode);
  if (EFI_ERROR (Status)) {
    return EFI_NOT_FOUND;
  }

  ZeroMem (&P, sizeof (P));
  P.CompatFound  = TRUE;
  P.AddressCells = ReadRootCells (FdtClient, "#address-cells");
  P.SizeCells    = ReadRootCells (FdtClient, "#size-cells");

  /* a second node with the same compatible: refused (the parser returns UNSUPPORTED) */
  P.Duplicate = !EFI_ERROR (FdtClient->FindNextCompatibleNode (FdtClient, WATARI_SPIKBD_COMPATIBLE, FdtNode, &Other));

  if (GetProp (FdtClient, FdtNode, "watari,mode", &Prop, &Size)) { P.Mode = Prop; P.ModeSize = Size; }
  if (GetProp (FdtClient, FdtNode, "reg", &Prop, &Size)) { P.Reg = Prop; P.RegSize = Size; }
  if (GetProp (FdtClient, FdtNode, "reg-names", &Prop, &Size)) { P.RegNames = Prop; P.RegNamesSize = Size; }
  if (GetProp (FdtClient, FdtNode, "watari,pins", &Prop, &Size)) { P.Pins = Prop; P.PinsSize = Size; }
  if (GetProp (FdtClient, FdtNode, "watari,pin-ctrls", &Prop, &Size)) { P.PinCtrls = Prop; P.PinCtrlsSize = Size; }
  if (GetProp (FdtClient, FdtNode, "watari,gsiv", &Prop, &Size)) { P.Gsiv = Prop; P.GsivSize = Size; P.GsivPresent = TRUE; }
  if (GetProp (FdtClient, FdtNode, "watari,powered", &Prop, &Size)) { P.Powered = Prop; P.PoweredSize = Size; }
  if (GetProp (FdtClient, FdtNode, "watari,layout", &Prop, &Size)) { P.Layout = Prop; P.LayoutSize = Size; }
  if (GetProp (FdtClient, FdtNode, "watari,regmap", &Prop, &Size)) { P.Regmap = Prop; P.RegmapSize = Size; }

  return WskpParseNode (&P, Node);
}
