/** @file
  Watari Boot, watari-spi-kbd K-7: WatariSpiKbdPlatformLib. One header for:

    1. the node parser (pure, no boot services): turns the properties of the layer's /watari-spi-kbd node into WATARI_SPIKBD_NODE,
       failing closed on anything missing, duplicated, malformed or unknown;
    2. the EDK2 glue (WatariSpiKbdGetNode, WatariSpiKbdRealOps, WatariSpiKbdMapWindow; WatariSpiKbdPlatformLib.c, EDK2 builds only).

  Built two ways: in EDK2 (WatariSpiKbdPlatformLib.inf) and on the host with -DWSKP_HOST (tests/Makefile). On the host the status
  constants carry the same numeric values as the UEFI ones (error = bit 63 set + code) [verified: UEFI spec appendix D status codes].

  What the layer emits [verified: el2/vgic/fdt_build.c (node block "watari-spi-kbd K-5"), el2/boot/spi_windows.c, el2/include/wel2_spi.h,
  el2/tests/test_spi_windows.c t_fdt_probe_node]: node `watari-spi-kbd@<spi3 base>` under the root (#address-cells = #size-cells = 2
  [verified: el2/vgic/fdt_build.c root block]) with
    compatible        "watari,spi-kbd"
    reg               4 cells per window (base hi/lo, size hi/lo), one to three windows
    reg-names         "spi3", "pinctrl_ap", "pinctrl_nub" (the order of the reg entries; the table order of the layer)
    watari,mode       "probe" | "poll" | "irq"           (no node at all = off)
    watari,pins       2 cells: enable pin, ready pin
    watari,pin-ctrls  2 strings: the window name each pin lives on (enable, ready)
    watari,gsiv       empty today (no interrupt is routed); 0 to 2 u32 vINTIDs in mode irq
    watari,powered    u32 mask (bit0 spi3, bit1 sio, bit2 spi_p, bit3 pinctrl)
    watari,layout     u32, only when the loader passed one
    watari,regmap     string, name of the register-map table of drivers/spi-hid ("v1")
  Window permissions follow the layer's table, not the node: a window is read/write for the OS when [verified: el2/boot/spi_windows.c g_win and
  spi_windows_is_rw]: mode poll: spi3 and pinctrl_ap; mode irq: all three; mode probe: none. [hypothesis H-5: the roles of the two pin
  controllers may swap at G1; then the layer's table and WSKP_RoleRw change together.]

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_SPIKBD_PLATFORM_LIB_H_
#define WATARI_SPIKBD_PLATFORM_LIB_H_

#ifdef WSKP_HOST
#include <stddef.h>
#include <stdint.h>
typedef uint8_t    WSKP_U8;
typedef uint32_t   WSKP_U32;
typedef uint64_t   WSKP_U64;
typedef uintptr_t  WSKP_UINTN;
typedef int        WSKP_BOOL;
typedef uintptr_t  WSKP_STATUS;
#define WSKP_ERR(Code)  (((WSKP_STATUS)1 << (sizeof (WSKP_STATUS) * 8 - 1)) | (Code))
#define WSKP_SUCCESS            ((WSKP_STATUS)0)
#define WSKP_INVALID_PARAMETER  WSKP_ERR (2)
#define WSKP_UNSUPPORTED        WSKP_ERR (3)
#define WSKP_BUFFER_TOO_SMALL   WSKP_ERR (5)
#define WSKP_NOT_FOUND          WSKP_ERR (14)
#define WSKP_CONST  const
#else
#include <Uefi.h>
typedef UINT8    WSKP_U8;
typedef UINT32   WSKP_U32;
typedef UINT64   WSKP_U64;
typedef UINTN    WSKP_UINTN;
typedef BOOLEAN  WSKP_BOOL;
typedef EFI_STATUS  WSKP_STATUS;
#define WSKP_SUCCESS            EFI_SUCCESS
#define WSKP_INVALID_PARAMETER  EFI_INVALID_PARAMETER
#define WSKP_UNSUPPORTED        EFI_UNSUPPORTED
#define WSKP_BUFFER_TOO_SMALL   EFI_BUFFER_TOO_SMALL
#define WSKP_NOT_FOUND          EFI_NOT_FOUND
#define WSKP_CONST  CONST
#endif

/* Modes (shared by the layer, the loader and EDK2: DESIGN-IN-THE-SMALL 1). A node never says OFF: no node is off. */
#define WATARI_SPIKBD_MODE_OFF    0u
#define WATARI_SPIKBD_MODE_PROBE  1u
#define WATARI_SPIKBD_MODE_POLL   2u
#define WATARI_SPIKBD_MODE_IRQ    3u

/* Window roles, in the table order of the layer. */
#define WATARI_SPIKBD_ROLE_SPI3     0u
#define WATARI_SPIKBD_ROLE_PIN_AP   1u
#define WATARI_SPIKBD_ROLE_PIN_NUB  2u
#define WATARI_SPIKBD_ROLES         3u

/* watari,powered bits [verified: el2/include/wel2_spi.h]. */
#define WATARI_SPIKBD_POWERED_ALL  0xFu

/* Parser bounds and limits. */
#define WSKP_WINDOW_SIZE      0x4000u   /* one 16 KB granule [verified: el2/boot/spi_windows.c, hypothesis: the ADT length is read at G1] */
#define WSKP_MAX_GSIV         2u
#define WSKP_REGMAP_MAX       16u       /* characters incl. NUL */
#define WSKP_PIN_LIMIT        512u      /* the pin controller exposes 512 pin registers [verified: DESIGN-IN-THE-SMALL 2.2] */
#define WSKP_GSIV_MIN         32u       /* GIC SPI INTIDs [verified: GICv3 architecture: SPI 32..1019] */
#define WSKP_GSIV_MAX         1019u

typedef struct {
  WSKP_U32   Role;          /* WATARI_SPIKBD_ROLE_* */
  WSKP_U64   Base;
  WSKP_U64   Size;
  WSKP_BOOL  Rw;            /* the OS may write the window in this mode (see the header comment) */
} WATARI_SPIKBD_WINDOW;

typedef struct {
  WSKP_U32              Mode;                         /* WATARI_SPIKBD_MODE_PROBE..IRQ */
  WSKP_U32              NumWindows;                   /* 1..3, in the order of the node's reg */
  WATARI_SPIKBD_WINDOW  Window[WATARI_SPIKBD_ROLES];
  WSKP_U32              EnablePin, ReadyPin;
  WSKP_U32              EnableRole, ReadyRole;        /* the window role each pin lives on */
  WSKP_U32              NumGsiv;                      /* 0..WSKP_MAX_GSIV */
  WSKP_U32              Gsiv[WSKP_MAX_GSIV];
  WSKP_U32              PoweredMask;
  WSKP_BOOL             HasLayout;
  WSKP_U32              Layout;
  char                  Regmap[WSKP_REGMAP_MAX];      /* "v1" */
} WATARI_SPIKBD_NODE;

/* The already-fetched properties of the node. A NULL pointer = the property is absent. Sizes are in bytes. */
typedef struct {
  WSKP_BOOL        CompatFound;    /* a node with compatible "watari,spi-kbd" exists */
  WSKP_BOOL        Duplicate;      /* a SECOND node with that compatible exists: refused */
  WSKP_CONST char  *Mode;      WSKP_U32 ModeSize;
  WSKP_CONST void  *Reg;       WSKP_U32 RegSize;
  WSKP_CONST char  *RegNames;  WSKP_U32 RegNamesSize;      /* NUL-separated list, every name NUL-terminated */
  WSKP_CONST void  *Pins;      WSKP_U32 PinsSize;          /* 2 big-endian u32 */
  WSKP_CONST char  *PinCtrls;  WSKP_U32 PinCtrlsSize;      /* 2 names */
  WSKP_CONST void  *Gsiv;      WSKP_U32 GsivSize;          /* present (maybe empty: size 0) or absent */
  WSKP_BOOL        GsivPresent;                            /* needed: an empty property may come with a NULL or a valid pointer */
  WSKP_CONST void  *Powered;   WSKP_U32 PoweredSize;
  WSKP_CONST void  *Layout;    WSKP_U32 LayoutSize;        /* optional */
  WSKP_CONST char  *Regmap;    WSKP_U32 RegmapSize;
  WSKP_U32         AddressCells;   /* #address-cells of the parent: must be 2 */
  WSKP_U32         SizeCells;      /* #size-cells of the parent: must be 2 */
} WSKP_NODE_PROPS;

/* Mode string -> WATARI_SPIKBD_MODE_PROBE/POLL/IRQ. "off" and everything else is UNSUPPORTED (a node never says off); an unterminated
 * string is UNSUPPORTED; NULL argument INVALID_PARAMETER. */
WSKP_STATUS WskpParseMode (WSKP_CONST char *Str, WSKP_U32 Size, WSKP_U32 *Mode);

/* Whether the role's window is read/write for the OS in this mode (the layer's table). */
WSKP_BOOL WskpRoleRw (WSKP_U32 Mode, WSKP_U32 Role);

/* Status of WskpParseNode (closed set):
 *   WSKP_INVALID_PARAMETER  Props or Node NULL (caller bug); Node untouched
 *   WSKP_NOT_FOUND          no compatible node, or a REQUIRED property absent (mode, reg, reg-names, pins, pin-ctrls, gsiv, powered, regmap)
 *   WSKP_UNSUPPORTED        anything malformed, duplicated or unknown: second node, bad cells, bad mode, reg size not a multiple of 16 or 0
 *                           or above 3 windows, reg-names count != windows, an unknown or duplicate role name, spi3 absent, a window not
 *                           WSKP_WINDOW_SIZE long / not aligned / wrapping / overlapping another, pins not two values below WSKP_PIN_LIMIT
 *                           or equal, pin-ctrls not two different known role names (a probe node may name a window it did not map), gsiv not a multiple of 4,
 *                           more than WSKP_MAX_GSIV, outside GIC SPI range, duplicated, or present in a mode other than irq, powered above
 *                           0xf or (modes poll, irq) below 0xf, layout not 4 bytes, regmap not a known table name
 * Node is written only on WSKP_SUCCESS. */
WSKP_STATUS WskpParseNode (WSKP_CONST WSKP_NODE_PROPS *Props, WATARI_SPIKBD_NODE *Node);

/* Pure policy: may the OS use the windows of this node? True only when the mode is poll or irq (probe maps every window read-only: the
 * driver could not reset the device), all three windows are present, powered is 0xf, spi3 and the enable pin's controller are
 * read/write and, in mode irq, so is the ready pin's. Used by WatariSpiKbdSsdtDxe: no SSDT otherwise. */
WSKP_BOOL WskpNodeOsUsable (WSKP_CONST WATARI_SPIKBD_NODE *Node);

/* The window of a role, or NULL. */
WSKP_CONST WATARI_SPIKBD_WINDOW *WskpFindWindow (WSKP_CONST WATARI_SPIKBD_NODE *Node, WSKP_U32 Role);

/* The role name as it appears in reg-names ("spi3", "pinctrl_ap", "pinctrl_nub"); NULL outside the set. */
WSKP_CONST char *WskpRoleName (WSKP_U32 Role);

/* ---- EDK2 glue (WatariSpiKbdPlatformLib.c; not built on the host) ---- */
#ifndef WSKP_HOST
#define WATARI_SPIKBD_COMPATIBLE  "watari,spi-kbd"

typedef struct {
  UINT32 (*Read32)  (UINTN Address);
  VOID   (*Write32) (UINTN Address, UINT32 Value);   /* a DSB follows the store */
  VOID   (*DelayUs) (UINTN Microseconds);
} WATARI_SPIKBD_MMIO_OPS;

EFI_STATUS WatariSpiKbdGetNode (OUT WATARI_SPIKBD_NODE *Node);   /* EFI_NOT_FOUND if the node is absent; EFI_UNSUPPORTED if malformed or duplicated; Node filled only on EFI_SUCCESS */
CONST WATARI_SPIKBD_MMIO_OPS *WatariSpiKbdRealOps (VOID);       /* volatile MMIO with a DSB after each write; never NULL */

/* Make [Base, Base+Length) device memory (UC) for the firmware's own page tables: GCD AddMemorySpace if the range does not exist yet,
 * EFI_ACCESS_DENIED if it is RAM / reserved memory (never touched), then SetMemorySpaceAttributes UC. The layer's stage 2 decides what
 * the CPU may actually do there. */
EFI_STATUS WatariSpiKbdMapWindow (IN UINT64 Base, IN UINT64 Length);
#endif

#endif
