/** @file
  Watari Boot, watari-usb G5-FR-7: WatariDartDxe (the `--usbboot` DART bypass + DWC3 host init + xHCI registration).
  DWC3 init order: the U-Boot one unless the build says otherwise (docs/adr/draft-usb-boot-init-order.md).

  --usbboot FLAVOUR ONLY (-D WATARI_M1_USBBOOT=TRUE). At entry, and only when the layer's /watari-usb node says `watari,mode` = "dma":
  DART verdict (read only) -> DWC3 host init (no xHCI register written) -> AC64 check -> DART bypass on both instances -> xHCI window
  registered as a NonDiscoverable device. Then EDK2's XhciDxe sets USBCMD.R/S (this module never does), UsbBusDxe enumerates, and the guarded
  mass-storage driver exposes only disks the guard approved. At ExitBootServices XhciDxe halts the controller (it does not reset it) [verified:
  G5-ARCHITECTURE 4, XhciDxe/Xhci.c]; this module adds nothing there. The DART bypass stays set for Windows.

  Safety: no storage access of any kind here (no Block I/O, no SCSI, no write path); in every other mode nothing is touched and no xHCI is
  registered, so XhciDxe never binds. The gate token (`wel2.usb=dma` only with `gate=G5`) is enforced by the layer, which is what produces
  the node; the node carries no gate field, so this module cannot and does not check it [verified: WatariUsbPlatformLib.h WATARI_USB_NODE].
  Output: every line to the debug console; the STOP, FAIL and registration lines are also kept and printed on the console by the boot
  manager after ConnectAll (no console is connected yet when this module runs).

  Design: docs/design/watari-usb/G5-PRD.md FR-7, G5-ARCHITECTURE.md.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>

#include <Protocol/WatariUsbDartReport.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DebugLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/WatariUsbPlatformLib.h>
#include <Library/WatariUsbDmaBringupLib.h>

#include "../WatariDwc3HostDxe/WatariDwc3HostCore.h"

//
// The DWC3 init order is a build setting (issue 125, F-56), never a silent default: -D WATARI_M1_USB_ORDER=uboot|g2 in the DSC.
// The text of G5_ORDER_LINE is what tools/build-edk2-m1.sh looks for to check that the manifest says what was compiled.
//
#if !defined (WATARI_USB_ORDER_UBOOT)
  #error "WatariDartDxe needs -DWATARI_USB_ORDER_UBOOT=0|1 (WatariM1Pkg.dsc)"
#elif WATARI_USB_ORDER_UBOOT
  #define G5_PROFILE     WUH_PROFILE_UBOOT
  #define G5_ORDER_LINE  "USB: g5 init order=u-boot"
#else
  #define G5_PROFILE     WUH_PROFILE_DEFAULT
  #define G5_ORDER_LINE  "USB: g5 init order=g2"
#endif

#define KEPT_MAX   8u
#define KEPT_SIZE  80u

STATIC CHAR8  mKept[KEPT_MAX][KEPT_SIZE];
STATIC UINTN  mNumKept;

STATIC WATARI_USB_NODE  mNode;
STATIC EFI_HANDLE       mXhciHandle;

STATIC
VOID
Keep (
  IN CONST CHAR8  *Text
  )
{
  if (mNumKept < KEPT_MAX) {
    AsciiStrnCpyS (mKept[mNumKept], KEPT_SIZE, Text, KEPT_SIZE - 1);
    mNumKept++;
  }
}

STATIC
VOID
EFIAPI
EmitLine (
  IN CONST CHAR8  *Text
  )
{
  DEBUG ((DEBUG_ERROR, "%a\n", Text));
  if ((AsciiStrStr (Text, " STOP ") != NULL) || (AsciiStrStr (Text, "FAIL") != NULL) || (AsciiStrStr (Text, "xhci registered") != NULL) || (AsciiStrStr (Text, " init order=") != NULL) || (AsciiStrStr (Text, "port power") != NULL)) {
    Keep (Text);
  }
}

STATIC
VOID
EFIAPI
PortPowerLine (
  IN CONST CHAR8  *Text
  )
{
  EmitLine (Text);
  AsciiPrint ("%a\n", Text);
}

//
// XhciDxe installs USB2_HC after its HCRST and Run: that is where ladder rung A powers the root ports (EDK2 never does), and
// UsbBusDxe connects only after this notify has run. It fires again if the driver is restarted, so the ports are powered again.
// Printed directly too: the report below has already run by then.
//
STATIC
VOID
EFIAPI
OnUsb2Hc (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  VOID  *Hc;

  if (!EFI_ERROR (gBS->HandleProtocol (mXhciHandle, &gEfiUsb2HcProtocolGuid, &Hc))) {
    WatariDmaPowerPorts (&mNode, PortPowerLine);
  }
}

//
// Called by the boot manager once the consoles are connected (Protocol/WatariUsbDartReport.h).
//
STATIC
VOID
EFIAPI
Report (
  VOID
  )
{
  UINTN  I;

  for (I = 0; I < mNumKept; I++) {
    Print (L"%a\n", mKept[I]);
  }
}

STATIC WATARI_USB_DART_REPORT_PROTOCOL  mReport = { Report };

EFI_STATUS
EFIAPI
WatariDartEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS          Status;
  WATARI_USB_NODE     Node;
  WATARI_DMA_BRINGUP  Bring;
  EFI_HANDLE          Handle;
  EFI_GUID            ReportGuid = WATARI_USB_DART_REPORT_PROTOCOL_GUID;

  Status = WatariUsbGetNode (&Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: g5 nothing to do (node %r)\n", Status));
    return EFI_SUCCESS;
  }

  if (Node.Mode == WATARI_USB_MODE_DMA) {
    EmitLine (G5_ORDER_LINE);
  }

  Status = WatariDmaBringUp ("g5", &Node, G5_PROFILE, EmitLine, &Bring);
  DEBUG ((DEBUG_ERROR, "USB: g5 bring-up %r, xhci %a\n", Status, Bring.Registered ? "registered" : "not registered"));
  if ((Node.Mode == WATARI_USB_MODE_DMA) && EFI_ERROR (Status)) {
    Keep ("USB: g5 FAIL node or window map: no xHCI registered");
  }

  if (Bring.Registered) {
    VOID  *Registration;

    CopyMem (&mNode, &Node, sizeof mNode);
    mXhciHandle = Bring.XhciHandle;
    if (EfiCreateProtocolNotifyEvent (&gEfiUsb2HcProtocolGuid, TPL_CALLBACK, OnUsb2Hc, NULL, &Registration) == NULL) {
      EmitLine ("USB: g5 port power FAIL: no notify");
    }
  }

  if (mNumKept != 0) {
    Handle = NULL;
    Status = gBS->InstallProtocolInterface (&Handle, &ReportGuid, EFI_NATIVE_INTERFACE, &mReport);
    if (EFI_ERROR (Status)) {
      DEBUG ((DEBUG_ERROR, "USB: g5 FAIL report hook %r\n", Status));
    }
  }
  return EFI_SUCCESS;
}
