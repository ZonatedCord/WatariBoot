/** @file
  Watari Boot, watari-usb gate G3: the pure part of the DART step (DESIGN-IN-THE-SMALL 3.2, provisional bypass route,
  docs/adr/draft-usb-dma-route.md item 7). It reads the two DART instances in front of one DWC3, decides, and only for a verdict
  "can set bypass" writes the two bypass bits of the enabled streams 0 / 1, reads them back and invalidates.

  It never writes TTBR, CONFIG, STREAMS_ENABLE or ERROR, never touches a stream that is not enabled, never clears a lock.
  Plain C: built into the DXE driver and into the host tests (-DWDA_HOST) with a fake register file.

  Register offsets and bits [verified: re/usb-route.md 2.1, Linux apple-dart.c as a public fact source; no code copied]:
    PARAMS1 0x00, PARAMS2 0x04 (bit 0 bypass supported), STREAM_COMMAND 0x20 (BUSY bit 2, INVALIDATE bit 20), STREAM_SELECT 0x34,
    ERROR 0x40 (flag bit 31), ERROR_ADDR 0x50 / 0x54, CONFIG 0x60 (LOCK bit 15), STREAMS_ENABLE 0xfc,
    TCR(sid) 0x100 + 4 * sid (translate bit 7, bypass-DART bit 8, bypass-DAPF bit 12).
  Writing the whole TCR as exactly 0x1100 (translate cleared) is our choice [hypothesis: what a set translate bit does next to the
  bypass bits is not public, so it is not left set].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_DART_CORE_H_
#define WATARI_DART_CORE_H_

#ifdef WDA_HOST
#include <stdint.h>
typedef uint32_t  WDA_U32;
typedef uint64_t  WDA_U64;
#else
#include <Base.h>
typedef UINT32  WDA_U32;
typedef UINT64  WDA_U64;
#endif

#define WDA_PARAMS1          0x00u
#define WDA_PARAMS2          0x04u
#define WDA_STREAM_COMMAND   0x20u
#define WDA_STREAM_SELECT    0x34u
#define WDA_ERROR            0x40u
#define WDA_ERROR_ADDR_LO    0x50u
#define WDA_ERROR_ADDR_HI    0x54u
#define WDA_CONFIG           0x60u
#define WDA_STREAMS_ENABLE   0xfcu
#define WDA_TCR(Sid)         (0x100u + 4u * (Sid))

#define WDA_PARAMS2_BYPASS   (1u << 0)
#define WDA_CMD_BUSY         (1u << 2)
#define WDA_CMD_INVALIDATE   (1u << 20)
#define WDA_ERROR_FLAG       (1u << 31)
#define WDA_CONFIG_LOCK      (1u << 15)
#define WDA_TCR_TRANSLATE    (1u << 7)
#define WDA_TCR_BYPASS       ((1u << 8) | (1u << 12))

#define WDA_STREAMS          2u          /* the two streams of one controller (ids 0 and 1) */
#define WDA_INSTANCES        2u          /* two DART windows per controller */
#define WDA_BUSY_POLLS       100u        /* x 1 ms */

typedef struct {
  WDA_U32  (*Read32)(void *Ctx, WDA_U64 Address);
  void     (*Write32)(void *Ctx, WDA_U64 Address, WDA_U32 Value);
  void     (*Delay)(void *Ctx, unsigned Us);
  void     *Ctx;
} WDA_IO;

typedef struct {
  WDA_U32  Params1, Params2, Config, StreamsEnable, Error, ErrorAddrLo, ErrorAddrHi;
  WDA_U32  Tcr[WDA_STREAMS];
} WDA_SNAPSHOT;

/* Ordered by severity: the verdict of a controller is the largest of its two instances. */
typedef enum {
  WdaAlreadyBypass = 0,
  WdaCanSetBypass,
  WdaNoEnabledStream,
  WdaNoBypassSupport,
  WdaErrorPending,
  WdaLockedTranslating
} WDA_VERDICT;

/* Read only. */
void WdaProbe (const WDA_IO *Io, WDA_U64 Base, WDA_SNAPSHOT *Snap);

/* Pure. */
WDA_VERDICT WdaDecideOne (const WDA_SNAPSHOT *Snap);
WDA_VERDICT WdaDecide (const WDA_SNAPSHOT Snap[WDA_INSTANCES]);
const char *WdaVerdictName (WDA_VERDICT Verdict);

#define WDA_OK            0
#define WDA_E_MODE       (-1)      /* DmaMode is 0: nothing written */
#define WDA_E_VERDICT    (-2)      /* the verdict does not allow bypass: nothing written */
#define WDA_E_READBACK   (-3)      /* a TCR did not read back */
#define WDA_E_TIMEOUT    (-4)      /* STREAM_COMMAND BUSY stayed set */

/* Probe both instances again, decide, and set bypass where the verdict is CanSetBypass. AlreadyBypass: no write, WDA_OK. */
int WdaApplyBypass (const WDA_IO *Io, const WDA_U64 Base[WDA_INSTANCES], int DmaMode);

#endif
