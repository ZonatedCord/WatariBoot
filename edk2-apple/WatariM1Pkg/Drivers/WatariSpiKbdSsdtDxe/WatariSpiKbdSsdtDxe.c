/** @file
  Watari Boot, watari-spi-kbd K-7: WatariSpiKbdSsdtDxe. At EndOfDxe it reads the layer's /watari-spi-kbd node and, only when the node's mode lets the
  OS write the windows (WskpNodeOsUsable) and the mode is poll (irq is refused: the Windows driver has no interrupt path), builds the keyboard SSDT (WatariSpiKbdSsdtCore.c) and installs it through
  EFI_ACPI_TABLE_PROTOCOL. No node, a malformed node or a probe node installs nothing and prints why; the boot always continues.
  TEST BUILD ONLY for now: part of the firmware only with `-D WATARI_M1_SPIKBD=TRUE` (tools/build-edk2-m1.sh --spikbd).
  Design: docs/design/watari-spi-kbd/ARCHITECTURE.md 1, 3, 6; DESIGN-IN-THE-SMALL 2.7; PRD FR-9.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <Protocol/AcpiTable.h>
#include <Guid/EventGroup.h>

#include <Library/DebugLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/WatariSpiKbdPlatformLib.h>

#include "WatariSpiKbdSsdtCore.h"

#if !defined (WATARI_SPIKBD_REFCLK_HZ) || !defined (WATARI_SPIKBD_BUS_HZ) || (WATARI_SPIKBD_REFCLK_HZ == 0) || (WATARI_SPIKBD_BUS_HZ == 0)
  #error "WatariSpiKbdSsdtDxe needs -D WATARI_M1_SPIKBD_REFCLK_HZ and WATARI_M1_SPIKBD_BUS_HZ (no default)"
#endif

STATIC CONST WSSK_CLOCKS  mClocks = { WATARI_SPIKBD_REFCLK_HZ, WATARI_SPIKBD_BUS_HZ };

STATIC
CONST CHAR8 *
ModeName (
  IN UINT32  Mode
  )
{
  return (Mode == WATARI_SPIKBD_MODE_PROBE) ? "probe" : (Mode == WATARI_SPIKBD_MODE_POLL) ? "poll" : (Mode == WATARI_SPIKBD_MODE_IRQ) ? "irq" : "?";
}

STATIC
VOID
EFIAPI
OnEndOfDxe (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  EFI_STATUS                Status;
  WATARI_SPIKBD_NODE        Node;
  EFI_ACPI_TABLE_PROTOCOL   *AcpiTable;
  UINT8                     *Table;
  UINTN                     Len;
  UINTN                     Key;

  gBS->CloseEvent (Event);

  Status = WatariSpiKbdGetNode (&Node);
  if (Status == EFI_NOT_FOUND) {
    DEBUG ((DEBUG_INFO, "SPIKBD: no node (wel2.spi is off): no SSDT\n"));
    return;
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt skipped (bad node: %r)\n", Status));
    return;
  }

  if (!WskpNodeOsUsable (&Node)) {
    DEBUG ((DEBUG_INFO, "SPIKBD: ssdt skipped (mode %a: the OS may not write the windows)\n", ModeName (Node.Mode)));
    return;
  }

  if (Node.Mode != WATARI_SPIKBD_MODE_POLL) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt skipped (mode %a refused: poll only)\n", ModeName (Node.Mode)));
    return;
  }

  Status = gBS->LocateProtocol (&gEfiAcpiTableProtocolGuid, NULL, (VOID **)&AcpiTable);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt skipped (no ACPI table protocol: %r)\n", Status));
    return;
  }

  Table = AllocateZeroPool (WSSK_SSDT_MAX);
  if (Table == NULL) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt install FAIL out of resources\n"));
    return;
  }

  Len    = 0;
  Status = WsskBuildSsdt (&Node, &mClocks, Table, WSSK_SSDT_MAX, &Len);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt build FAIL %r\n", Status));
    FreePool (Table);
    return;
  }

  Key    = 0;
  Status = AcpiTable->InstallAcpiTable (AcpiTable, Table, Len, &Key);
  FreePool (Table);                             /* InstallAcpiTable copies the table */
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt install FAIL %r\n", Status));
    return;
  }

  DEBUG ((DEBUG_INFO, "SPIKBD: ssdt installed (%u bytes, mode %a, %u interrupt(s))\n", (UINT32)Len, ModeName (Node.Mode), Node.NumGsiv));
}

EFI_STATUS
EFIAPI
WatariSpiKbdSsdtEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS  Status;
  EFI_EVENT   Event;

  Status = gBS->CreateEventEx (EVT_NOTIFY_SIGNAL, TPL_CALLBACK, OnEndOfDxe, NULL, &gEfiEndOfDxeEventGroupGuid, &Event);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "SPIKBD: ssdt driver: CreateEventEx FAIL %r\n", Status));
  }

  return EFI_SUCCESS;                           /* never block the boot */
}
