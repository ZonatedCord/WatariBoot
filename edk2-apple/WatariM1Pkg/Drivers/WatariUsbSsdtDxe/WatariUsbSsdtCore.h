/** @file
  Watari Boot, watari-usb G5 U-40: the pure part of WatariUsbSsdtDxe. No libc, no EDK2 library: built into the driver and into the host tests.

  WusDecide     the approval rule. The SSDT is installed only when the disk guard's approved protocol exists AND its StillApproved says yes at
                install time; otherwise no table (G5-ARCHITECTURE 2.3, 4.1; DESIGN-STATUS U-34 note: Decide() has run before the SSDT in every usbboot boot).
  WusBuildSsdt  the AML of AcpiTables/WatariUsbSsdt.asl.template for controller 0 (ATC0, window 0x382280000 + 0x8000, GSIV 809), with the two build
                inputs patched in: _CID (PNP0D10 or PNP0D15) and _CCA (0 or 1). The base image is the iasl output of the filled template; the host
                tests recompile the template for every (CID, CCA) pair and compare byte for byte (checksum and compiler fields masked).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_SSDT_CORE_H_
#define WATARI_USB_SSDT_CORE_H_

#define WUS_SSDT_LEN  178u

/* _CID build input: the last byte of the EISAID dword ("PNP0D10" -> 0x10 = xHCI with debug capability, "PNP0D15" -> 0x15 = without). */
#define WUS_CID_PNP0D10  0x10u
#define WUS_CID_PNP0D15  0x15u

typedef enum {
  WusInstall = 0,        /* approved and still approved */
  WusSkipNoApproval,     /* no approved protocol: no disk was approved (or the guard is not in the firmware) */
  WusSkipRevoked         /* the protocol exists but StillApproved says no */
} WUS_DECISION;

WUS_DECISION WusDecide (int HaveApproval, int StillApproved);

/* 0 ok; 1 invalid argument (NULL, Cid not PNP0D10/PNP0D15, Cca not 0/1); 2 buffer smaller than WUS_SSDT_LEN. *Len untouched on failure. */
int WusBuildSsdt (unsigned Cid, unsigned Cca, unsigned char *Buf, unsigned long Cap, unsigned long *Len);

#endif
