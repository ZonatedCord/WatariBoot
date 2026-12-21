/** @file
  Watari Boot, watari-usb G5-FR-7: WatariUsbDmaBringupLib. The bring-up that both the G3 read driver (WatariUsbRoReadDxe) and the
  `--usbboot` driver (WatariDartDxe) run when the layer's /watari-usb node says `watari,mode` = "dma":

    DMA type (`watari,dma-type`) -> map the three windows -> DART verdict (read only) -> DWC3 host init (WatariDwc3HostCore: reset,
    host direction, HCH/CNR; no xHCI register written, USBCMD.R/S never set) -> AC64 check -> DART bypass (WatariDartCore) ->
    (noncoherent only) WC capability on RAM -> register the xHCI window as a NonDiscoverable device.

  The code was moved out of WatariUsbRoReadDxe.c without a change of behaviour: same order, same register accesses, same panel text
  (the module tag "g3"/"g5" is the only parameter). Nothing here writes a disk; nothing here sets USBCMD.R/S (XhciDxe does, after registration).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_DMA_BRINGUP_LIB_H_
#define WATARI_USB_DMA_BRINGUP_LIB_H_

#include <Uefi.h>
#include <Library/WatariUsbPlatformLib.h>

#define WATARI_DMA_DART_INSTANCES  2u        /* = WDA_INSTANCES */

/* One finished text line ("USB: ..."), at most 79 characters. */
typedef VOID (EFIAPI *WATARI_DMA_LINE_FN)(
  IN CONST CHAR8  *Text
  );

typedef struct {
  BOOLEAN     Coherent;                              /* `watari,dma-type` = "coherent"; absent or unknown = FALSE */
  BOOLEAN     Registered;                            /* the xHCI window was registered (the bypass is set) */
  EFI_HANDLE  XhciHandle;
  UINT64      Dwc3Base;
  UINT64      DartBase[WATARI_DMA_DART_INSTANCES];
} WATARI_DMA_BRINGUP;

/**
  Run the whole bring-up. Tag is the module tag in the panel text ("g3", "g5"). Emit receives every panel line.
  Returns EFI_SUCCESS when the sequence ran to its end (Out->Registered says whether an xHCI was registered; a refused step such as a
  locked DART is a STOP line and Registered = FALSE, still EFI_SUCCESS), EFI_UNSUPPORTED when Node is not a usable dma node (mode is not
  dma, or not all three windows powered/present): nothing touched. EFI_DEVICE_ERROR when a window cannot be mapped.
**/
EFI_STATUS
WatariDmaBringUp (
  IN  CONST CHAR8            *Tag,
  IN  CONST WATARI_USB_NODE  *Node,
  IN  WATARI_DMA_LINE_FN     Emit,
  OUT WATARI_DMA_BRINGUP     *Out
  );

/* One "USB: dartN <When> ..." line per DART instance (reads only). */
VOID
WatariDmaDartLines (
  IN CONST CHAR8             *When,
  IN CONST WATARI_DMA_BRINGUP  *State,
  IN WATARI_DMA_LINE_FN      Emit
  );

#endif
