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

int
WbsPrefixMatch (
  const unsigned char  *Path,
  unsigned long        PathSize,
  const unsigned char  *Ident,
  unsigned long        IdentLen
  )
{
  unsigned long  Off;
  unsigned long  Len;

  if ((Path == 0) || (Ident == 0) || (IdentLen == 0)) {
    return 0;
  }

  /* Ident: whole nodes, no end node (type 0x7F) inside, exactly IdentLen bytes */
  for (Off = 0; Off < IdentLen;) {
    if (IdentLen - Off < 4) {
      return 0;
    }

    Len = (unsigned long)Ident[Off + 2] | ((unsigned long)Ident[Off + 3] << 8);
    if ((Ident[Off] == 0x7F) || (Len < 4) || (Len > IdentLen - Off)) {
      return 0;
    }

    Off += Len;
  }

  /* Path: walk to the node boundary at IdentLen */
  for (Off = 0; Off < IdentLen;) {
    if ((PathSize < 4) || (PathSize - Off < 4)) {
      return 0;
    }

    Len = (unsigned long)Path[Off + 2] | ((unsigned long)Path[Off + 3] << 8);
    if ((Len < 4) || (Len > PathSize - Off)) {
      return 0;
    }

    Off += Len;
  }

  if (Off != IdentLen) {
    return 0;   /* the path's node straddles the end of the prefix */
  }

  for (Off = 0; Off < IdentLen; Off++) {
    if (Path[Off] != Ident[Off]) {
      return 0;
    }
  }

  return 1;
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
    case WbsMsgBootFailedRamDisk:   return "BOOT: the RAM disk failed to boot; no fallback to USB: halting";
    case WbsMsgBootFailedUsb:       return "BOOT: the approved USB disk failed to boot; no fallback to the RAM disk: halting";
  }

  return "BOOT: internal error: halting";
}

#endif
