/** @file
  Watari Boot, watari-usb U-1: WatariUsbPlatformLib (DESIGN-IN-THE-SMALL 1 and 3.1). One header for the three parts:

    1. the node parser (pure, no boot services): turns the properties of the layer's /watari-usb node into WATARI_USB_NODE;
    2. WATARI_MMIO_OPS and the EDK2 glue (WatariUsbGetNode, WatariUsbRealOps; WatariUsbPlatformLib.c, EDK2 builds only);
    3. the panel strings: the closed status set and the `USB: <module> <step> <ok|FAIL reason> [k=v ...]` line formatter.

  Built two ways: in EDK2 (WatariUsbPlatformLib.inf) and on the host with -DWUPL_HOST (tests/Makefile). On the host the status
  constants carry the same numeric values as the UEFI ones (error = bit 63 set + code) [verified: UEFI spec appendix D status codes].

  What the layer emits [verified: el2/vgic/fdt_build.c:490-512, el2/tests/test_usb_windows.c:628-682]: node `watari-usb@<dwc3 base>` under
  the root (#address-cells = 2, #size-cells = 2 [verified: fdt_build.c:381-382]) with `compatible` = "watari,usb-host", `reg` (4 cells per
  window: base hi/lo, size hi/lo), `reg-names` ("dwc3", "dart0", "dart1", in the order the windows exist), `watari,mode` (string),
  `watari,ctl`, `watari,gsiv` (809), `watari,powered` (u32, bit 0 dwc3, bit 1 dart0, bit 2 dart1 [verified: el2/include/wel2_usb.h:20]).
  NOT emitted yet (DESIGN-IN-THE-SMALL 2 lists `watari,dma-type` and `watari,route`; fdt_build.c does not write them): DmaCoherent and
  RouteIsLayer therefore stay FALSE, and the parser does not look for the properties. [hypothesis: they will be added with gate G3]

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_PLATFORM_LIB_H_
#define WATARI_USB_PLATFORM_LIB_H_

#ifdef WUPL_HOST
#include <stddef.h>
#include <stdint.h>
typedef uint32_t   WUPL_U32;
typedef uint64_t   WUPL_U64;
typedef uintptr_t  WUPL_UINTN;
typedef int        WUPL_BOOL;
typedef uintptr_t  WUPL_STATUS;
#define WUPL_ERR(Code)  (((WUPL_STATUS)1 << (sizeof (WUPL_STATUS) * 8 - 1)) | (Code))
#define WUPL_SUCCESS            ((WUPL_STATUS)0)
#define WUPL_INVALID_PARAMETER  WUPL_ERR (2)
#define WUPL_UNSUPPORTED        WUPL_ERR (3)
#define WUPL_NOT_READY          WUPL_ERR (6)
#define WUPL_DEVICE_ERROR       WUPL_ERR (7)
#define WUPL_NOT_FOUND          WUPL_ERR (14)
#define WUPL_ACCESS_DENIED      WUPL_ERR (15)
#define WUPL_TIMEOUT            WUPL_ERR (18)
#define WUPL_CONST  const
#else
#include <Uefi.h>
typedef UINT32   WUPL_U32;
typedef UINT64   WUPL_U64;
typedef UINTN    WUPL_UINTN;
typedef BOOLEAN  WUPL_BOOL;
typedef EFI_STATUS  WUPL_STATUS;
#define WUPL_SUCCESS            EFI_SUCCESS
#define WUPL_INVALID_PARAMETER  EFI_INVALID_PARAMETER
#define WUPL_UNSUPPORTED        EFI_UNSUPPORTED
#define WUPL_NOT_READY          EFI_NOT_READY
#define WUPL_DEVICE_ERROR       EFI_DEVICE_ERROR
#define WUPL_NOT_FOUND          EFI_NOT_FOUND
#define WUPL_ACCESS_DENIED      EFI_ACCESS_DENIED
#define WUPL_TIMEOUT            EFI_TIMEOUT
#define WUPL_CONST  CONST
#endif

/* Mode (shared by the layer and EDK2): DESIGN-IN-THE-SMALL 1. Parsing "dma" is allowed; nothing in this library enables anything. */
#define WATARI_USB_MODE_OFF    0u
#define WATARI_USB_MODE_PROBE  1u
#define WATARI_USB_MODE_HOST   2u
#define WATARI_USB_MODE_DMA    3u

/* Powered mask bits (watari,powered). */
#define WATARI_USB_POWERED_DWC3   (1u << 0)
#define WATARI_USB_POWERED_DART0  (1u << 1)
#define WATARI_USB_POWERED_DART1  (1u << 2)

/* The panel line limit: DESIGN-IN-THE-SMALL 1, at most 80 characters (NUL not counted). */
#define WUPL_LINE_MAX  80u

/* Parser bounds (ours). */
#define WUPL_MAX_WINDOWS  8u
#define WUPL_MAX_NAME     16u

typedef struct {
  WUPL_U32 (*Read32)  (WUPL_UINTN Address);
  void     (*Write32) (WUPL_UINTN Address, WUPL_U32 Value);
  void     (*DelayUs) (WUPL_UINTN Microseconds);
} WATARI_MMIO_OPS;

typedef struct {
  WUPL_U32   Mode;           /* WATARI_USB_MODE_*, 0..3 */
  WUPL_U32   Ctl;            /* 0 or 1 */
  WUPL_U64   Dwc3Base;
  WUPL_U32   Dwc3Len;
  WUPL_U64   DartBase[2];    /* stream 0 and 1; 0 = that window is absent from the node */
  WUPL_U32   Gsiv;           /* watari,gsiv (809 today); 0 if the property is absent */
  WUPL_U32   PoweredMask;    /* watari,powered; a clear bit = the DXE must not read that window; absent property -> 0 (fail closed) */
  WUPL_BOOL  DmaCoherent;    /* not emitted by the layer yet -> FALSE */
  WUPL_BOOL  RouteIsLayer;   /* not emitted by the layer yet -> FALSE */
} WATARI_USB_NODE;

/* ---- 1. the pure parser ---- */

/* The already-fetched properties of the node. A NULL pointer = the property is absent. Sizes are in bytes. */
typedef struct {
  WUPL_BOOL        CompatFound;   /* a node with compatible "watari,usb-host" exists */
  WUPL_CONST char  *Mode;         WUPL_U32 ModeSize;       /* `watari,mode`, a NUL-terminated string */
  WUPL_CONST void  *Ctl;          WUPL_U32 CtlSize;        /* `watari,ctl`, one big-endian u32 */
  WUPL_CONST void  *Gsiv;         WUPL_U32 GsivSize;       /* `watari,gsiv`, optional */
  WUPL_CONST void  *Powered;      WUPL_U32 PoweredSize;    /* `watari,powered`, optional (absent -> 0) */
  WUPL_CONST void  *Reg;          WUPL_U32 RegSize;        /* `reg` */
  WUPL_CONST char  *RegNames;     WUPL_U32 RegNamesSize;   /* `reg-names`: NUL-separated list, every name NUL-terminated */
  WUPL_U32         AddressCells;  /* #address-cells of the parent: must be 2 */
  WUPL_U32         SizeCells;     /* #size-cells of the parent: must be 2 */
} WUPL_NODE_PROPS;

/* Mode string -> WATARI_USB_MODE_*. Bounded by Size (the NUL must lie inside it). Returns WUPL_SUCCESS, or WUPL_UNSUPPORTED for an
 * unknown or unterminated string, WUPL_INVALID_PARAMETER for a NULL argument. */
WUPL_STATUS WuplParseMode (WUPL_CONST char *Str, WUPL_U32 Size, WUPL_U32 *Mode);

/* Status of WuplParseNode (the closed set of DESIGN-IN-THE-SMALL 1):
 *   WUPL_INVALID_PARAMETER  Props or Node is NULL (a caller bug); Node untouched
 *   WUPL_NOT_FOUND          no compatible node, or reg / reg-names absent, or no "dwc3" window
 *   WUPL_UNSUPPORTED        anything malformed: unknown or unterminated mode, bad ctl (size, not 0/1), bad cells (not 2/2), reg
 *                           size 0 or not a multiple of 16, more windows than WUPL_MAX_WINDOWS, reg-names count != window count,
 *                           duplicate name, unterminated names, a window with length 0 / wrapping / dwc3 length above 32 bits
 * Node is written only on WUPL_SUCCESS. */
WUPL_STATUS WuplParseNode (WUPL_CONST WUPL_NODE_PROPS *Props, WATARI_USB_NODE *Node);

/* ---- 3. panel strings ---- */

/* The short reason word of a status: "ok", "no-node", "unsupported", "locked", "not-ready", "timeout", "devfault", "badparam".
 * Any status outside the closed set returns "badparam" (a fixed fallback: the caller's status is itself the bug; never ASSERTs). */
WUPL_CONST char *WuplStatusWord (WUPL_STATUS Status);

/* True if Status is one of the eight members of the closed set. */
WUPL_BOOL WuplStatusIsKnown (WUPL_STATUS Status);

/* Build `USB: <Module> <Step> ok` or `USB: <Module> <Step> FAIL <word>[ <Detail>][ <Extra>]` into Buf (Size bytes, always NUL-terminated
 * when Size > 0). Detail carries the register for timeout ("dwc3-reset") and "<reg>=<val>" for devfault; it is appended for any failure
 * when non-empty. Extra is a free " k=v k=v" tail (also appended after "ok"). Module / Step NULL or empty print as "?". The line is cut at
 * WUPL_LINE_MAX characters (and at Size - 1). ACCESS_DENIED always prints "locked"; the cause (mode too low, stage-2 fault) goes in Detail.
 * Returns the number of characters written (NUL not counted); 0 if Buf is NULL or Size is 0. */
WUPL_U32 WuplFormatLine (char *Buf, WUPL_U32 Size, WUPL_CONST char *Module, WUPL_CONST char *Step, WUPL_STATUS Status,
                         WUPL_CONST char *Detail, WUPL_CONST char *Extra);

/* ---- 2. EDK2 glue (WatariUsbPlatformLib.c; not built on the host) ---- */
#ifndef WUPL_HOST
EFI_STATUS WatariUsbGetNode (OUT WATARI_USB_NODE *Node);   /* EFI_NOT_FOUND if the node is absent; Node filled only on EFI_SUCCESS */
CONST WATARI_MMIO_OPS *WatariUsbRealOps (VOID);            /* volatile MMIO with a DSB after each write; never NULL */

/* The node's compatible string (also what the drivers hand to FdtClient->FindCompatibleNode). Not WATARI_USB_NODE: that is the struct. */
#define WATARI_USB_COMPATIBLE  "watari,usb-host"

/* Shared helpers of the test-build drivers (P-4c): big-endian cell readers over an FDT property (read as 32-bit words exactly as the
 * drivers always did) and the EDK2 device-memory mapping. */
UINT32 WatariUsbReadBe32 (IN CONST UINT32 *P);
UINT64 WatariUsbReadBe64 (IN CONST UINT32 *P);          /* two cells: high word first */

/* Make [Base, Base+Length) device memory (UC) for the firmware's own page tables: GCD AddMemorySpace if the range does not exist yet,
 * EFI_ACCESS_DENIED if it is RAM / reserved memory (never touched), then SetMemorySpaceAttributes UC. The layer's stage 2 decides
 * what the CPU may actually do there. */
EFI_STATUS WatariUsbMapWindow (IN UINT64 Base, IN UINT64 Length);
#endif

#endif
