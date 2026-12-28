/** @file
  Watari Boot, watari-usb gate G2: the pure part of WatariDwc3HostInit (DESIGN-IN-THE-SMALL 3.3).

  What it does: with the layer node saying mode "host" and the powered mask covering DWC3 + both DARTs, it brings the DWC3 core to
  "xHCI halted and ready": core soft reset through DCTL.CSFTRST (RUN_STOP cleared, bit polled clear, bounded), PRTCAPDIR = host,
  step 4 (GFLADJ / GSBUSCFG0/1 READ only and reported; GUSB2PHYCFG.SUSPHY set after PRTCAPDIR), then it WAITS for USBSTS.HCH = 1 and
  CNR = 0 and READS the xHCI capability and port registers. It prints what it saw as `USB: ...` lines.
  What it never does: write USBCMD (nor any xHCI register at all: Run/Stop is never set, INTE is never set, no HCRST), program a
  ring or DCBAA, use a DMA buffer, or touch a DART. The write accessor is guarded here: only DCTL, GCTL, GUSB2PHYCFG are writable by
  default (GUSB3PIPECTL and the vendor block 0xcd38/0xcd3c/0xcd40 only behind the opt-in flags of WUH_CFG, default OFF); any other
  write is refused by the core itself and counted as a bug.

  Sources: re/dwc3-m1-step4-facts.md (section 4 step table; Linux dwc3 core.c / dwc3-apple.c as public facts, no code copied).
  Note for the bench: the QEMU model (tools/qemu-watari/patches/0011) still models the old GCTL bit 11 / PHYSOFTRST resets, so
  tools/run-usb-g2.sh needs a model update to DCTL.CSFTRST before it passes again.

  No libc, no EDK2 library: plain C, built (a) into the DXE driver WatariDwc3HostDxe, (b) into the host tests with a fake register file.

  Register facts:
    xHCI 1.2 [verified: xHCI spec 1.2, public]: CAPLENGTH byte 0, HCIVERSION 16 bits at +2, HCSPARAMS1 +4 (MaxPorts 31:24),
      HCCPARAMS1 +0x10 (AC64 bit 0); operational base = CAPLENGTH: USBCMD +0 (R/S bit 0, HCRST bit 1, INTE bit 2), USBSTS +4
      (HCH bit 0, CNR bit 11), PORTSC(n) at op + 0x400 + 0x10 * n (CCS bit 0, PED bit 1, port speed 13:10).
    The reset is DCTL (0xc704) RUN_STOP bit 31 cleared + CSFTRST bit 30 set in one write, polled until bit 30 reads 0, 10 x 20 ms
      [verified: Linux core.c dwc3_core_soft_reset as the method; that it applies to this core and that its revision counts as >= 1.90a is
      [hypothesis] until measured on the M1]. GCTL bit 11 and the PHYSOFTRST bits are NOT toggled [verified by absence: facts note 2].
      Done before PRTCAPDIR = host (the M1 core is left halted in device mode). The 50 ms wait for revisions <= 1.80a is not done.
    Step 4 [verified: facts note 1.1/1.2/4]: GFLADJ 0xc630 and GSBUSCFG0/1 0xc100/0xc104 are never written (the device tree gives no value),
      only read once for the evidence line. GUSB2PHYCFG SUSPHY bit 6 is set after PRTCAPDIR. Opt-in, default OFF, [hypothesis] (Marco decides):
      GUSB3PIPECTL SUSPHY bit 17 (Usb3Susphy) and the vendor block (VendorCio), placed before PRTCAPDIR as in dwc3-apple.c.
    DWC3 global block [verified: re/usb-route.md 2.1 and m3b-usb 2.4 for the offsets GCTL 0xc110, GSNPSID 0xc120]:
      GCTL PRTCAPDIR 13:12 (1 host); GUSB2PHYCFG +0xc200 SUSPHY bit 6; GUSB3PIPECTL +0xc2c0 SUSPHY bit 17 (opt-in); DCTL +0xc704
      (reset, see above). GCTL bit 11 and PHYSOFTRST bit 31 exist but are not used by this core. And
      GSNPSID top 16 bits 0x5533 / 0x3331 / 0x3332 (usb3 / usb31 / usb32) [hypothesis: Synopsys id convention; the M1's own value
      0x33313130 is verified, docs/sessions/2026-12-11-ciani-01.md]; anything else fails `unsupported gsnpsid=<v>`.
    The xHCI registers sit at offset 0 of the DWC3 window (the ADT window is 0xcd00 long, the global block starts at 0xc100)
      [verified: re/usb-route.md 1.2 for the window, the offset 0 is the design's choice, DESIGN-IN-THE-SMALL 3.3 step 5].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_DWC3_HOST_CORE_H_
#define WATARI_DWC3_HOST_CORE_H_

#ifdef WUH_HOST
#include <stdint.h>
typedef uint32_t  WUH_U32;
typedef uint64_t  WUH_U64;
#else
#include <Base.h>
typedef UINT32  WUH_U32;
typedef UINT64  WUH_U64;
#endif

/* DWC3 global block */
#define WUH_DWC3_GSBUSCFG0    0xc100u
#define WUH_DWC3_GSBUSCFG1    0xc104u
#define WUH_DWC3_GCTL         0xc110u
#define WUH_DWC3_GSNPSID      0xc120u
#define WUH_DWC3_GUSB2PHYCFG  0xc200u
#define WUH_DWC3_GUSB3PIPECTL 0xc2c0u
#define WUH_DWC3_GFLADJ       0xc630u
#define WUH_DWC3_DCTL         0xc704u
#define WUH_DCTL_RUN_STOP     (1u << 31)
#define WUH_DCTL_CSFTRST      (1u << 30)
#define WUH_SUSPHY_U2         (1u << 6)     /* GUSB2PHYCFG.SUSPHY */
#define WUH_SUSPHY_U3         (1u << 17)    /* GUSB3PIPECTL.SUSPHY */
/* Apple vendor block inside the DWC3 window (dwc3_apple_setup_cio), opt-in only [hypothesis: needed for USB3, not USB2] */
#define WUH_VND_CD38          0xcd38u
#define WUH_VND_CD3C          0xcd3cu
#define WUH_VND_CD40          0xcd40u
#define WUH_VND_CD38_VAL      0x0f800f80u
#define WUH_VND_CD3C_VAL      0x0fc00fc0u
#define WUH_VND_CD40_MASK     0x00ffffffu   /* bits 23:16 = 0x14, 15:8 = 0x0a, 7:0 = 0x10 */
#define WUH_VND_CD40_VAL      0x00140a10u
#define WUH_VND_MIN_LEN       0xcd44u       /* the window must cover 0xcd40 + 4 when VendorCio is on */
#define WUH_GCTL_PRTCAPDIR_SHIFT 12
#define WUH_GCTL_PRTCAPDIR_MASK  (3u << WUH_GCTL_PRTCAPDIR_SHIFT)
#define WUH_PRTCAPDIR_HOST    1u
#define WUH_PRTCAPDIR_DEVICE  2u
/* GSNPSID top 16 bits accepted: 0x5533 DWC_usb3, 0x3331 DWC_usb31, 0x3332 DWC_usb32 [hypothesis: Synopsys IP id convention]. The M1
 * reads 0x33313130, family 0x3331 [verified: docs/sessions/2026-12-11-ciani-01.md]. */
#define WUH_GSNPSID_USB3      0x5533u
#define WUH_GSNPSID_USB31     0x3331u
#define WUH_GSNPSID_USB32     0x3332u

/* Init profiles (WUH_CFG.Profile), docs/adr/draft-usb-host-ladder.md. 0 is the G2 / G5 sequence, register trace unchanged.
 * UBOOT (rung A): U-Boot's order (GCTL.CORESOFTRESET around both PHYSOFTRST bits, 100 ms twice, SCALEDOWN / DISSCRAMBLE cleared,
 * DSBLCLKGTNG cleared if GHWPARAMS1 offers clock gating, PRTCAPDIR = host, SUSPHY left as found, no DCTL.CSFTRST).
 * LINUX (rung B): profile 0 plus the GCTL bits of UBOOT's core init (SCALEDOWN, DISSCRAMBLE, clock gating), the vendor block and
 * both SUSPHY bits. */
#define WUH_PROFILE_DEFAULT   0
#define WUH_PROFILE_UBOOT     1
#define WUH_PROFILE_LINUX     2

/* Bits used by the UBOOT profile. Numbers of the public DWC3 register map (Linux / U-Boot core.h) [hypothesis: not re-read for this
 * core, never measured on the M1]. */
#define WUH_DWC3_GHWPARAMS1       0xc144u
#define WUH_GCTL_DSBLCLKGTNG      (1u << 0)
#define WUH_GCTL_DISSCRAMBLE      (1u << 3)
#define WUH_GCTL_SCALEDOWN_MASK   (3u << 4)
#define WUH_GCTL_CORESOFTRESET    (1u << 11)
#define WUH_PHYSOFTRST            (1u << 31)     /* GUSB2PHYCFG and GUSB3PIPECTL */
#define WUH_HWPARAMS1_PWROPT(V)   (((V) >> 24) & 3u)
#define WUH_PWROPT_CLOCK_GATING   1u
#define WUH_UBOOT_RESET_US        100000u

/* xHCI */
#define WUH_XHCI_CAPLENGTH_MIN 0x20u       /* the capability block is at least 0x20 bytes (xHCI 1.2 section 5.3) */
#define WUH_XHCI_CAPLENGTH_MAX 0x100u      /* sanity bound, ours */
#define WUH_XHCI_HCSPARAMS1    0x04u
#define WUH_XHCI_HCCPARAMS1    0x10u
#define WUH_OP_USBCMD          0x00u
#define WUH_OP_USBSTS          0x04u
#define WUH_OP_PORTSC          0x400u
#define WUH_USBCMD_RS          (1u << 0)
#define WUH_USBCMD_INTE        (1u << 2)
#define WUH_USBSTS_HCH         (1u << 0)
#define WUH_USBSTS_CNR         (1u << 11)
#define WUH_MAX_PORTS_READ     16u
#define WUH_PORTSC_PP          (1u << 9)
#define WUH_PORTSC_RO_MASK     0x40003c09u   /* as WUL_PORTSC_* of the ladder: CCS, OCA, speed, DR */
#define WUH_PORTSC_RWS_MASK    0x0e00c3e0u   /* PLS, PP, PIC, WCE, WDE, WOE */
#define WUH_PP_SETTLE_US       20000u

/* The bounded waits (all times in microseconds; every loop counts iterations, so a stuck register costs at most these). */
#define WUH_POLL_STEP_US       1000u
#define WUH_RESET_STEP_US      20000u      /* DCTL.CSFTRST poll: 10 x 20 ms [verified: Linux dwc3_core_soft_reset, usb31 >= 1.90a] */
#define WUH_RESET_POLLS        10u
#define WUH_READY_POLLS        1000u       /* up to 1 s for HCH = 1, CNR = 0 */

#define WUH_MAX_LINES          26u         /* 6 fixed lines + 16 ports + the verdict, with room */
#define WUH_LINE_SIZE          80u

/* The three accessors. Delay waits at least Us microseconds (the host tests just count them). */
typedef WUH_U32 (*WUH_READ32)(void *Ctx, WUH_U64 Address);
typedef void    (*WUH_WRITE32)(void *Ctx, WUH_U64 Address, WUH_U32 Value);
typedef void    (*WUH_DELAY)(void *Ctx, unsigned Us);

typedef struct {
  WUH_READ32   Read32;
  WUH_WRITE32  Write32;
  WUH_DELAY    Delay;
  void         *Ctx;
} WUH_IO;

/* What the DXE glue read from the layer's node. */
typedef struct {
  int      ModeIsHost;        /* watari,mode is exactly "host" */
  WUH_U32  Powered;           /* watari,powered: bit 0 DWC3, bit 1 DART stream 0, bit 2 DART stream 1 */
  int      HaveDwc3, HaveDart0, HaveDart1;   /* the three windows are in reg / reg-names and mapped (the DARTs are never read here) */
  WUH_U64  Dwc3Base, Dwc3Len;
  int      Usb3Susphy;        /* opt-in, default 0 [hypothesis]: also set GUSB3PIPECTL.SUSPHY (bit 17) after PRTCAPDIR */
  int      VendorCio;         /* opt-in, default 0 [hypothesis]: write the Apple vendor block 0xcd38/0xcd3c/0xcd40 before PRTCAPDIR */
  int       Profile;          /* WUH_PROFILE_*; 0 unless the G3 ladder test build asks for another */
  const char *ParseError;     /* NULL, or a full refusal text ("refused ...") from WuhParseNode or the glue (cells): nothing is touched */
} WUH_CFG;

/* The DWC3 window must cover every register the core touches: the highest DWC3-global one is DCTL 0xc704 (+4 = 0xc708), and with the VendorCio opt-in 0xcd40 (+4 = 0xcd44, see WUH_VND_MIN_LEN), and the highest xHCI one is
 * PORTSC of port 15 at CAPLENGTH (<= 0x100) + 0x400 + 0xf0 + 4 = 0x5f4 [verified: xHCI 1.2 section 5.4.8]. The ADT length of the block is
 * 0xcd00 [verified: re/usb-route.md 1.2], which covers both. The layer maps 16 KB granules, so base and length are 16 KB aligned. */
#define WUH_DWC3_MIN_LEN     0xcd00u
#define WUH_WINDOW_ALIGN_MASK 0x3fffu
#define WUH_MAX_WINDOWS      8u

/* Pure parse of the node's `reg` (Size bytes of big-endian cells, 2 address + 2 size cells per window) and `reg-names` (NUL separated
 * strings): every name is bounded inside NamesSize, a duplicate name or a count of names different from the count of windows is an error.
 * Sets HaveDwc3/Dwc3Base/Dwc3Len/HaveDart0/HaveDart1. Returns NULL, or a full refusal text. */
const char *WuhParseNode (WUH_CFG *Cfg, const unsigned char *Reg, unsigned RegSize, const char *Names, unsigned NamesSize);

/* The preconditions alone (mode, powered mask, windows present and sane): NULL when all hold, else the full refusal text. WuhRun calls it
 * first; the DXE glue calls it before mapping the window. Touches no register. */
const char *WuhCheck (const WUH_CFG *Cfg);

#define WUH_POWERED_ALL  0x7u

typedef struct {
  int       Ok;                                     /* 1 only after the last step */
  int       Refused;                                /* the preconditions failed: no register was touched */
  WUH_U32   Dctl, Gfladj, Gsbuscfg0, Gsbuscfg1, Gusb2, Gusb3;
  WUH_U32   Gsnpsid, Gctl, CapLength, HciVersion, Hcsparams1, Hccparams1, Usbsts, Usbcmd;
  unsigned  MaxPorts, PortsRead;
  WUH_U32   PortSc[WUH_MAX_PORTS_READ];
  unsigned  NumLines;
  char      Lines[WUH_MAX_LINES][WUH_LINE_SIZE];    /* "USB: ..." lines, each at most 79 characters + NUL; the last is the verdict */
  int       HostWritten;                            /* PRTCAPDIR = host was written: later FAIL lines say so */
  unsigned  BadWrites;                              /* writes the guard refused: must stay 0 */
} WUH_RESULT;

/* The write guard, pure: may a write that turns Old into New land on offset Off with this configuration? The registers and the BITS
 * each profile may change; the vendor block has no bit check (CD38 / CD3C are written whole). */
int WuhWriteAllowed (const WUH_CFG *Cfg, unsigned Off, WUH_U32 Old, WUH_U32 New);

/* The ladder's prologue before rungs B and C: clear both SUSPHY bits and set PRTCAPDIR = device, the state from which the DCTL
 * reset has been run. Same write guard (as the LINUX profile). Returns 1 when all three read back, else 0. Call only with the
 * xHCI halted. */
int WuhPrologue (const WUH_CFG *Cfg, const WUH_IO *Io);

/* For a caller that resets a controller it did not start (the Windows path): 0 = not halted, do not reset (one FAIL line). 1 = may
 * reset (halted, or still in device mode with Run/Stop = 0, which gets one line). Reads only. */
int WuhResetAllowed (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *Result);

/* Set PORTSC.PP on the root ports that read 0, AFTER the xHCI driver has run its HCRST (rung A's point). Appends one line; returns the
 * number of ports that did not read back powered (1 when the capability registers are unusable). */
unsigned WuhPowerPorts (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *Result);

/* Run the whole sequence (steps 1..6 and the formatting of step 7). Never returns an error code: the verdict is Result->Ok and the
 * last line. Any failure stops touching the hardware at once. */
void WuhRun (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *Result);

#ifdef WATARI_M1_SUSPHY_TRIAL
/* Only in the opt-in SUSPHY trial build: clear GUSB2PHYCFG.SUSPHY after a successful WuhRun. See the .c for the return value. */
int WuhSusphyClear (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *Result, WUH_U32 *Old, WUH_U32 *New);
#endif

#endif
