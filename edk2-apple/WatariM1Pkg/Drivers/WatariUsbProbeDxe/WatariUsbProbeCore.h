/** @file
  Watari Boot, watari-usb gate G1b: the pure part of the USB probe reader.

  What it does: given a read-only MMIO accessor and the windows that Watari EL2 mapped read-only into the guest (node
  /watari-usb, mode "probe"), it reads the DART status registers and the DWC3 core identification, decides the DART verdict
  and formats the result as short lines (at most 80 characters, "USB: <module> <step> <ok|FAIL reason> [k=v ...]").
  What it never does: write. The only function pointer it is given reads 32 bits; there is no write accessor anywhere in this
  file, and the layer maps the windows read-only anyway (a write would halt the layer with its fatal dump).

  No libc, no EDK2 library: plain C so that the same file is built (a) into the DXE driver WatariUsbProbeDxe, (b) into the host
  tests with a fake register file, (c) into the bench's EL1 reader (el2/guest/bench/usbreader.c).

  Register facts [verified: re/usb-route.md 2.1 and 6.1, which cite the public apple-dart.c register map and the Linux dwc3 core.h]:
    DART:  PARAMS1 +0x00, PARAMS2 +0x04 (bit 0 = bypass supported), ERROR +0x40 (bit 31 flag, 27:24 stream, 11:0 code),
           ERROR_ADDR_LO/HI +0x50/+0x54, CONFIG +0x60 (bit 15 = LOCK), STREAMS_ENABLE +0xfc, TCR(sid) +0x100 + 4*sid
           (bit 7 translate enable, bit 8 BYPASS_DART, bit 12 BYPASS_DAPF).
    DWC3:  GCTL +0xc110 (PRTCAPDIR = bits 13:12: 1 host, 2 device, 3 OTG), GSNPSID +0xc120 (0x5533xxxx DWC3, 0x3331xxxx DWC_usb31),
           GHWPARAMS0 +0xc140 [hypothesis: from memory of core.h; printed raw, never interpreted here].
  The stream read on DART instance i is stream i (the dwc3 node has two iommus: stream 0 on the first DART, stream 1 on the second)
  [verified: re/usb-route.md 2.1].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_PROBE_CORE_H_
#define WATARI_USB_PROBE_CORE_H_

#ifdef WUP_HOST
#include <stdint.h>
typedef uint32_t  WUP_U32;
typedef uint64_t  WUP_U64;
#else
#include <Base.h>
typedef UINT32  WUP_U32;
typedef UINT64  WUP_U64;
#endif

#define WUP_DART_PARAMS1         0x00
#define WUP_DART_PARAMS2         0x04
#define WUP_DART_ERROR           0x40
#define WUP_DART_ERROR_ADDR_LO   0x50
#define WUP_DART_ERROR_ADDR_HI   0x54
#define WUP_DART_CONFIG          0x60
#define WUP_DART_STREAMS_ENABLE  0xfc
#define WUP_DART_TCR(sid)        (0x100 + 4 * (sid))
#define WUP_DART_CONFIG_LOCK     (1u << 15)
#define WUP_DART_ERROR_FLAG      (1u << 31)
#define WUP_DART_PARAMS2_BYPASS  1u
#define WUP_DART_TCR_TRANSLATE   (1u << 7)
#define WUP_DART_TCR_BYPASS_DART (1u << 8)
#define WUP_DART_TCR_BYPASS_DAPF (1u << 12)
#define WUP_DART_TCR_BYPASS      (WUP_DART_TCR_BYPASS_DART | WUP_DART_TCR_BYPASS_DAPF)

#define WUP_DWC3_GCTL            0xc110
#define WUP_DWC3_GSNPSID         0xc120
#define WUP_DWC3_GHWPARAMS0      0xc140

/* The verdicts of DESIGN-IN-THE-SMALL 3.2 / tools/m3a/ehw3.py dart_verdict (same names, same precedence). */
typedef enum {
  WupVerdictAlreadyBypass   = 0,   /* every enabled stream (0/1 of both instances): both bypass bits set, translate bit 7 clear */
  WupVerdictLockedTranslating = 1, /* CONFIG bit 15 set on an instance (and not already in bypass) */
  WupVerdictErrorPending    = 2,   /* ERROR bit 31 set on an instance */
  WupVerdictNoBypassSupport = 3,   /* PARAMS2 bit 0 clear on an instance */
  WupVerdictNoEnabledStream = 4,   /* unlocked and able, but neither stream 0 nor 1 is enabled in STREAMS_ENABLE */
  WupVerdictCanSetBypass    = 5,   /* unlocked, able, an enabled stream not in bypass: a later gate could set it */
  WupVerdictNotRead         = 6    /* a DART window was not mapped (its block is not powered): no joint verdict */
} WUP_VERDICT;

typedef WUP_U32 (*WUP_READ32)(void *Ctx, WUP_U64 Address);

typedef struct {
  WUP_U64      Base;        /* absolute physical address of the DART window */
  unsigned     Sid;         /* the stream read: 0 on the first DART, 1 on the second */
  int          Present;     /* the window is in the node: read it */
  WUP_U32      Params1, Params2, Error, ErrorAddrLo, ErrorAddrHi, Config, StreamsEnable;
  WUP_U32      Tcr[2];      /* TCR of streams 0 and 1 of this instance */
} WUP_DART;

typedef struct {
  WUP_U64  Base;
  int      Present;
  WUP_U32  Gctl, Gsnpsid, Ghwparams0;
  unsigned PrtCapDir;       /* GCTL[13:12] */
  const char *Core;         /* "dwc3", "dwc31", or "unknown" */
} WUP_DWC3;

typedef struct {
  unsigned  Ctl;
  WUP_U32   Powered;
  WUP_DWC3  Dwc3;
  WUP_DART  Dart[2];
  WUP_VERDICT Combined;     /* the joint verdict of both instances (WupVerdictNotRead unless both were read) */
} WUP_RESULT;

/* Pure: the joint verdict of the two instances (both Present, registers filled), as ehw3.py dart_verdict: already-bypass first (every enabled
 * stream 0/1 of both instances has both bypass bits set and translate clear), then locked, error pending, no bypass support, no enabled
 * stream (neither stream 0 nor 1 enabled in STREAMS_ENABLE), else can-set-bypass. Only streams enabled in STREAMS_ENABLE count. */
WUP_VERDICT WupDecide (const WUP_DART D[2]);

const char *WupVerdictName (WUP_VERDICT V);

/* Read everything the Result says is Present, through Read32 only. Fills the registers, the verdicts and Combined.
 * Present flags and Base fields must be set by the caller (from the FDT node); everything else is overwritten. */
void WupProbe (WUP_RESULT *Result, WUP_READ32 Read32, void *Ctx);

/* Format the result as lines of at most 79 characters + NUL, each line in its own Lines[i] (LineSize bytes each, at least 80).
 * Returns the number of lines (at most MaxLines). */
unsigned WupFormat (const WUP_RESULT *Result, char *Lines, unsigned LineSize, unsigned MaxLines);

#endif
