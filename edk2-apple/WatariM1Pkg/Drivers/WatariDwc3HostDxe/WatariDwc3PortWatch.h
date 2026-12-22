/** @file
  Watari Boot, watari-usb gate G2, F-56: watch the root ports after host init. Used ONLY by WatariDwc3HostDxe (the --usbhost flavour);
  it is not in WatariDwc3HostCore.c on purpose, because that file is also linked into the G3 and G5 flavours, whose register accesses
  must not change.

  READS ONLY. PORTSC has write-1-to-clear bits: it is never written (nothing here calls Io->Write32). No DMA, no new window.

  It owns its own copy of the screen lines: the core's lines with the one-time `portN portsc=` lines replaced by one summary line and
  two lines per port. Ports are numbered from 1, as the xHCI specification and macOS do.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_DWC3_PORT_WATCH_H_
#define WATARI_DWC3_PORT_WATCH_H_

#include "WatariDwc3HostCore.h"

#define WUH_XECP_MAX           32u         /* extended capabilities followed at most */
#define WUH_XECP_PROTOCOL      2u          /* Supported Protocol capability ID */
#define WUH_XECP_NAME_USB      0x20425355u /* "USB " */
#define WUH_ALL_ONES           0xffffffffu /* a read that returned no data */
#define WUH_NO_CHANGE          0xffffffffu /* ChangeMs: PORTSC never differed from the first read */
#define WUH_PORTSC_CSC         (1u << 17)
#ifdef WATARI_M1_SUSPHY_TRIAL
#define WUT_LINES              2u
#else
#define WUT_LINES              0u
#endif
#define WUH_WATCH_MAX_LINES    (WUH_MAX_LINES + WUH_MAX_PORTS_READ + 1u + WUT_LINES)   /* the core's lines, one more per port, the summary */

typedef struct {
  unsigned       Ports;
  WUH_U32        First[WUH_MAX_PORTS_READ];       /* the core's read, right after host init (0 ms) */
  WUH_U32        Last[WUH_MAX_PORTS_READ];
  WUH_U32        ChangeMs[WUH_MAX_PORTS_READ];    /* time of the first read that differed; WUH_NO_CHANGE */
  unsigned char  CcsSeen[WUH_MAX_PORTS_READ];     /* 1 once any read had CCS */
  unsigned char  CscSeen[WUH_MAX_PORTS_READ];     /* 1 once any read had CSC (sticky in the hardware: we never clear it) */
  unsigned char  NodataSeen[WUH_MAX_PORTS_READ];  /* 1 once any read was all ones */
  unsigned char  Proto[WUH_MAX_PORTS_READ];       /* 2 or 3 from Supported Protocol; 0 = unknown */
  unsigned       Reads;                           /* reads of each port, the first one included */
  WUH_U32        LastMs, GapFrom, GapTo;          /* the longest interval with no read */
  unsigned       SummaryLine;                     /* index of the summary line; the port lines follow it */
  unsigned       NumLines;
  char           Lines[WUH_WATCH_MAX_LINES][WUH_LINE_SIZE];
} WUH_WATCH;

/* Call once, right after WuhRun. With Result->Ok it reads the Supported Protocol capabilities and takes Result->PortSc as the first
 * read; otherwise it only copies the core's lines and makes no access. */
void WuwStart (const WUH_CFG *Cfg, const WUH_IO *Io, const WUH_RESULT *Result, WUH_WATCH *Watch);

/* Read every PORTSC once and rewrite the lines. ElapsedMs: time since host init. Returns the mask of ports whose value differs from the
 * previous read. Does nothing unless Result->Ok. It does not change the verdict: CCS=1 is information, not the criterion. */
unsigned WuwSample (const WUH_CFG *Cfg, const WUH_IO *Io, const WUH_RESULT *Result, WUH_WATCH *Watch, WUH_U32 ElapsedMs);

#ifdef WATARI_M1_SUSPHY_TRIAL
/* The SUSPHY trial (opt-in test build only). Phase 1: as the plain build, for WUT_CLEAR_SECOND seconds of the hold. Phase 2: one
 * read-modify-write clearing GUSB2PHYCFG.SUSPHY, then the reads go on. Skipped if any read so far had CCS. */
#define WUT_CLEAR_SECOND       10

#define WUT_OFF                0           /* host init failed: nothing */
#define WUT_WAIT               1
#define WUT_CLEARED            2
#define WUT_SKIPPED            3
#define WUT_MISMATCH           4
#define WUT_NOREAD             5

typedef struct {
  int       State;
  WUH_U32   Old, New, ClearMs;
  WUH_U32   CcsMs;                          /* first step at which any read had had CCS; WUH_NO_CHANGE: none */
  WUH_U32   PpAtClear;                      /* one bit per port */
  unsigned  Line;                           /* index of the two trial lines, before the verdict */
} WUH_TRIAL;

/* Call once, after WuwStart. */
void WutInit (const WUH_RESULT *Result, WUH_WATCH *Watch, WUH_TRIAL *Trial);

/* Call after every WuwSample. HoldSecond: the second of the on-screen hold, -1 before it. Returns 1 when the trial's state or the first
 * CCS time changed. */
int WutStep (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *Result, WUH_WATCH *Watch, WUH_TRIAL *Trial, int HoldSecond,
             WUH_U32 ElapsedMs);
#endif

#endif
