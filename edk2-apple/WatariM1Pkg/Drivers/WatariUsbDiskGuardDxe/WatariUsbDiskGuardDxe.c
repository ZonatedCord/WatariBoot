/** @file
  Watari Boot, watari-usb U-32b: WatariUsbDiskGuardDxe, the EDK2 glue around WatariUsbGuardCore (all decisions are in the core and are
  host-tested with a fake device: tests/). This file only (1) counts the USB devices, (2) waits for the bus to settle, (3) forwards the
  unit reports of WatariUsbMassStorageDxe, (4) publishes the approval. Not compiled in any flavour yet; not built against EDK2 tonight.

  Census: every handle with EFI_USB_IO_PROTOCOL and a USB node in its device path is one interface; a device is the device path up to
  (not including) the interface number and any logical-unit node. A handle without a USB node is the root hub and is skipped
  [hypothesis: UsbBusDxe puts the root-hub UsbIo on the controller handle, whose path has no USB node; check on bench B (U-39)].
  A hub interface (class 9), or any class but 8, refuses.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/DevicePath.h>
#include <Protocol/UsbIo.h>
#include <Protocol/WatariUsbDiskGuard.h>
#include <IndustryStandard/Usb.h>
#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/DevicePathLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include "WatariUsbGuardCore.h"

#define SETTLE_MS         5000   /* [hypothesis: 5 s or more, G5-ARCHITECTURE 4.1; the value comes from the bench] */
#define MAX_WAIT_MS       30000  /* no stable bus within this: refuse */
#define STEP_MS           100
#define SCAN_PERIOD_100NS 10000000ULL   /* 1 s */
#define MAX_HANDLES       32

STATIC_ASSERT (sizeof (WATARI_USB_DISK_IDENT) == sizeof (WGC_IDENT), "ident layout");
STATIC_ASSERT (WATARI_USB_DISK_PATH_MAX == WGC_PATH_MAX, "path size");

STATIC WGC_GUARD                          mGuard;
STATIC WATARI_USB_DISK_GUARD_PROTOCOL     mService;
STATIC WATARI_USB_DISK_APPROVED_PROTOCOL  mApproved;
STATIC BOOLEAN                            mApprovedInstalled;
STATIC UINT64                             mSignature;
STATIC UINTN                              mSettleMs;   /* ms the census has been unchanged (counted by Decide) */   /* census signature: changes whenever a device or interface appears or goes */

/* FNV-1a over the device path up to the logical-unit node, interface numbers zeroed. Returns the interface number of the last USB node,
   or -1 when the path has no USB node. */
STATIC
INTN
DeviceKey (
  IN  EFI_DEVICE_PATH_PROTOCOL  *Path,
  OUT UINT64                    *Key
  )
{
  UINT64  H = 0xcbf29ce484222325ULL;
  INTN    If = -1;
  UINTN   I, Len;
  UINT8   Node[256];

  while (Path != NULL && !IsDevicePathEnd (Path)) {
    Len = DevicePathNodeLength (Path);
    if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_DEVICE_LOGICAL_UNIT_DP) {
      break;
    }

    if (Len > sizeof Node) {
      return -1;
    }

    CopyMem (Node, Path, Len);
    if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_USB_DP && Len == sizeof (USB_DEVICE_PATH)) {
      If = ((USB_DEVICE_PATH *)Path)->InterfaceNumber;
      ((USB_DEVICE_PATH *)Node)->InterfaceNumber = 0;
    }

    for (I = 0; I < Len; I++) {
      H = (H ^ Node[I]) * 0x100000001b3ULL;
    }

    Path = NextDevicePathNode (Path);
  }

  *Key = H;
  return If;
}

/* Walk every UsbIo handle: record its interface, and tell the core which devices are still there. */
STATIC
VOID
Scan (
  VOID
  )
{
  EFI_HANDLE                 *H = NULL;
  UINTN                      N = 0, I, K = 0;
  UINT64                     Keys[MAX_HANDLES], Sig = 0, Key;
  EFI_USB_IO_PROTOCOL        *UsbIo;
  EFI_DEVICE_PATH_PROTOCOL   *Path;
  EFI_USB_INTERFACE_DESCRIPTOR  Desc;
  WGC_IF_CLASS               Class;
  INTN                       If;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &N, &H))) {
    N = 0;
  }

  for (I = 0; I < N; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiDevicePathProtocolGuid, (VOID **)&Path)) ||
        EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiUsbIoProtocolGuid, (VOID **)&UsbIo)))
    {
      continue;
    }

    If = DeviceKey (Path, &Key);
    if (If < 0) {
      continue;   /* the root hub */
    }

    if (EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &Desc))) {
      Class = WgcIfOther;   /* cannot tell: fail closed */
    } else {
      Class = (Desc.InterfaceClass == USB_MASS_STORE_CLASS) ? WgcIfMass : (Desc.InterfaceClass == USB_HUB_CLASS_CODE) ? WgcIfHub : WgcIfOther;
    }

    WgcGuardInterface (&mGuard, Key, (UINT32)If, Class);
    if (K < MAX_HANDLES) {
      Keys[K++] = Key;
    }

    Sig += (Key ^ ((UINT64)If << 56) ^ ((UINT64)Class << 52)) * 0x9e3779b97f4a7c15ULL;
  }

  if (H != NULL) {
    FreePool (H);
  }

  WgcGuardPrune (&mGuard, Keys, (WDC_U32)K);
  if (Sig != mSignature) {
    mSignature = Sig;
    mSettleMs  = 0;
  }
}

STATIC
VOID
EFIAPI
OnTimer (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Scan ();   /* a device that appears after the decision revokes the approval in the core */
}

STATIC
EFI_STATUS
EFIAPI
ReportUnit (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN EFI_DEVICE_PATH_PROTOCOL        *UnitPath,
  IN BOOLEAN                         Approved,
  IN CONST WATARI_USB_DISK_IDENT     *Ident OPTIONAL
  )
{
  UINT64  Key;

  if (UnitPath == NULL || DeviceKey (UnitPath, &Key) < 0) {
    return EFI_INVALID_PARAMETER;
  }

  WgcGuardUnit (&mGuard, Key, Approved ? DiskApproved : DiskUnreadable, Approved ? (CONST WGC_IDENT *)Ident : NULL);
  return EFI_SUCCESS;
}

STATIC
BOOLEAN
EFIAPI
IsApproved (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN CONST WATARI_USB_DISK_IDENT     *Ident
  )
{
  return WgcGuardIsApproved (&mGuard, (CONST WGC_IDENT *)Ident) ? TRUE : FALSE;
}

STATIC
VOID
EFIAPI
Revoke (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN CONST WATARI_USB_DISK_IDENT     *Ident
  )
{
  WgcGuardRevoke (&mGuard, (CONST WGC_IDENT *)Ident);
}

STATIC
BOOLEAN
EFIAPI
StillApproved (
  IN WATARI_USB_DISK_APPROVED_PROTOCOL  *This
  )
{
  return WgcGuardIsApproved (&mGuard, (CONST WGC_IDENT *)&This->Ident) ? TRUE : FALSE;
}

STATIC
EFI_STATUS
EFIAPI
Decide (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This
  )
{
  UINTN       Waited = 0;
  WGC_STATE   S;
  EFI_HANDLE  Handle = NULL;

  /* Wait until the census has not changed for SETTLE_MS (the timer scan resets mSettleMs), or MAX_WAIT_MS passed: then the bus never
     settled and Decide(not settled) cannot approve; the second call below latches the refusal. */
  mSettleMs = 0;
  while (mSettleMs < SETTLE_MS && Waited < MAX_WAIT_MS) {
    Scan ();
    gBS->Stall (STEP_MS * 1000);
    mSettleMs += STEP_MS;
    Waited    += STEP_MS;
  }

  S = WgcGuardDecide (&mGuard, mSettleMs >= SETTLE_MS);
  if (S == WgcCollecting) {
    WgcGuardDecide (&mGuard, 1);   /* never settled: take the decision on what is there, which refuses on any doubt */
    S = mGuard.State == WgcApproved ? WgcRefused : mGuard.State;
    if (mGuard.State == WgcApproved) {
      WgcGuardRevoke (&mGuard, &mGuard.Approved);   /* an approval reached without a settled bus is not given */
    }
  }

  if (S != WgcApproved) {
    Print (L"USB: disk REFUSED (%a)\n", WgcReasonName (mGuard.Reason));
    DEBUG ((DEBUG_ERROR, "USB: disk REFUSED (%a)\n", WgcReasonName (mGuard.Reason)));
    return EFI_ACCESS_DENIED;
  }

  if (!mApprovedInstalled) {
    mApproved.Revision      = 1;
    mApproved.StillApproved = StillApproved;
    CopyMem (&mApproved.Ident, &mGuard.Approved, sizeof (WATARI_USB_DISK_IDENT));
    if (EFI_ERROR (gBS->InstallProtocolInterface (&Handle, &gWatariUsbDiskApprovedProtocolGuid, EFI_NATIVE_INTERFACE, &mApproved))) {
      return EFI_DEVICE_ERROR;
    }

    mApprovedInstalled = TRUE;
    Print (L"USB: disk approved\n");
  }

  return EFI_SUCCESS;
}

EFI_STATUS
EFIAPI
WatariUsbDiskGuardEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Timer;
  EFI_HANDLE  Handle = NULL;

  WgcGuardInit (&mGuard);
  mService.Revision   = 1;
  mService.ReportUnit = ReportUnit;
  mService.IsApproved = IsApproved;
  mService.Revoke     = Revoke;
  mService.Decide     = Decide;

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnTimer, NULL, &Timer);
  if (!EFI_ERROR (Status)) {
    Status = gBS->SetTimer (Timer, TimerPeriodic, SCAN_PERIOD_100NS);
  }

  if (EFI_ERROR (Status)) {
    return Status;
  }

  return gBS->InstallProtocolInterface (&Handle, &gWatariUsbDiskGuardProtocolGuid, EFI_NATIVE_INTERFACE, &mService);
}
