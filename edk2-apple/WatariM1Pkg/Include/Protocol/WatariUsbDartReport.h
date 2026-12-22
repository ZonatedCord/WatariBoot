/** @file
  Watari Boot, watari-usb G5-FR-7: WatariDartDxe runs before any console is connected, so it keeps its STOP / registration lines
  and installs this one-function protocol; the --usbboot boot manager calls it after ConnectAll to print them on the console.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_DART_REPORT_H_
#define WATARI_USB_DART_REPORT_H_

#define WATARI_USB_DART_REPORT_PROTOCOL_GUID \
  { 0x5c8e2f41, 0x93a7, 0x4d0b, { 0xa6, 0x18, 0x0e, 0x72, 0xb4, 0x59, 0x3c, 0xd1 } }

typedef struct {
  VOID  (EFIAPI *Report)(VOID);
} WATARI_USB_DART_REPORT_PROTOCOL;

#endif
