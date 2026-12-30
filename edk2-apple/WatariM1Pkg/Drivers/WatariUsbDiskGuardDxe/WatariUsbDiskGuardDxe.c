/** @file
  Watari Boot, watari-usb U-32b: WatariUsbDiskGuardDxe, the EDK2 glue around WatariUsbGuardCore (all decisions are in the core and are
  host-tested with a fake device: tests/). This file only (1) counts the USB devices, (2) waits for the bus to settle, (3) forwards the
  unit reports of WatariUsbMassStorageDxe, (4) publishes the approval. Not compiled in any flavour yet; not built against EDK2 tonight.

  Census: every handle with EFI_USB_IO_PROTOCOL and a USB node in its device path is one interface; a device is the device path up to
  (not including) the interface number and any logical-unit node. A handle without a USB node is the root hub and is skipped
  [hypothesis: UsbBusDxe puts the root-hub UsbIo on the controller handle, whose path has no USB node; check on bench B (U-39)].
  A hub interface (class 9), or any class but 8, refuses. Built with WATARI_USB_ALLOW_HUBS (tools/build-edk2-m1.sh --usb-hubs, default
  off) a device that is only a hub, or only a USB-C billboard without endpoints, is passed over; everything else is as strict.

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

#ifdef WATARI_USB_ALLOW_HUBS
/* TEST build: the disk may sit behind two hubs. Each hop (hub, then what hangs on it) restarts the window, and there is no decision
   while only hubs are there, up to MAX_WAIT_MS. [hypothesis: the values; no M1 run yet] */
#define SETTLE_MS         8000
#define MAX_WAIT_MS       60000
#else
#define SETTLE_MS         5000   /* [hypothesis: 5 s or more, G5-ARCHITECTURE 4.1; the value comes from the bench] */
#define MAX_WAIT_MS       30000  /* no stable bus within this: refuse */
#endif
#define STEP_MS           100
#define REFUSED_SHOW_MS   15000   /* how long the refusal line stays before the boot manager writes over it */
#define SCAN_PERIOD_100NS 10000000ULL   /* 1 s */
#define MAX_HANDLES       32
#define USB_HUB_CLASS_CODE  0x09   /* USB 2.0 table 9-8, base class 9 (UsbBusDxe/UsbHub.h defines the same) */
#define USB_BILLBOARD_CLASS_CODE  0x11   /* USB-C billboard; the owner's adapter reports 11/00/00 [verified: M1 photo, 2026-12-29] */

STATIC_ASSERT (sizeof (WATARI_USB_DISK_IDENT) == sizeof (WGC_IDENT), "ident layout");
STATIC_ASSERT (WATARI_USB_DISK_PATH_MAX == WGC_PATH_MAX, "path size");

STATIC WGC_GUARD                          mGuard;
STATIC WATARI_USB_DISK_GUARD_PROTOCOL     mService;
STATIC WATARI_USB_DISK_APPROVED_PROTOCOL  mApproved;
STATIC BOOLEAN                            mApprovedInstalled;
STATIC UINT64                             mSignature;
STATIC UINTN                              mSettleMs;   /* ms the census has been unchanged (counted by Decide) */   /* census signature: changes whenever a device or interface appears or goes */

/* The device identity: the device path bytes up to the logical-unit node, interface numbers zeroed, copied to Bytes; Key is FNV-1a of
   them (the core also compares the bytes in full). Returns the interface number of the last USB node, -1 for a well-formed path with no
   USB node (the root hub), -2 for a malformed or oversize path: the caller must refuse, never treat that as the root hub. */
STATIC
INTN
DeviceKey (
  IN  EFI_DEVICE_PATH_PROTOCOL  *Path,
  OUT UINT64                    *Key,
  OUT UINT8                     *Bytes,
  OUT UINT32                    *BytesLen
  )
{
  UINT64  H = 0xcbf29ce484222325ULL;
  INTN    If = -1;
  UINTN   I, Len, Total = 0, Nodes = 0;

  *BytesLen = 0;
  if (Path == NULL) {
    return -2;
  }

  while (!IsDevicePathEnd (Path)) {
    Len = DevicePathNodeLength (Path);
    if (Len < sizeof (EFI_DEVICE_PATH_PROTOCOL) || ++Nodes > 64) {
      return -2;
    }

    if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_DEVICE_LOGICAL_UNIT_DP) {
      break;
    }

    if (Total + Len > WATARI_USB_DISK_PATH_MAX) {
      return -2;
    }

    CopyMem (Bytes + Total, Path, Len);
    if (DevicePathType (Path) == MESSAGING_DEVICE_PATH && DevicePathSubType (Path) == MSG_USB_DP) {
      if (Len != sizeof (USB_DEVICE_PATH)) {
        return -2;
      }

      If = ((USB_DEVICE_PATH *)Path)->InterfaceNumber;
      ((USB_DEVICE_PATH *)(Bytes + Total))->InterfaceNumber = 0;
    }

    Total += Len;
    Path   = NextDevicePathNode (Path);
  }

  for (I = 0; I < Total; I++) {
    H = (H ^ Bytes[I]) * 0x100000001b3ULL;
  }

  *Key      = H;
  *BytesLen = (UINT32)Total;
  return If;
}

/* Walk every UsbIo handle: record its interface, and tell the core which devices are still there. Call at TPL_CALLBACK. */
STATIC
VOID
Scan (
  VOID
  )
{
  EFI_HANDLE                 *H = NULL;
  UINTN                      N = 0, I, K = 0;
  UINT64                     Keys[MAX_HANDLES], Sig = 0, Key;
  UINT8                      Bytes[WATARI_USB_DISK_PATH_MAX];
  UINT32                     BytesLen;
  EFI_USB_IO_PROTOCOL        *UsbIo;
  EFI_DEVICE_PATH_PROTOCOL   *Path;
  EFI_USB_INTERFACE_DESCRIPTOR  Desc;
  WGC_IF_CLASS               Class;
  INTN                       If;

  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, &N, &H))) {
    N = 0;
  }

  if (N > MAX_HANDLES) {
    WgcGuardRefuse (&mGuard, WgcrTooManyDevices);   /* never drop handles silently */
    N = MAX_HANDLES;
  }

  for (I = 0; I < N; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiUsbIoProtocolGuid, (VOID **)&UsbIo))) {
      continue;
    }

    if (EFI_ERROR (gBS->HandleProtocol (H[I], &gEfiDevicePathProtocolGuid, (VOID **)&Path))) {
      WgcGuardRefuse (&mGuard, WgcrMalformedPath);   /* a USB interface without a device path: cannot be placed */
      continue;
    }

    If = DeviceKey (Path, &Key, Bytes, &BytesLen);
    if (If == -2) {
      WgcGuardRefuse (&mGuard, WgcrMalformedPath);
      continue;
    }

    if (If < 0) {
      continue;   /* the root hub: well-formed path, no USB node */
    }

    if (EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &Desc))) {
      Class = WgcIfOther;   /* cannot tell: fail closed */
    } else {
      Class = (Desc.InterfaceClass == USB_MASS_STORE_CLASS) ? WgcIfMass : (Desc.InterfaceClass == USB_HUB_CLASS_CODE) ? WgcIfHub :
              (Desc.InterfaceClass == USB_BILLBOARD_CLASS_CODE && Desc.NumEndpoints == 0) ? WgcIfBillboard : WgcIfOther;
    }

    WgcGuardInterfaceP (&mGuard, Key, Bytes, BytesLen, (UINT32)If, Class);
    Keys[K++] = Key;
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
  UINT64   Key;
  UINT8    Bytes[WATARI_USB_DISK_PATH_MAX];
  UINT32   BytesLen;
  UINT32   Lun = 0;
  EFI_TPL  Tpl;
  EFI_DEVICE_PATH_PROTOCOL  *Node;

  Tpl = gBS->RaiseTPL (TPL_CALLBACK);   // serialize with the timer scan and Decide
  if (UnitPath == NULL || DeviceKey (UnitPath, &Key, Bytes, &BytesLen) < 0) {
    WgcGuardRefuse (&mGuard, WgcrMalformedPath);
    gBS->RestoreTPL (Tpl);
    return EFI_INVALID_PARAMETER;
  }

  for (Node = UnitPath; !IsDevicePathEnd (Node); Node = NextDevicePathNode (Node)) {   // DeviceKey checked the node lengths up to here
    if ((DevicePathType (Node) == MESSAGING_DEVICE_PATH) && (DevicePathSubType (Node) == MSG_DEVICE_LOGICAL_UNIT_DP) &&
        (DevicePathNodeLength (Node) == sizeof (DEVICE_LOGICAL_UNIT_DEVICE_PATH)))
    {
      Lun = ((DEVICE_LOGICAL_UNIT_DEVICE_PATH *)Node)->Lun;
      break;
    }
  }

  WgcGuardUnitLun (&mGuard, Key, Bytes, BytesLen, Lun, Approved ? DiskApproved : DiskUnreadable, Approved ? (CONST WGC_IDENT *)Ident : NULL);
  gBS->RestoreTPL (Tpl);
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
  BOOLEAN  R;
  EFI_TPL  Tpl = gBS->RaiseTPL (TPL_CALLBACK);

  R = WgcGuardIsApproved (&mGuard, (CONST WGC_IDENT *)Ident) ? TRUE : FALSE;
  gBS->RestoreTPL (Tpl);
  return R;
}

STATIC
VOID
EFIAPI
Revoke (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN CONST WATARI_USB_DISK_IDENT     *Ident
  )
{
  EFI_TPL  Tpl = gBS->RaiseTPL (TPL_CALLBACK);

  WgcGuardRevoke (&mGuard, (CONST WGC_IDENT *)Ident);
  gBS->RestoreTPL (Tpl);
}

STATIC
BOOLEAN
EFIAPI
StillApproved (
  IN WATARI_USB_DISK_APPROVED_PROTOCOL  *This
  )
{
  BOOLEAN  R;
  EFI_TPL  Tpl = gBS->RaiseTPL (TPL_CALLBACK);

  R = WgcGuardIsApproved (&mGuard, (CONST WGC_IDENT *)&This->Ident) ? TRUE : FALSE;
  gBS->RestoreTPL (Tpl);
  return R;
}

STATIC
EFI_STATUS
EFIAPI
Decide (
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This
  )
{
  UINTN       Waited = 0;
  EFI_TPL     Tpl;
  BOOLEAN     Done;
  WGC_STATE   S;
  EFI_HANDLE  Handle = NULL;
  UINTN       I;
  INT32       Hub = 0, Bill = 0, Mass = 0, Other = 0;

  /* Wait until the census has not changed for SETTLE_MS (the timer scan resets mSettleMs), or MAX_WAIT_MS passed: then the bus never
     settled and Decide(not settled) cannot approve; the second call below latches the refusal. */
#ifdef WATARI_USB_ALLOW_HUBS
  // Here and not at driver entry: the console does not exist yet there (Print asserts).
  Print (L"USB: hubs allowed by this TEST build (the disk guard passes over them and billboards)\n");
  DEBUG ((DEBUG_ERROR, "USB: hubs allowed by this TEST build (the disk guard passes over them and billboards)\n"));
#endif
  Tpl = gBS->RaiseTPL (TPL_CALLBACK);
  mSettleMs = 0;
  gBS->RestoreTPL (Tpl);
  while (Waited < MAX_WAIT_MS) {
    Tpl = gBS->RaiseTPL (TPL_CALLBACK);   // Scan and the counter are shared with the timer and ReportUnit
    Scan ();
    Done = (mSettleMs >= SETTLE_MS) || (mGuard.State != WgcCollecting);   // a latched refusal ends the wait
#ifdef WATARI_USB_ALLOW_HUBS
    Done = ((mSettleMs >= SETTLE_MS) && WgcGuardHasCandidate (&mGuard)) || (mGuard.State != WgcCollecting);
#endif
    gBS->RestoreTPL (Tpl);
    if (Done) {
      break;
    }

    gBS->Stall (STEP_MS * 1000);          // at application TPL, so the timers and the USB stack run
    Tpl = gBS->RaiseTPL (TPL_CALLBACK);
    mSettleMs += STEP_MS;
    gBS->RestoreTPL (Tpl);
    Waited    += STEP_MS;
  }

  // The final census and the decision are one step at TPL_CALLBACK: the timer and ReportUnit cannot interleave.
  Tpl = gBS->RaiseTPL (TPL_CALLBACK);
  Scan ();
  Done = (mSettleMs >= SETTLE_MS);
  if (!Done) {
    WgcGuardRefuse (&mGuard, WgcrNotSettled);   /* the bus never settled: latch a refusal, never an approval */
  }

  S = WgcGuardDecide (&mGuard, Done);
  for (I = 0; I < WGC_MAX_HUBBED; I++) {   // what was on the bus, for the refusal line: a device counts once per kind of interface
    Hub   += (mGuard.Dev[I].Used && mGuard.Dev[I].HubMask != 0) ? 1 : 0;
    Bill  += (mGuard.Dev[I].Used && mGuard.Dev[I].BillMask != 0) ? 1 : 0;
    Mass  += (mGuard.Dev[I].Used && mGuard.Dev[I].MassMask != 0) ? 1 : 0;
    Other += (mGuard.Dev[I].Used && mGuard.Dev[I].OtherMask != 0) ? 1 : 0;
  }

  gBS->RestoreTPL (Tpl);
  if (S != WgcApproved) {
    Print (L"USB: disk REFUSED (%a) hub=%d bill=%d disk=%d other=%d\n", WgcReasonName (mGuard.Reason), Hub, Bill, Mass, Other);
    DEBUG ((DEBUG_ERROR, "USB: disk REFUSED (%a) hub=%d bill=%d disk=%d other=%d\n", WgcReasonName (mGuard.Reason), Hub, Bill, Mass, Other));
    // The band on the M1 shows only the last line, and the boot manager's halt line follows at once: leave the reason readable and filmable.
    gBS->Stall (REFUSED_SHOW_MS * 1000);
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
#ifdef WATARI_USB_ALLOW_HUBS
  WgcGuardAllowHubs (&mGuard);
#endif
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
