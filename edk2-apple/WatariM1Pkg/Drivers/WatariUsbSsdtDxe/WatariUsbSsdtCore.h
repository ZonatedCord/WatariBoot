/** @file
  Watari Boot, watari-usb G5 U-40: the pure part of WatariUsbSsdtDxe. No libc, no EDK2 library: built into the driver and into the host tests.

  WusDecide     the approval rule. The SSDT is installed only when the disk guard's approved protocol exists AND its StillApproved says yes at
                install time; otherwise no table (G5-ARCHITECTURE 2.3, 4.1; DESIGN-STATUS U-34 note: Decide() has run before the SSDT in every usbboot boot).
  WusBuildSsdt  the AML of AcpiTables/WatariUsbSsdt.asl.template for controller 0 (ATC0, window 0x382280000 + 0x8000, GSIV 809) or 1 (ATC1,
                0x502280000, GSIV 889), with the two build inputs patched in: _HID (PNP0D10 or PNP0D15; never as _CID of a private _HID, F-60) and _CCA (0 or 1). The base image is the iasl output of the filled template; the host
                tests recompile the template for every (CID, CCA) pair and compare byte for byte (checksum and compiler fields masked).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_SSDT_CORE_H_
#define WATARI_USB_SSDT_CORE_H_

#define WUS_SSDT_LEN  163u

/* _HID build input (still named CID): the last byte of the EISAID dword ("PNP0D10" -> 0x10 = xHCI with debug capability, "PNP0D15" -> 0x15 = without). */
#define WUS_CID_PNP0D10  0x10u
#define WUS_CID_PNP0D15  0x15u

typedef enum {
  WusInstall = 0,        /* approved and still approved */
  WusSkipNoApproval,     /* no approved protocol: no disk was approved (or the guard is not in the firmware) */
  WusSkipRevoked,        /* the protocol exists but StillApproved says no */
  WusSkipAlready         /* a table was already installed by an earlier notification: never a second one */
} WUS_DECISION;

/* One-shot state of the driver: the approved protocol is installed by Guard->Decide(), long after EndOfDxe, so the driver reacts to the
   protocol's installation and must install at most one table. */
typedef struct { int Installed; } WUS_STATE;

/* Same table as WusDecide, plus the one-shot rule. Call WusMarkInstalled only after InstallAcpiTable succeeded. */
WUS_DECISION WusOnApproval (const WUS_STATE *State, int HaveApproval, int StillApproved);
void WusMarkInstalled (WUS_STATE *State);

WUS_DECISION WusDecide (int HaveApproval, int StillApproved);

/* 1 if (ctl, xHCI base, GSIV) of the layer's node is exactly one of the two controllers this table can describe, else 0. */
int WusCheckNode (unsigned Ctl, unsigned long long Base, unsigned Gsiv);

/* 1 when _CCA (0 or 1) agrees with the layer's `watari,dma-type` property (Size bytes, NUL included; NULL = absent). Absent or unknown
 * means noncoherent, as WatariUsbDmaBringupLib reads it. A wrong _CCA corrupts DMA silently, so a mismatch gets no table. */
int WusCcaMatches (unsigned Cca, const char *DmaType, unsigned Size);

/* 0 ok; 1 invalid argument (NULL, Ctl not 0/1, Cid not PNP0D10/PNP0D15, Cca not 0/1); 2 buffer smaller than WUS_SSDT_LEN. *Len untouched on failure. */
int WusBuildSsdt (unsigned Ctl, unsigned Cid, unsigned Cca, unsigned char *Buf, unsigned long Cap, unsigned long *Len);

#endif
