/** @file
  Watari Boot, watari-usb U-1: the EDK2 glue of WatariUsbPlatformLib: WatariUsbGetNode (FdtClientProtocol -> the pure parser) and
  WatariUsbRealOps (volatile MMIO, a DSB after each write). The parser itself is in WatariUsbPlatformCore.c.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/FdtClient.h>

#include <Library/ArmLib.h>
#include <Library/BaseLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/WatariUsbPlatformLib.h>

/* Root cells: the node sits directly under the root and the layer writes #address-cells = #size-cells = 2 there [verified:
 * el2/vgic/fdt_build.c:381-382]. Read from node 0 as WatariDwc3HostDxe does. A failed read or a wrong size returns 0, which the parser
 * refuses (UNSUPPORTED). */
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

UINT32
WatariUsbReadBe32 (
  IN CONST UINT32  *P
  )
{
  return SwapBytes32 (*P);
}

UINT64
WatariUsbReadBe64 (
  IN CONST UINT32  *P
  )
{
  return LShiftU64 ((UINT64)SwapBytes32 (P[0]), 32) | SwapBytes32 (P[1]);
}

EFI_STATUS
WatariUsbMapWindow (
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

  //
  // UC only: the GCD refuses attributes that are not in the capabilities given to AddMemorySpace (EFI_UNSUPPORTED), and the
  // ARM MMU library maps device memory never-executable anyway.
  //
  return gDS->SetMemorySpaceAttributes (Base, Length, EFI_MEMORY_UC);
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
  P.AddressCells = ReadRootCells (FdtClient, "#address-cells");
  P.SizeCells    = ReadRootCells (FdtClient, "#size-cells");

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
