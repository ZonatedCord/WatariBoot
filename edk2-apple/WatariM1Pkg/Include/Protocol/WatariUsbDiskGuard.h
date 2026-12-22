/** @file
  Watari Boot, watari-usb U-32b: the two protocols of the USB disk guard (docs/design/watari-usb/G5-ARCHITECTURE.md 4.1, 4.2).

  gWatariUsbDiskGuardProtocolGuid     the service WatariUsbDiskGuardDxe produces for WatariUsbMassStorageDxe (report a unit, ask if a
                                      disk identity is approved, revoke). Not for anything else.
  gWatariUsbDiskApprovedProtocolGuid  installed on its own handle ONLY after the final decision approved exactly one disk. Consumers
                                      (WatariUsbSsdtDxe, WatariM1BootManagerLib, WatariUsbWriteTest) look for it; no protocol, no
                                      SSDT, no USB boot. Revocation is checked with StillApproved, not by uninstalling.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_DISK_GUARD_PROTOCOL_H_
#define WATARI_USB_DISK_GUARD_PROTOCOL_H_

#define WATARI_USB_DISK_GUARD_PROTOCOL_GUID \
  { 0x3a5f1c82, 0xd7e4, 0x4b19, { 0x8c, 0x06, 0xe9, 0x41, 0x72, 0xb5, 0x0d, 0x38 } }

#define WATARI_USB_DISK_APPROVED_PROTOCOL_GUID \
  { 0xb64e0d97, 0x1a3c, 0x45f8, { 0x92, 0x7d, 0x06, 0xc3, 0xa8, 0x5e, 0x1f, 0x24 } }

#define WATARI_USB_DISK_PATH_MAX  128

/* Same layout as WGC_IDENT of WatariUsbGuardCore.h (checked by a static assert in both drivers). */
typedef struct {
  UINT64    TotalLba;
  UINT8     DiskGuid[16];
  UINT32    PathLen;
  UINT8     Path[WATARI_USB_DISK_PATH_MAX];
} WATARI_USB_DISK_IDENT;

typedef struct _WATARI_USB_DISK_GUARD_PROTOCOL WATARI_USB_DISK_GUARD_PROTOCOL;

/* A unit was classified. UnitPath = the unit handle's device path (LUN node included for a multi-LUN device). Ident is NULL unless the
   classifier approved the unit. */
typedef EFI_STATUS (EFIAPI *WATARI_USB_DISK_GUARD_REPORT_UNIT)(
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN EFI_DEVICE_PATH_PROTOCOL        *UnitPath,
  IN BOOLEAN                         Approved,
  IN CONST WATARI_USB_DISK_IDENT     *Ident OPTIONAL
  );

typedef BOOLEAN (EFIAPI *WATARI_USB_DISK_GUARD_IS_APPROVED)(
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN CONST WATARI_USB_DISK_IDENT     *Ident
  );

typedef VOID (EFIAPI *WATARI_USB_DISK_GUARD_REVOKE)(
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This,
  IN CONST WATARI_USB_DISK_IDENT     *Ident
  );

/* Take the final decision: wait until the bus is stable for the settle time (or until a refusal), then latch. EFI_SUCCESS only when
   exactly one disk is approved (and the approved protocol is installed); EFI_ACCESS_DENIED otherwise, and a refusal line was printed.
   The caller halts: there is no override. */
typedef EFI_STATUS (EFIAPI *WATARI_USB_DISK_GUARD_DECIDE)(
  IN WATARI_USB_DISK_GUARD_PROTOCOL  *This
  );

struct _WATARI_USB_DISK_GUARD_PROTOCOL {
  UINT32                               Revision;
  WATARI_USB_DISK_GUARD_REPORT_UNIT    ReportUnit;
  WATARI_USB_DISK_GUARD_IS_APPROVED    IsApproved;
  WATARI_USB_DISK_GUARD_REVOKE         Revoke;
  WATARI_USB_DISK_GUARD_DECIDE         Decide;
};

typedef struct _WATARI_USB_DISK_APPROVED_PROTOCOL WATARI_USB_DISK_APPROVED_PROTOCOL;

struct _WATARI_USB_DISK_APPROVED_PROTOCOL {
  UINT32                   Revision;
  WATARI_USB_DISK_IDENT    Ident;
  BOOLEAN (EFIAPI *StillApproved)(IN WATARI_USB_DISK_APPROVED_PROTOCOL *This);
};

extern EFI_GUID  gWatariUsbDiskGuardProtocolGuid;
extern EFI_GUID  gWatariUsbDiskApprovedProtocolGuid;

#endif
