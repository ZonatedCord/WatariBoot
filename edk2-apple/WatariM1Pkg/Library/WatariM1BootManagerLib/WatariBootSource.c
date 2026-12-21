/** @file
  Watari Boot, watari-usb U-34: see WatariBootSource.h. Compiled only in the --usbboot flavour (or by the host test).

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#if defined (WATARI_M1_USBBOOT) || defined (WBS_HOST)

#include "WatariBootSource.h"

WBS_DECISION
WbsDecide (
  int            RamDiskPresent,
  WBS_USB_STATE  Usb
  )
{
  WBS_DECISION  D;

  if (RamDiskPresent) {
    D.Source = WbsSourceRamDisk;
    D.Msg    = WbsMsgRamDisk;
  } else if (Usb == WbsUsbApproved) {
    D.Source = WbsSourceUsb;
    D.Msg    = WbsMsgUsbApproved;
  } else if (Usb == WbsUsbNoGuard) {
    D.Source = WbsSourceNone;
    D.Msg    = WbsMsgNoRamDiskNoGuard;
  } else {
    /* WbsUsbDenied, WbsUsbNotAsked and any out-of-range value: never boot from USB */
    D.Source = WbsSourceNone;
    D.Msg    = WbsMsgNoRamDiskUsbRefused;
  }

  return D;
}

WBS_SOURCE
WbsAfterFailure (
  WBS_SOURCE  Tried
  )
{
  (void)Tried;
  return WbsSourceNone;
}

int
WbsPathAllowed (
  WBS_SOURCE  Chosen,
  int         PathIsRamDisk,
  int         PathIsApprovedUsb
  )
{
  if (PathIsRamDisk && PathIsApprovedUsb) {
    return 0;
  }

  if (Chosen == WbsSourceRamDisk) {
    return PathIsRamDisk ? 1 : 0;
  }

  if (Chosen == WbsSourceUsb) {
    return PathIsApprovedUsb ? 1 : 0;
  }

  return 0;
}

const char *
WbsMessage (
  WBS_MSG  Msg
  )
{
  switch (Msg) {
    case WbsMsgRamDisk:             return "BOOT: source RAM disk";
    case WbsMsgUsbApproved:         return "BOOT: no RAM disk, source approved USB disk";
    case WbsMsgNoRamDiskUsbRefused: return "BOOT: no RAM disk and no approved USB disk: not booting from USB, halting";
    case WbsMsgNoRamDiskNoGuard:    return "BOOT: no RAM disk and no USB disk guard in this firmware: halting";
    case WbsMsgBootFailedNoFallback: return "BOOT: the chosen source failed to boot; no fallback to another source: halting";
  }

  return "BOOT: internal error: halting";
}

#endif
