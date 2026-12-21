/* SPDX-License-Identifier: MIT
   Host test of WatariBootSource (watari-usb U-34): the three cases, no cross fallback, exhaustive table. */
#include <stdio.h>
#include <string.h>
#include "../WatariBootSource.h"

static int Fails, Checks;
#define CHECK(c) do { Checks++; if (!(c)) { Fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

int main(void)
{
  WBS_DECISION  D;
  int           ram, usb, p_ram, p_usb;
  const WBS_USB_STATE states[] = { WbsUsbNotAsked, WbsUsbApproved, WbsUsbDenied, WbsUsbNoGuard };

  /* case 1: RAM disk present -> RAM disk, whatever USB says */
  for (usb = 0; usb < 4; usb++) {
    D = WbsDecide (1, states[usb]);
    CHECK (D.Source == WbsSourceRamDisk && D.Msg == WbsMsgRamDisk);
  }
  /* case 2: no RAM disk + approved USB -> USB */
  D = WbsDecide (0, WbsUsbApproved);
  CHECK (D.Source == WbsSourceUsb && D.Msg == WbsMsgUsbApproved);
  /* case 3: no RAM disk + no approval -> nothing, clear message */
  D = WbsDecide (0, WbsUsbDenied);
  CHECK (D.Source == WbsSourceNone && D.Msg == WbsMsgNoRamDiskUsbRefused);
  D = WbsDecide (0, WbsUsbNotAsked);
  CHECK (D.Source == WbsSourceNone);
  D = WbsDecide (0, WbsUsbNoGuard);
  CHECK (D.Source == WbsSourceNone && D.Msg == WbsMsgNoRamDiskNoGuard);
  D = WbsDecide (0, (WBS_USB_STATE)99);   /* out of range: closed */
  CHECK (D.Source == WbsSourceNone);
  /* USB source only ever comes from RAM absent AND Approved */
  for (ram = 0; ram < 2; ram++) for (usb = 0; usb < 4; usb++) {
    D = WbsDecide (ram, states[usb]);
    CHECK ((D.Source == WbsSourceUsb) == (!ram && states[usb] == WbsUsbApproved));
    CHECK ((D.Source == WbsSourceRamDisk) == (ram != 0));
  }
  /* no cross fallback */
  CHECK (WbsAfterFailure (WbsSourceRamDisk) == WbsSourceNone);
  CHECK (WbsAfterFailure (WbsSourceUsb) == WbsSourceNone);
  CHECK (WbsAfterFailure (WbsSourceNone) == WbsSourceNone);
  for (p_ram = 0; p_ram < 2; p_ram++) for (p_usb = 0; p_usb < 2; p_usb++) {
    CHECK (WbsPathAllowed (WbsSourceNone, p_ram, p_usb) == 0);
    CHECK (WbsPathAllowed (WbsSourceRamDisk, p_ram, p_usb) == (p_ram && !p_usb));
    CHECK (WbsPathAllowed (WbsSourceUsb, p_ram, p_usb) == (p_usb && !p_ram));
  }
  /* a RAM disk boot never lets a USB path through and vice versa */
  CHECK (WbsPathAllowed (WbsSourceRamDisk, 0, 1) == 0);
  CHECK (WbsPathAllowed (WbsSourceUsb, 1, 0) == 0);
  /* messages */
  for (usb = 0; usb <= WbsMsgBootFailedUsb; usb++) CHECK (strlen (WbsMessage ((WBS_MSG)usb)) > 10 && strncmp (WbsMessage ((WBS_MSG)usb), "BOOT:", 5) == 0);
  CHECK (strstr (WbsMessage (WbsMsgNoRamDiskUsbRefused), "not booting from USB") != NULL);

  /* messages name the failed source */
  CHECK (strstr (WbsMessage (WbsMsgBootFailedRamDisk), "RAM disk failed") != NULL);
  CHECK (strstr (WbsMessage (WbsMsgBootFailedUsb), "USB disk failed") != NULL);
  /* RAM disk present: a denied / absent guard never changes the source (it only means no SSDT, no writes) */
  CHECK (WbsDecide (1, WbsUsbDenied).Source == WbsSourceRamDisk && WbsDecide (1, WbsUsbNoGuard).Source == WbsSourceRamDisk);
  CHECK (WbsDecide (1, WbsUsbApproved).Source == WbsSourceRamDisk);   /* RAM disk + approved USB (G5c): still the RAM disk */

  /* WbsPrefixMatch with real device-path nodes */
  {
    static const unsigned char Pci[]    = { 0x01, 0x01, 0x06, 0x00, 0x00, 0x1C };                 /* hardware PCI node, 6 bytes */
    static const unsigned char Usb10[]  = { 0x03, 0x05, 0x06, 0x00, 0x01, 0x00 };                 /* USB(1,0) */
    static const unsigned char Usb100[] = { 0x03, 0x05, 0x06, 0x00, 0x0A, 0x00 };                 /* USB(10,0) */
    static const unsigned char Lun[]    = { 0x03, 0x11, 0x05, 0x00, 0x00 };                       /* LUN 0, 5 bytes */
    static const unsigned char End[]    = { 0x7F, 0xFF, 0x04, 0x00 };
    static const unsigned char Hd[]     = { 0x04, 0x01, 0x2A, 0x00, 1, 0, 0, 0 };               /* a media node (truncated body is never read) */
    unsigned char  Id[64], P[128];
    unsigned long  il = 0, pl = 0;

    memcpy (Id + il, Pci, 6);   il += 6;
    memcpy (Id + il, Usb10, 6); il += 6;
    memcpy (Id + il, Lun, 5);   il += 5;
    /* path = ident + a 0x2A-byte media node + end node */
    memcpy (P, Id, il); pl = il;
    memcpy (P + pl, Hd, 8); memset (P + pl + 8, 0, 0x2A - 8); pl += 0x2A;
    memcpy (P + pl, End, 4); pl += 4;
    CHECK (WbsPrefixMatch (P, pl, Id, il) == 1);
    CHECK (WbsPrefixMatch (P, pl - 4, Id, il) == 1);                    /* without the end node */
    CHECK (WbsPrefixMatch (P, il, Id, il) == 1);                        /* path == ident exactly */
    CHECK (WbsPrefixMatch (P, il - 1, Id, il) == 0);                    /* shorter path */
    CHECK (WbsPrefixMatch (P, 0, Id, il) == 0);
    CHECK (WbsPrefixMatch (P, pl, Id, 0) == 0);                         /* identLen 0 refused */
    CHECK (WbsPrefixMatch (0, pl, Id, il) == 0 && WbsPrefixMatch (P, pl, 0, il) == 0);
    /* USB(1,0) vs USB(10,0): same length, one byte differs */
    memcpy (P + 6, Usb100, 6);
    CHECK (WbsPrefixMatch (P, pl, Id, il) == 0);
    memcpy (P + 6, Usb10, 6);
    /* ident cut in the middle of the LUN node: not whole nodes */
    CHECK (WbsPrefixMatch (P, pl, Id, il - 2) == 0);
    /* ident ending inside a longer path node: boundary check (ident = Pci + Usb10 + 'Lun' header only is rejected above;
       here the path's node is longer than the ident's last node although the bytes agree on the prefix) */
    {
      unsigned char  Q[32]; unsigned long ql = 0;
      memcpy (Q, Pci, 6); ql = 6;
      memcpy (Q + ql, Usb10, 6); Q[ql + 2] = 0x08; Q[ql + 3] = 0; Q[ql + 6] = 0; Q[ql + 7] = 0; ql += 8;   /* a USB node declared 8 bytes long */
      CHECK (WbsPrefixMatch (Q, ql, Id, 12) == 0);                      /* ident's USB node is 6 long, path's is 8: straddles */
    }
    /* an end node inside the ident is refused; a malformed ident node (length < 4) is refused */
    memcpy (Id + il, End, 4);
    CHECK (WbsPrefixMatch (P, pl, Id, il + 4) == 0);
    Id[8] = 0x03; Id[9] = 0x05; Id[2] = 0x02;                           /* PCI node length 2 */
    CHECK (WbsPrefixMatch (P, pl, Id, il) == 0);
  }

  printf ("%d checks, %d failures\n", Checks, Fails);
  return Fails ? 1 : 0;
}
