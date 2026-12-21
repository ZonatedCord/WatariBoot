/** @file
  Watari Boot, watari-usb gate G3, TEST BUILD ONLY (-D WATARI_M1_USB=TRUE): the hook through which WatariUsbRoReadDxe gets run at
  TPL_APPLICATION after ConnectAll. Only there do EDK2's hub timers run, so only there can a stick behind hubs appear and be read, and
  the controller be disconnected afterwards. WatariM1BootManagerLib calls it only when compiled with WATARI_M1_USB_G3 (a production
  build has neither the call nor the driver).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_G3_PROTOCOL_H_
#define WATARI_USB_G3_PROTOCOL_H_

#define WATARI_USB_G3_PROTOCOL_GUID \
  { 0x9d2c7a15, 0x4e83, 0x4b60, { 0xa1, 0x7f, 0x52, 0xc8, 0x0e, 0x3b, 0x96, 0xd4 } }

typedef struct {
  VOID  (EFIAPI *Run)(VOID);      /* call once, at TPL_APPLICATION, after EfiBootManagerConnectAll */
} WATARI_USB_G3_PROTOCOL;

#endif
