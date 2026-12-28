/** @file
  Watari Boot, watari-usb G3 ladder (docs/adr/draft-usb-host-ladder.md): the pure part of the rung engine. It tries the init
  sequences in order, in one boot, and stops at the first one that shows a device. All hardware and firmware actions are callbacks,
  so the engine, its stop rules, the PORTSC write value and the screen lines are host-tested (-DWUL_HOST).

  Per rung: print GCTL / GUSB2PHYCFG / GUSB3PIPECTL -> halt check (Run/Stop = 0 and HCH = 1, before any reset) -> (rung C) PHY
  cycle and its post checks -> (B, C) prologue -> DWC3 init -> DART check -> register (once per boot) -> connect the driver ->
  require Run/Stop = 1 and HCH = 0 -> set PORTSC.PP where it reads 0 -> watch every PORTSC for 10 s, recording each change of CCS,
  PLS or speed -> DART check. CCS on any port: stay on this rung, enumerate. CCS but no device: stop. No CCS: stop the controller,
  next rung. Any failed step ends the ladder with its reason; nothing is retried.

  Stopping: Run/Stop is cleared here first and HCH polled; only a controller proven halted is disconnected (XhciDxe's own stop
  ignores a halt timeout and frees the rings). When halt cannot be proven, on any path, NotHalted is set: the result line says
  NOT HALTED: POWER OFF and the caller must stay there for ever.

  The halt check before the very first rung has one exception: with the core not in host mode (as m1n1 left it) the xHCI cannot be
  moving data and USBSTS may not describe it, so Run/Stop = 0 alone passes [hypothesis: what HCH reads in device mode is unknown].

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_LADDER_CORE_H_
#define WATARI_USB_LADDER_CORE_H_

#ifdef WUL_HOST
#include <stdint.h>
typedef uint32_t  WUL_U32;
#else
#include <Base.h>
typedef UINT32  WUL_U32;
#endif

#define WUL_LINE_SIZE      80u
#define WUL_WATCH_MS       10000u
#define WUL_SAMPLE_MS      5u          /* the ADR asks for 10 ms or finer */
#define WUL_PP_SETTLE_MS   20u         /* port power good time before the read-back */
#define WUL_HALT_MS        100u        /* for HCH after Run/Stop = 0; xHCI 1.2 section 5.4.1.1 asks for 16 ms */

/* The screen budget. The last WUL_LINES_TAIL lines are kept for: the stop line, the two DART "post" lines, "g3 done" and the
 * result line. Everything else is dropped once the rest is full. At 2560x1600 and scale 3 the block is (57 + 2) * 27 = 1593
 * pixels high, the largest that fits. */
#define WUL_LINES_MAX      57u
#define WUL_LINES_TAIL     5u
/* The line count at which an ordinary line (Keep = 0) or the stop line (Keep = 1) is dropped. */
unsigned WulLineCap (int Keep);
#define WUL_MAX_PORTS      16u         /* watched */
#define WUL_PORT_LINES     4u          /* printed per rung: ports with CCS first, then the lowest numbers */
#define WUL_CHANGES        32u         /* kept per port; all are counted and logged */
#define WUL_CHANGES_SHOWN  3u          /* on screen per port: the first ones */

/* PORTSC (xHCI 1.2 section 5.4.8, public). Written back are only the read-only bits (ignored by the write) and the RWS bits
 * PLS 8:5, PP 9, PIC 15:14, WCE/WDE/WOE 27:25. Everything else is written 0: PED (1, RW1CS: 1 would disable the port), PR (4,
 * RW1S), LWS (16, so that PLS is not taken), the change bits CSC..CEC (23:17, RW1CS), CAS (24), 29:28 reserved, WPR (31, RW1S). */
#define WUL_PORTSC_CCS        (1u << 0)
#define WUL_PORTSC_PP         (1u << 9)
#define WUL_PORTSC_RO_MASK    0x40003c09u   /* CCS, OCA, speed 13:10, DR */
#define WUL_PORTSC_RWS_MASK   0x0e00c3e0u   /* PLS, PP, PIC, WCE, WDE, WOE */
#define WUL_PORTSC_WATCH_MASK 0x00003de1u   /* CCS, PLS 8:5, speed 13:10 */
WUL_U32 WulPortscPowerValue (WUL_U32 Portsc);

/* Speed name of a PORTSC / slot context speed ID: "fs", "ls", "hs", "ss", "ssp", "?" (default PSI ids, xHCI 1.2 table 7-13). */
const char *WulSpeedName (unsigned Speed);

/* Is this Slot Context (dword 0 and 1) the device at root port RootPort (1-based) behind Route (the route string: one nibble per
 * hub tier, the hub's 1-based port)? If so returns the speed ID, else 0. */
unsigned WulSlotSpeed (WUL_U32 Dw0, WUL_U32 Dw1, unsigned RootPort, WUL_U32 Route);

typedef struct {
  char         Name[2];       /* "A", "B", "C" */
  const char   *Order;
  int          Profile;       /* WUH_PROFILE_* */
  int          Prologue;
  int          Phy;           /* the USB2 PHY cycle of rung C first */
} WUL_RUNG;

#define WUL_RUNGS  3u
extern const WUL_RUNG  gWulRungs[WUL_RUNGS];

/* What the boot arguments asked for. */
typedef struct {
  char  Only;                 /* 'A', 'B', 'C', or 0 = all */
  int   PhyAllowed;           /* wel2.usb.phy=host and the two windows */
} WUL_SELECT;

/* "A" | "B" | "C" | "all" (NULL = all). 0, or -1 for anything else. */
int WulParseRung (const char *Text, unsigned Size, char *Only);

/* int callbacks return 0 for success unless said otherwise; "const char *" ones return NULL or the stop reason. */
typedef struct {
  void         (*Regs)(void *Ctx, const char *Rung);             /* print GCTL, GUSB2PHYCFG, GUSB3PIPECTL */
  int          (*HostMode)(void *Ctx);                           /* non-zero: GCTL.PRTCAPDIR is host */
  void         (*Status)(void *Ctx, WUL_U32 *Usbcmd, WUL_U32 *Usbsts);
  const char  *(*PhyCycle)(void *Ctx);                           /* rung C: the writes of the ADR and the post checks */
  int          (*Prologue)(void *Ctx);
  int          (*HostInit)(void *Ctx, int Profile);
  int          (*Register)(void *Ctx);                           /* DART bypass + registration; called once */
  int          (*Start)(void *Ctx);                              /* ConnectController: the controller runs */
  unsigned     (*NumPorts)(void *Ctx);
  WUL_U32      (*ReadPortsc)(void *Ctx, unsigned Port);
  void         (*WritePortsc)(void *Ctx, unsigned Port, WUL_U32 Value);
  unsigned     (*NowMs)(void *Ctx);                              /* monotonic */
  void         (*DelayMs)(void *Ctx, unsigned Ms);
  int          (*DartError)(void *Ctx);                          /* non-zero: a DART holds its error flag */
  unsigned     (*Enumerate)(void *Ctx);                          /* wait, list and test; returns the USB interfaces seen */
  int          (*Stop)(void *Ctx);                               /* DisconnectController; non-zero = that failed. Only called
                                                                    * with the controller halted */
  void         (*Release)(void *Ctx);                            /* remove the registration, once, at the end */
  void         (*Line)(void *Ctx, const char *Text);             /* one screen line, at most 79 characters */
  void         (*Log)(void *Ctx, const char *Text);              /* serial only */
  void         (*Keep)(void *Ctx, const char *Text);             /* the stop line: WulLineCap (1), never dropped */
  void         (*ClearRun)(void *Ctx);                           /* clear USBCMD.RS only; nothing when USBCMD reads all ones */
  void         *Ctx;
} WUL_OPS;

typedef enum {
  WulWorked = 0,        /* a rung shows a device */
  WulNone,              /* no rung saw CCS */
  WulCcsNoEnum,         /* CCS seen, nothing enumerated */
  WulStopped            /* a stop rule fired */
} WUL_VERDICT;

typedef struct {
  WUL_VERDICT  Verdict;
  unsigned     Rung;                              /* the last rung that started */
  const char   *Reason;                           /* WulStopped only */
  int          NotHalted;                         /* halt not proven: print, paint and never leave (the machine must be off) */
  char         Text[WUL_LINE_SIZE];               /* the plain result line, for the caller to print last */
} WUL_RESULT;

void WulRun (const WUL_OPS *Ops, const WUL_SELECT *Select, WUL_RESULT *Result);

#endif
