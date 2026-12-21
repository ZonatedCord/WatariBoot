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
  WbsUsbNotAsked = 0,   /* not consulted (the glue always asks; kept as the closed default) */
  WbsUsbApproved,       /* Decide() succeeded AND the approved protocol exists AND StillApproved() is TRUE */
  WbsUsbDenied,         /* (with a RAM disk present this only means: no SSDT, no writes; it never stops the RAM disk boot)
                           Decide() returned EFI_ACCESS_DENIED, or no approved protocol, or StillApproved() is FALSE */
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
  WbsMsgBootFailedRamDisk,
  WbsMsgBootFailedUsb
} WBS_MSG;

typedef struct {
  WBS_SOURCE    Source;
  WBS_MSG       Msg;
} WBS_DECISION;

/* The decision. RamDiskPresent wins whatever Usb says. The caller asks the guard in EVERY boot (G5-ARCHITECTURE 2.7 step 4: the final
   decision runs before the SSDT and the boot, the RAM disk is not counted) but a denial only halts when there is no RAM disk. */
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

/* Is [Ident, Ident+IdentLen) a whole-node prefix of the device path [Path, Path+PathSize)? Ident is the approved unit's path WITHOUT the end
   node. Both are walked node by node (type, subtype, little-endian length >= 4): Ident must be whole non-end nodes, malformed or truncated
   paths and IdentLen 0 give 0, and the path must continue at a node boundary right after the prefix (so USB(1,0) never matches USB(10,0)). */
int
WbsPrefixMatch (
  const unsigned char  *Path,
  unsigned long        PathSize,
  const unsigned char  *Ident,
  unsigned long        IdentLen
  );

/* One-line ASCII message for the panel/serial console. Never NULL. */
const char *
WbsMessage (
  WBS_MSG  Msg
  );

#endif
