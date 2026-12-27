/** @file
  Watari Boot, watari-usb G3 ladder: the rung engine (see WatariUsbLadderCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if defined (WATARI_USB_LADDER) || defined (WUL_HOST)

#include "WatariUsbLadderCore.h"
#include "../WatariDwc3HostDxe/WatariDwc3HostCore.h"

const WUL_RUNG  gWulRungs[WUL_RUNGS] = {
  { "A", "u-boot",     WUH_PROFILE_UBOOT, 0, 0 },
  { "B", "linux",      WUH_PROFILE_LINUX, 1, 0 },
  { "C", "linux+phy",  WUH_PROFILE_LINUX, 1, 1 },
};

typedef struct {
  char      *P;
  unsigned  N;
} TEXT;

static void TStr (TEXT *T, const char *S)
{
  while (*S != 0 && T->N < WUL_LINE_SIZE - 1) {
    T->P[T->N++] = *S++;
  }

  T->P[T->N] = 0;
}

static void TDec (TEXT *T, unsigned V)
{
  char      D[12];
  unsigned  N = 0;
  char      C[2];

  C[1] = 0;
  do {
    D[N++] = (char)('0' + V % 10);
    V     /= 10;
  } while (V != 0);

  while (N > 0) {
    C[0] = D[--N];
    TStr (T, C);
  }
}

static void THex8 (TEXT *T, WUL_U32 V)
{
  int   I;
  char  C[2];

  C[1] = 0;
  for (I = 28; I >= 0; I -= 4) {
    unsigned  D = (V >> I) & 0xf;

    C[0] = (char)(D < 10 ? '0' + D : 'a' + D - 10);
    TStr (T, C);
  }
}

static TEXT Start (char *Buffer, const char *S)
{
  TEXT  T;

  T.P    = Buffer;
  T.N    = 0;
  T.P[0] = 0;
  TStr (&T, S);
  return T;
}

WUL_U32 WulPortscPowerValue (WUL_U32 Portsc)
{
  return (Portsc & (WUL_PORTSC_RO_MASK | WUL_PORTSC_RWS_MASK)) | WUL_PORTSC_PP;
}

const char *WulSpeedName (unsigned Speed)
{
  static const char  *const Names[6] = { "?", "fs", "ls", "hs", "ss", "ssp" };

  return (Speed < 6) ? Names[Speed] : "?";
}

unsigned WulSlotSpeed (WUL_U32 Dw0, WUL_U32 Dw1, unsigned RootPort, WUL_U32 Route)
{
  if (((Dw0 & 0xfffffu) != Route) || (((Dw1 >> 16) & 0xffu) != RootPort)) {
    return 0;
  }

  return (Dw0 >> 20) & 0xfu;
}

int WulParseRung (const char *Text, unsigned Size, char *Only)
{
  *Only = 0;
  if (Text == 0) {
    return 0;
  }

  /* Size counts the NUL, as an FDT string property does */
  if ((Size == 4) && (Text[0] == 'a') && (Text[1] == 'l') && (Text[2] == 'l') && (Text[3] == 0)) {
    return 0;
  }

  if ((Size == 2) && (Text[0] >= 'A') && (Text[0] <= 'C') && (Text[1] == 0)) {
    *Only = Text[0];
    return 0;
  }

  return -1;
}

typedef struct {
  unsigned  Ms;
  WUL_U32   V;
} CHANGE;

typedef struct {
  unsigned  Ports;
  WUL_U32   First[WUL_MAX_PORTS];
  WUL_U32   Last[WUL_MAX_PORTS];
  WUL_U32   State[WUL_MAX_PORTS];
  unsigned  CcsMs[WUL_MAX_PORTS];
  int       Ccs[WUL_MAX_PORTS];
  unsigned  NumChanges[WUL_MAX_PORTS];
  CHANGE    Changes[WUL_MAX_PORTS][WUL_CHANGES];
  int       Any;
  unsigned  AnyMs;
} WATCH;

static void ChangeText (TEXT *T, unsigned Ms, WUL_U32 V)
{
  TStr (T, " @");
  TDec (T, Ms);
  TStr (T, " c");
  TDec (T, V & 1);
  TStr (T, "/p");
  TDec (T, (V >> 5) & 0xf);
  TStr (T, "/s");
  TDec (T, (V >> 10) & 0xf);
}

static void Sample (const WUL_OPS *Ops, WATCH *W, unsigned T0, int IsFirst)
{
  unsigned  I;

  for (I = 0; I < W->Ports; I++) {
    WUL_U32   V  = Ops->ReadPortsc (Ops->Ctx, I);
    unsigned  Ms = Ops->NowMs (Ops->Ctx) - T0;

    if (IsFirst) {
      W->First[I] = V;
      W->State[I] = V & WUL_PORTSC_WATCH_MASK;
    }

    W->Last[I] = V;
    if (V == 0xffffffffu) {             /* all ones is a dead read, neither a connection nor a change */
      continue;
    }

    if ((V & WUL_PORTSC_WATCH_MASK) != W->State[I]) {
      char  B[WUL_LINE_SIZE];
      TEXT  T = Start (B, "USB: change port");

      W->State[I] = V & WUL_PORTSC_WATCH_MASK;
      if (W->NumChanges[I] < WUL_CHANGES) {
        W->Changes[I][W->NumChanges[I]].Ms = Ms;
        W->Changes[I][W->NumChanges[I]].V  = V;
      }

      W->NumChanges[I]++;
      TDec (&T, I);
      ChangeText (&T, Ms, V);
      TStr (&T, " portsc=");
      THex8 (&T, V);
      Ops->Log (Ops->Ctx, B);
    }

    if (!W->Ccs[I] && ((V & WUL_PORTSC_CCS) != 0)) {
      W->Ccs[I]   = 1;
      W->CcsMs[I] = Ms;
      if (!W->Any) {
        W->Any   = 1;
        W->AnyMs = Ms;
      }
    }
  }
}

static void PortLine (const WUL_OPS *Ops, const WUL_RUNG *Rung, const WATCH *W, unsigned I)
{
  char      B[WUL_LINE_SIZE];
  TEXT      T = Start (B, "USB: ");
  unsigned  K;

  TStr (&T, Rung->Name);
  TStr (&T, " port");
  TDec (&T, I);
  TStr (&T, " first=");
  THex8 (&T, W->First[I]);
  TStr (&T, " last=");
  THex8 (&T, W->Last[I]);
  if (W->Ccs[I]) {
    TStr (&T, " ccs@");
    TDec (&T, W->CcsMs[I]);
    TStr (&T, "ms");
  } else {
    TStr (&T, " ccs=never");
  }

  Ops->Line (Ops->Ctx, B);
  if (W->NumChanges[I] == 0) {
    return;
  }

  T = Start (B, "USB: ");
  TStr (&T, Rung->Name);
  TStr (&T, " p");
  TDec (&T, I);
  TStr (&T, " n=");
  TDec (&T, W->NumChanges[I]);
  for (K = 0; (K < W->NumChanges[I]) && (K < WUL_CHANGES_SHOWN); K++) {
    ChangeText (&T, W->Changes[I][K].Ms, W->Changes[I][K].V);
  }

  Ops->Line (Ops->Ctx, B);
}

static void PortLines (const WUL_OPS *Ops, const WUL_RUNG *Rung, const WATCH *W)
{
  unsigned  Shown = 0;
  unsigned  I;
  int       Pass;

  for (Pass = 1; Pass >= 0; Pass--) {                 /* ports with CCS first */
    for (I = 0; (I < W->Ports) && (Shown < WUL_PORT_LINES); I++) {
      if (W->Ccs[I] == Pass) {
        PortLine (Ops, Rung, W, I);
        Shown++;
      }
    }
  }
}

static void RungLine (const WUL_OPS *Ops, const WUL_RUNG *Rung, const WATCH *W)
{
  char  B[WUL_LINE_SIZE];
  TEXT  T = Start (B, "USB: rung ");

  TStr (&T, Rung->Name);
  TStr (&T, " (");
  TStr (&T, Rung->Order);
  if (W->Any) {
    TStr (&T, ") CCS=yes at ");
    TDec (&T, W->AnyMs);
    TStr (&T, " ms, ports=");
  } else {
    TStr (&T, ") CCS=no in 10 s, halted, ports=");
  }

  TDec (&T, W->Ports);
  Ops->Line (Ops->Ctx, B);
}

static int IsHalted (const WUL_OPS *Ops, WUL_U32 *Cmd, WUL_U32 *Sts)
{
  *Cmd = 0;
  *Sts = 0;
  Ops->Status (Ops->Ctx, Cmd, Sts);
  return (*Cmd != 0xffffffffu) && ((*Cmd & WUH_USBCMD_RS) == 0) && ((*Sts & WUH_USBSTS_HCH) != 0);
}

unsigned WulLineCap (int Keep)
{
  return Keep ? WUL_LINES_MAX - WUL_LINES_TAIL + 1 : WUL_LINES_MAX - WUL_LINES_TAIL;
}

static void StatusLine (const WUL_OPS *Ops, int Keep, const char *What, WUL_U32 Cmd, WUL_U32 Sts, const char *Tail)
{
  char  B[WUL_LINE_SIZE];
  TEXT  T = Start (B, "USB: ");

  TStr (&T, What);
  TStr (&T, " usbcmd=");
  THex8 (&T, Cmd);
  TStr (&T, " usbsts=");
  THex8 (&T, Sts);
  TStr (&T, Tail);
  (Keep ? Ops->Keep : Ops->Line) (Ops->Ctx, B);
}

/* Clear Run/Stop and wait for HCH. 1 = halted; Cmd / Sts are the last read. */
static int ClearAndPoll (const WUL_OPS *Ops, WUL_U32 *Cmd, WUL_U32 *Sts)
{
  unsigned  T0;
  int       Halted;

  Ops->ClearRun (Ops->Ctx);
  T0 = Ops->NowMs (Ops->Ctx);
  while (((Halted = IsHalted (Ops, Cmd, Sts)) == 0) && (Ops->NowMs (Ops->Ctx) - T0 < WUL_HALT_MS)) {
    Ops->DelayMs (Ops->Ctx, 1);
  }

  return Halted;
}

/* Run/Stop = 0 here, HCH polled, and only then the disconnect; one line, printed when asked or on failure. 1 = halt proven. When
 * the controller does not halt nothing is disconnected, so nothing it may still write to is freed. */
static int Halt (const WUL_OPS *Ops, int Print)
{
  WUL_U32  Cmd;
  WUL_U32  Sts;
  int      Failed;
  int      Halted;

  if (!ClearAndPoll (Ops, &Cmd, &Sts)) {
    StatusLine (Ops, 1, "no disconnect:", Cmd, Sts, " NOT HALTED: POWER OFF");
    return 0;
  }

  Failed = Ops->Stop (Ops->Ctx);
  Halted = IsHalted (Ops, &Cmd, &Sts) && !Failed;
  if (Print || !Halted) {
    StatusLine (Ops, 1, Failed ? "stop Error" : "stop Success", Cmd, Sts, Halted ? " halted" : " NOT HALTED: POWER OFF");
  }

  return Halted;
}

/* For a ladder that stops before any controller was registered (so none was started here): halted, or in device mode with
 * Run/Stop = 0 (the same exception as before the first rung). Otherwise Run/Stop is cleared and HCH polled. 1 = proven. */
static int Idle (const WUL_OPS *Ops)
{
  WUL_U32   Cmd;
  WUL_U32   Sts;

  if (IsHalted (Ops, &Cmd, &Sts) ||
      (!Ops->HostMode (Ops->Ctx) && (Cmd != 0xffffffffu) && ((Cmd & WUH_USBCMD_RS) == 0)) ||
      ClearAndPoll (Ops, &Cmd, &Sts))
  {
    return 1;
  }

  StatusLine (Ops, 1, "halt check", Cmd, Sts, " NOT HALTED: POWER OFF");
  return 0;
}

/* Power the ports that read PP = 0. NULL, or the stop reason. */
static const char *PowerPorts (const WUL_OPS *Ops, unsigned Ports)
{
  unsigned  Wrote = 0;
  unsigned  I;

  for (I = 0; I < Ports; I++) {
    WUL_U32  V = Ops->ReadPortsc (Ops->Ctx, I);

    if ((V != 0xffffffffu) && ((V & WUL_PORTSC_PP) == 0)) {
      Ops->WritePortsc (Ops->Ctx, I, WulPortscPowerValue (V));
      Wrote |= 1u << I;
    }
  }

  if (Wrote != 0) {
    Ops->DelayMs (Ops->Ctx, WUL_PP_SETTLE_MS);
    for (I = 0; I < Ports; I++) {
      if (((Wrote & (1u << I)) != 0) && ((Ops->ReadPortsc (Ops->Ctx, I) & WUL_PORTSC_PP) == 0)) {
        return "PORTSC.PP read-back";
      }
    }
  }

  return 0;
}

static void ResultText (WUL_RESULT *R, const WUL_SELECT *S, const char *Tried, WUL_VERDICT Verdict)
{
  TEXT            T = Start (R->Text, "USB: RESULT ");
  const WUL_RUNG  *G = &gWulRungs[R->Rung];

  R->Verdict = Verdict;
  if (R->NotHalted) {
    char      B[WUL_LINE_SIZE];
    TEXT      W = Start (B, " (");
    unsigned  Full;

    TStr (&T, "NOT HALTED: POWER OFF");
    TStr (&W, G->Name);
    TStr (&W, ": ");
    TStr (&W, R->Reason);
    TStr (&W, ")");
    for (Full = 0; R->Reason[Full] != 0; Full++) {
    }

    if (T.N + Full + 6 < WUL_LINE_SIZE) {          /* the reason whole, or not at all */
      TStr (&T, B);
    }

    return;
  }

  switch (Verdict) {
    case WulWorked:
      TStr (&T, "rung ");
      TStr (&T, G->Name);
      if (S->Only != 0) {
        TStr (&T, " alone shows a device");
      } else if (R->Rung == 0) {
        TStr (&T, " (u-boot order) shows a device");
      } else {
        TStr (&T, " shows a device: confirm alone (rung=");
        TStr (&T, G->Name);
        TStr (&T, ", fresh boot)");
      }

      break;
    case WulNone:
      TStr (&T, "not fixed by these sequences: no CCS on");
      TStr (&T, Tried);
      break;
    case WulCcsNoEnum:
      TStr (&T, "rung ");
      TStr (&T, G->Name);
      TStr (&T, " saw CCS but NOTHING enumerated: stopped");
      break;
    default:
      TStr (&T, "none worked, STOP on rung ");
      TStr (&T, G->Name);
      TStr (&T, ": ");
      TStr (&T, R->Reason);
      break;
  }
}

/* The steps of one rung up to the watch. NULL, or the stop reason. *Started is set once the driver was asked to connect. */
static const char *RunRung (const WUL_OPS *Ops, const WUL_RUNG *G, WATCH *W, int *Registered, int *Started)
{
  WUL_U32      Cmd;
  WUL_U32      Sts;
  const char   *Why;
  unsigned     T0;
  unsigned     WatchStart;

  Ops->Regs (Ops->Ctx, G->Name);
  if (!IsHalted (Ops, &Cmd, &Sts)) {
    /* the one exception: nothing started yet and the core is not in host mode */
    if (*Started || Ops->HostMode (Ops->Ctx) || (Cmd == 0xffffffffu) || ((Cmd & WUH_USBCMD_RS) != 0)) {
      StatusLine (Ops, 0, "halt check FAIL", Cmd, Sts, "");
      return "not halted: no reset";
    }

    StatusLine (Ops, 0, "device mode, R/S=0:", Cmd, Sts, "");
  }

  if (G->Phy) {                                /* no DART bypass is set here: that waits for the DWC3 reset, as in A and B */
    Why = Ops->PhyCycle (Ops->Ctx);
    if (Why != 0) {
      return Why;
    }
  }

  if (G->Prologue && (Ops->Prologue (Ops->Ctx) != 0)) {
    return "prologue read-back";
  }

  if (Ops->HostInit (Ops->Ctx, G->Profile) != 0) {
    return "DWC3 init";
  }

  if (Ops->DartError (Ops->Ctx)) {
    return "DART error after init";
  }

  if (!*Registered) {
    if (Ops->Register (Ops->Ctx) != 0) {
      return "xHCI registration";
    }

    *Registered = 1;
  }

  T0       = Ops->NowMs (Ops->Ctx);
  *Started = 1;
  if (Ops->Start (Ops->Ctx) != 0) {
    return "ConnectController";
  }

  Cmd = 0;
  Sts = 0;
  Ops->Status (Ops->Ctx, &Cmd, &Sts);
  if ((Cmd == 0xffffffffu) || ((Cmd & WUH_USBCMD_RS) == 0) || ((Sts & WUH_USBSTS_HCH) != 0)) {
    return "controller not running";
  }

  W->Ports = Ops->NumPorts (Ops->Ctx);
  if ((W->Ports == 0) || (W->Ports > WUL_MAX_PORTS)) {
    W->Ports = 0;
    return "bad port count";
  }

  Why = PowerPorts (Ops, W->Ports);
  if (Why != 0) {
    return Why;
  }

  Sample (Ops, W, T0, 1);
  WatchStart = Ops->NowMs (Ops->Ctx);
  do {
    Ops->DelayMs (Ops->Ctx, WUL_SAMPLE_MS);
    Sample (Ops, W, T0, 0);
  } while (Ops->NowMs (Ops->Ctx) - WatchStart < WUL_WATCH_MS);

  if (Ops->DartError (Ops->Ctx)) {
    PortLines (Ops, G, W);
    return "DART error while running";
  }

  return 0;
}

void WulRun (const WUL_OPS *Ops, const WUL_SELECT *S, WUL_RESULT *R)
{
  static WATCH  W;                     /* about 4 KB: not on the stack */
  unsigned      Rung;
  unsigned      I;
  unsigned      Devices;
  int           Registered = 0;
  int           Started    = 0;
  int           Ran        = 0;
  WUL_VERDICT   Verdict;
  const char    *Why;
  char          Tried[8];
  unsigned      TriedN = 0;

  R->Reason    = 0;
  R->Rung      = 0;
  R->NotHalted = 0;
  Verdict   = WulNone;
  for (Rung = 0; Rung < WUL_RUNGS; Rung++) {
    const WUL_RUNG  *G = &gWulRungs[Rung];

    if ((S->Only != 0) && (S->Only != G->Name[0])) {
      continue;
    }

    if (G->Phy && !S->PhyAllowed) {
      Ops->Line (Ops->Ctx, "USB: rung C not allowed (no wel2.usb.phy=host)");
      if (S->Only != 0) {
        R->Rung   = Rung;
        R->Reason = "rung C not allowed";
        Verdict   = WulStopped;
      }

      continue;
    }

    R->Rung = Rung;
    Ran     = 1;
    for (I = 0; I < sizeof W; I++) {
      ((unsigned char *)&W)[I] = 0;
    }

    Why = RunRung (Ops, G, &W, &Registered, &Started);
    if (Why != 0) {
      R->Reason = Why;
      Verdict   = WulStopped;
      if (!(Registered ? Halt (Ops, 1) : Idle (Ops))) {
        R->NotHalted = 1;
      }

      break;
    }

    if (W.Any) {
      RungLine (Ops, G, &W);
      PortLines (Ops, G, &W);
      Devices = Ops->Enumerate (Ops->Ctx);
      Verdict = (Devices != 0) ? WulWorked : WulCcsNoEnum;
      if (Ops->DartError (Ops->Ctx)) {
        R->Reason = "DART error in enumeration";
        Verdict   = WulStopped;
      }

      if (!Halt (Ops, 1)) {
        R->NotHalted = 1;
        R->Reason    = (R->Reason != 0) ? R->Reason : "controller did not halt";
        Verdict      = WulStopped;
      }

      break;
    }

    if (!Halt (Ops, 0)) {
      R->NotHalted = 1;
      R->Reason = "controller did not halt";
      Verdict   = WulStopped;
      break;
    }

    RungLine (Ops, G, &W);
    PortLines (Ops, G, &W);
    if (Ops->DartError (Ops->Ctx)) {
      R->Reason = "DART error after stop";
      Verdict   = WulStopped;
      break;
    }

    Tried[TriedN++] = ' ';
    Tried[TriedN++] = G->Name[0];
  }

  if (!Ran && (Verdict == WulNone)) {
    R->Reason = "no rung ran";
    Verdict   = WulStopped;
  }

  Tried[TriedN] = 0;
  if (Registered && !R->NotHalted) {          /* a running controller keeps everything */
    Ops->Release (Ops->Ctx);
  }

  ResultText (R, S, Tried, Verdict);
}

#endif
