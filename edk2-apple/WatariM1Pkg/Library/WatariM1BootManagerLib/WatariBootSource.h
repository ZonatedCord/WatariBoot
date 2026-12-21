/** @file
  Watari Boot, watari-usb U-34: the boot-source policy of WatariM1BootManagerLib as a portable function
  (no EDK2 types, no libc). docs/design/watari-usb/G5-ARCHITECTURE.md section 3 (module table) and G5-PRD FR-6:
  "the RAM disk when one is passed, otherwise the approved USB disk; never a fallback from one to the other".

  Used only by the --usbboot flavour (WATARI_M1_USBBOOT); in every other build the .c file compiles to nothing.

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#ifndef WATARI_BOOT_SOURCE_H_
#define WATARI_BOOT_SOURCE_H_

typedef enum {
  WbsUsbNotAsked = 0,   /* not consulted (a RAM disk is present: the USB disk is never asked and never counted) */
  WbsUsbApproved,       /* Decide() succeeded AND the approved protocol exists AND StillApproved() is TRUE */
  WbsUsbDenied,         /* Decide() returned EFI_ACCESS_DENIED, or no approved protocol, or StillApproved() is FALSE */
  WbsUsbNoGuard         /* the guard protocol is not installed at all */
} WBS_USB_STATE;

typedef enum {
  WbsSourceNone = 0,    /* boot nothing: halt */
  WbsSourceRamDisk,
  WbsSourceUsb
} WBS_SOURCE;

typedef enum {
  WbsMsgRamDisk = 0,
  WbsMsgUsbApproved,
  WbsMsgNoRamDiskUsbRefused,
  WbsMsgNoRamDiskNoGuard,
  WbsMsgBootFailedNoFallback
} WBS_MSG;

typedef struct {
  WBS_SOURCE    Source;
  WBS_MSG       Msg;
} WBS_DECISION;

/* The decision. RamDiskPresent wins whatever Usb says (and Usb is then not consulted by the caller). */
WBS_DECISION
WbsDecide (
  int            RamDiskPresent,
  WBS_USB_STATE  Usb
  );

/* After the chosen source failed to boot: always WbsSourceNone. There is no second source, no Shell, no self-test, no menu. */
WBS_SOURCE
WbsAfterFailure (
  WBS_SOURCE  Tried
  );

/* May a boot option on this path be started under the chosen source? PathIsRamDisk: the device path has a RAM-disk node;
   PathIsApprovedUsb: the path lies on the approved USB disk (prefix of the approved unit path). A path that is both is refused. */
int
WbsPathAllowed (
  WBS_SOURCE  Chosen,
  int         PathIsRamDisk,
  int         PathIsApprovedUsb
  );

/* One-line ASCII message for the panel/serial console. Never NULL. */
const char *
WbsMessage (
  WBS_MSG  Msg
  );

#endif
