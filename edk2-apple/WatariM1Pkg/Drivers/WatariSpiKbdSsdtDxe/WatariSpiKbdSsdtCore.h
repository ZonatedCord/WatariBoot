/** @file
  Watari Boot, watari-spi-kbd K-7: the pure AML builder of WatariSpiKbdSsdtDxe. It builds the whole SSDT (header, one device, _HID, _UID, _STA, _CRS,
  _DSD) from a WATARI_SPIKBD_NODE into a caller buffer. No libc, no EDK2 library: built into the driver and into the host tests (-DWSKP_HOST).

  Why a builder and not a patched template: the number of interrupt descriptors (0..2) and the optional `wsh,layout` property change the table's
  length and every enclosing PkgLength, so patching fixed-size placeholders would need the same length arithmetic anyway. The builder keeps it in
  one tested function; the readable form of what it emits is AcpiTables/WatariSpiKbdSsdt.asl.template, and the host tests decompile the builder's
  output with iasl (when installed) and compare it with the template.

  AML encodings used [verified: ACPI specification, chapter 19 (AML grammar) and 20: PkgLength 20.2.4, NameOp, ScopeOp, DeviceOp 0x5B 0x82, MethodOp,
  BufferOp, PackageOp, String/Byte/Word/DWord data; resource descriptors 6.4.3.5.1x QWord Address Space (0x8A) and 6.4.3.6 Extended Interrupt (0x89);
  _DSD Device Properties UUID daffd814-6eba-4d8c-8a91-bc9bbf4aa301 from the UEFI Forum "_DSD Device Properties UUID and Data Structure" document].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_SPIKBD_SSDT_CORE_H_
#define WATARI_SPIKBD_SSDT_CORE_H_

#include <Library/WatariSpiKbdPlatformLib.h>

/* Largest table the builder may produce (the real one is about 0x190 bytes; the cap is a bound, not a size). */
#define WSSK_SSDT_MAX  1024u

/* Placeholder ACPI ID (DESIGN-STATUS Q-6: a registered ID only if the project is distributed). */
#define WSSK_HID  "WBHI0001"

/* The two clock rates of the SPI controller, in Hz. The layer's node does not carry them: they are build inputs of the firmware
 * (tools/build-edk2-m1.sh, WATARI_M1_SPIKBD_REFCLK_HZ / _BUS_HZ) and have no default. */
typedef struct {
  WSKP_U32  RefClkHz;    /* wsh,ref-clk-hz */
  WSKP_U32  BusHz;       /* wsh,bus-hz */
} WSSK_CLOCKS;

/* The AML PkgLength encoding (ACPI 20.2.4) of a package whose content (everything after the length bytes) is Content bytes: the value counts
 * its own length bytes; 1 byte up to value 0x3F, 2 bytes up to 0xFFF, 3 bytes up to 0xFFFFF, 4 bytes never needed here. Writes Out[0..2], returns
 * the number of bytes (1..3), or 0 if Content is too large. Exported for the boundary tests. */
WSKP_UINTN WsskPkgLength (WSKP_UINTN Content, WSKP_U8 Out[3]);

/* Build the SSDT for Node into Buf (Cap bytes); *Len receives the table length. The windows are emitted in the fixed role order spi3,
 * pinctrl_ap, pinctrl_nub (so the resource index of the Windows driver is the role number), then one Interrupt descriptor per vINTID of the
 * node (level, active high, exclusive, consumer). _DSD carries what drivers/windows/WatariSpiHid reads: wsh,regmap,
 * wsh,enable-pin, wsh,ready-pin, wsh,mode ("poll"), wsh,ref-clk-hz, wsh,bus-hz, wsh,enable-res, wsh,ready-res (memory resource index = window
 * role of the pin, 1 or 2) and, only when the node has one, wsh,layout. Fails closed: Node that WskpNodeOsUsable refuses (probe mode, missing
 * window, read-only window, ...), any mode but poll (irq is not implemented in the driver), a clock rate of 0, pin roles that are not two
 * different pin controllers, a regmap name that is empty, too long or not printable, pins or interrupt counts out of the parser's bounds
 * -> WSKP_UNSUPPORTED; NULL argument ->
 * WSKP_INVALID_PARAMETER; Cap too small -> WSKP_BUFFER_TOO_SMALL (*Len untouched on any failure; Buf may hold a partial table, and while writing the builder reserves
 * 3 bytes per open package, so Cap should be WSSK_SSDT_MAX: a Cap less than 16 bytes above the final size may fail). The ACPI checksum byte is set so that all bytes sum to zero. */
WSKP_STATUS WsskBuildSsdt (WSKP_CONST WATARI_SPIKBD_NODE *Node, WSKP_CONST WSSK_CLOCKS *Clocks, WSKP_U8 *Buf, WSKP_UINTN Cap, WSKP_UINTN *Len);

#endif
