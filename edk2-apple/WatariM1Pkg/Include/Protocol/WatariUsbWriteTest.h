/** @file
  Watari Boot, watari-usb U-38: the write test, run by the boot manager of a --usbboot --usbwrite TEST build (gate G5a) once the disk
  guard has approved a disk. No other build produces or consumes it.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_WRITE_TEST_PROTOCOL_H_
#define WATARI_USB_WRITE_TEST_PROTOCOL_H_

#define WATARI_USB_WRITE_TEST_PROTOCOL_GUID \
  { 0x7b1d3e90, 0x52c4, 0x4a8f, { 0xa1, 0x6b, 0x0c, 0x9e, 0x27, 0xf4, 0x83, 0x15 } }

typedef struct _WATARI_USB_WRITE_TEST_PROTOCOL WATARI_USB_WRITE_TEST_PROTOCOL;

struct _WATARI_USB_WRITE_TEST_PROTOCOL {
  VOID (EFIAPI *Run)(VOID);   /* prints USBWT: lines; returns, the caller halts */
};

extern EFI_GUID  gWatariUsbWriteTestProtocolGuid;

#endif
