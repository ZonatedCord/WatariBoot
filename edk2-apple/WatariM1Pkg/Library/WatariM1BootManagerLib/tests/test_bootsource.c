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
  for (usb = 0; usb <= WbsMsgBootFailedNoFallback; usb++) CHECK (strlen (WbsMessage ((WBS_MSG)usb)) > 10 && strncmp (WbsMessage ((WBS_MSG)usb), "BOOT:", 5) == 0);
  CHECK (strstr (WbsMessage (WbsMsgNoRamDiskUsbRefused), "not booting from USB") != NULL);

  printf ("%d checks, %d failures\n", Checks, Fails);
  return Fails ? 1 : 0;
}
