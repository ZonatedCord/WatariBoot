/** @file
  Watari Boot, watari-usb gate G2, F-56: the port watch. See WatariDwc3PortWatch.h. Pure: reads only, through WUH_IO.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariDwc3PortWatch.h"

typedef struct {
  char      *P;
  unsigned  N;
} LINE;

static void LStr (LINE *L, const char *S)
{
  while (*S != 0 && L->N < WUH_LINE_SIZE - 1) {
    L->P[L->N++] = *S++;
  }

  L->P[L->N] = 0;
}

static void LHex8 (LINE *L, WUH_U32 V)
{
  char      T[9];
  unsigned  I;

  for (I = 0; I < 8; I++) {
    unsigned  D = (V >> (28 - 4 * I)) & 0xf;

    T[I] = (char)(D < 10 ? '0' + D : 'a' + D - 10);
  }

  T[8] = 0;
  LStr (L, T);
}

static void LDec (LINE *L, WUH_U32 V)
{
  char      T[12];
  unsigned  N = sizeof (T) - 1;

  T[N] = 0;
  do {
    T[--N] = (char)('0' + V % 10);
    V     /= 10;
  } while (V != 0);
  LStr (L, T + N);
}

static LINE LineAt (WUH_WATCH *W, unsigned Index)
{
  LINE  L;

  L.P    = W->Lines[Index];
  L.N    = 0;
  L.P[0] = 0;
  LStr (&L, "USB: ");
  return L;
}

static void CopyLine (char *To, const char *From)
{
  unsigned  I;

  for (I = 0; I < WUH_LINE_SIZE; I++) {
    To[I] = From[I];
  }
}

static const char *SpeedName (unsigned S)
{
  switch (S) {
    case 0:  return "none";
    case 1:  return "fs";
    case 2:  return "ls";
    case 3:  return "hs";
    case 4:  return "ss";
    case 5:  return "ssp";
    default: return "?";
  }
}

static void Flag (LINE *L, const char *Name, unsigned V)
{
  LStr (L, Name);
  LDec (L, V);
}

/* The summary and the two lines of every port, rewritten in place: the block has the same number of lines for the whole hold. */
static void Format (WUH_WATCH *W)
{
  LINE      L;
  unsigned  I;

  L = LineAt (W, W->SummaryLine);
  LStr (&L, "ports read ");
  LDec (&L, W->Reads);
  LStr (&L, " times to ");
  LDec (&L, W->LastMs);
  LStr (&L, "ms; longest not sampled ");
  LDec (&L, W->GapFrom);
  LStr (&L, "-");
  LDec (&L, W->GapTo);
  LStr (&L, "ms");

  for (I = 0; I < W->Ports; I++) {
    WUH_U32  V = W->Last[I];

    L = LineAt (W, W->SummaryLine + 1 + 2 * I);
    LStr (&L, "port");
    LDec (&L, I + 1);
    LStr (&L, W->Proto[I] == 2 ? " usb2" : (W->Proto[I] == 3 ? " usb3" : " usb?"));
    LStr (&L, " first=");
    LHex8 (&L, W->First[I]);
    LStr (&L, " latest=");
    LHex8 (&L, V);
    if (W->ChangeMs[I] == WUH_NO_CHANGE) {
      LStr (&L, " no change");
    } else {
      LStr (&L, " change@");
      LDec (&L, W->ChangeMs[I]);
      LStr (&L, "ms");
    }

    L = LineAt (W, W->SummaryLine + 2 + 2 * I);
    LStr (&L, "port");
    LDec (&L, I + 1);
    if (V == WUH_ALL_ONES) {
      LStr (&L, " reads all-ones (no data)");
    } else {
      Flag (&L, " CCS=", V & 1);
      Flag (&L, " PED=", (V >> 1) & 1);
      LStr (&L, " speed=");
      LStr (&L, SpeedName ((V >> 10) & 0xf));
      Flag (&L, " PLS=", (V >> 5) & 0xf);
    }

    Flag (&L, " ccs-seen=", W->CcsSeen[I]);
    Flag (&L, " csc-seen=", W->CscSeen[I]);
    Flag (&L, " nodata-seen=", W->NodataSeen[I]);
  }
}

/* One value of one port: the latest value and the sticky flags. */
static void Note (WUH_WATCH *W, unsigned I, WUH_U32 V)
{
  W->Last[I] = V;
  if (V == WUH_ALL_ONES) {
    W->NodataSeen[I] = 1;
    return;
  }

  W->CcsSeen[I] |= (unsigned char)(V & 1);
  W->CscSeen[I] |= (unsigned char)((V & WUH_PORTSC_CSC) != 0);
}

/* xHCI extended capabilities, Supported Protocol (ID 2) [verified: xHCI 1.2 sections 7 and 7.2]: which root ports are USB2 and which
 * USB3. Reads only. Every dword read lies in [0x20, limit), limit = the start of the DWC3 global block (or the window's end if lower);
 * at most WUH_XECP_MAX capabilities are followed; the pointer only moves forward. */
static void ReadProtocols (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_U32 Hccparams1, WUH_WATCH *W)
{
  unsigned  Limit;
  unsigned  Off;
  unsigned  N;
  unsigned  P;

  Limit = (Cfg->Dwc3Len < WUH_DWC3_GSBUSCFG0) ? (unsigned)Cfg->Dwc3Len : WUH_DWC3_GSBUSCFG0;
  Off   = (Hccparams1 >> 16) * 4;
  for (N = 0; N < WUH_XECP_MAX; N++) {
    WUH_U32   Head;
    unsigned  Next;

    if ((Off < WUH_XHCI_CAPLENGTH_MIN) || (Off + 4 > Limit)) {
      return;
    }

    Head = Io->Read32 (Io->Ctx, Cfg->Dwc3Base + Off);
    if (Head == WUH_ALL_ONES) {
      return;
    }

    if (((Head & 0xff) == WUH_XECP_PROTOCOL) && (Off + 12 <= Limit) &&
        (Io->Read32 (Io->Ctx, Cfg->Dwc3Base + Off + 4) == WUH_XECP_NAME_USB))
    {
      WUH_U32   Range = Io->Read32 (Io->Ctx, Cfg->Dwc3Base + Off + 8);
      unsigned  First = Range & 0xff;                      /* 1-based */
      unsigned  Count = (Range >> 8) & 0xff;

      for (P = First; (First != 0) && (P < First + Count) && (P <= W->Ports); P++) {
        W->Proto[P - 1] = (unsigned char)(Head >> 24);
      }
    }

    Next = (Head >> 8) & 0xff;
    if (Next == 0) {
      return;
    }

    Off += Next * 4;
  }
}

void WuwStart (const WUH_CFG *Cfg, const WUH_IO *Io, const WUH_RESULT *R, WUH_WATCH *W)
{
  unsigned  I;
  unsigned  Keep;

  for (I = 0; I < sizeof (*W); I++) {
    ((unsigned char *)W)[I] = 0;
  }

  if (!R->Ok) {
    for (I = 0; I < R->NumLines; I++) {
      CopyLine (W->Lines[I], R->Lines[I]);
    }

    W->NumLines = R->NumLines;
    return;
  }

  /* The core's last lines are one per port and then the verdict. */
  W->Ports = R->PortsRead;
  Keep     = R->NumLines - 1 - R->PortsRead;
  for (I = 0; I < Keep; I++) {
    CopyLine (W->Lines[I], R->Lines[I]);
  }

  W->SummaryLine = Keep;
  W->NumLines    = Keep + 1 + 2 * W->Ports + 1;
  CopyLine (W->Lines[W->NumLines - 1], R->Lines[R->NumLines - 1]);

  W->Reads = 1;
  for (I = 0; I < W->Ports; I++) {
    W->First[I]    = R->PortSc[I];
    W->ChangeMs[I] = WUH_NO_CHANGE;
    Note (W, I, R->PortSc[I]);
  }

  ReadProtocols (Cfg, Io, R->Hccparams1, W);
  Format (W);
}

unsigned WuwSample (const WUH_CFG *Cfg, const WUH_IO *Io, const WUH_RESULT *R, WUH_WATCH *W, WUH_U32 ElapsedMs)
{
  unsigned  I;
  unsigned  Changed = 0;

  if (!R->Ok) {
    return 0;
  }

  if (ElapsedMs - W->LastMs > W->GapTo - W->GapFrom) {
    W->GapFrom = W->LastMs;
    W->GapTo   = ElapsedMs;
  }

  W->LastMs = ElapsedMs;
  W->Reads++;
  for (I = 0; I < W->Ports; I++) {
    WUH_U32  V = Io->Read32 (Io->Ctx, Cfg->Dwc3Base + R->CapLength + WUH_OP_PORTSC + 0x10 * I);

    if (V != W->Last[I]) {
      Changed |= 1u << I;
    }

    if ((V != WUH_ALL_ONES) && (V != W->First[I]) && (W->ChangeMs[I] == WUH_NO_CHANGE)) {
      W->ChangeMs[I] = ElapsedMs;
    }

    Note (W, I, V);
  }

  Format (W);
  return Changed;
}

#ifdef WATARI_M1_SUSPHY_TRIAL
/* PORTSC.PP (bit 9) of every port, one bit each. */
static WUH_U32 PpMask (const WUH_WATCH *W)
{
  unsigned  I;
  WUH_U32   M = 0;

  for (I = 0; I < W->Ports; I++) {
    M |= ((W->Last[I] >> 9) & 1) << I;
  }

  return M;
}

/* "10" = PP set on port 1, clear on port 2; '?' for a port that read all ones. */
static void LPp (LINE *L, const WUH_WATCH *W, WUH_U32 Mask)
{
  unsigned  I;

  for (I = 0; I < W->Ports; I++) {
    LStr (L, (W->Last[I] == WUH_ALL_ONES) ? "?" : (((Mask >> I) & 1) ? "1" : "0"));
  }
}

static void TrialFormat (WUH_WATCH *W, const WUH_TRIAL *T)
{
  LINE  L;

  L = LineAt (W, T->Line);
  LStr (&L, "susphy trial: ");
  switch (T->State) {
    case WUT_WAIT:
      LStr (&L, "phase 1, SUSPHY still set, no extra write yet");
      break;
    case WUT_SKIPPED:
      LStr (&L, "skipped, CCS seen in phase 1, no write");
      break;
    case WUT_NOREAD:
      LStr (&L, "reads all-ones, no write");
      break;
    default:
      LStr (&L, "U2 ");
      LHex8 (&L, T->Old);
      LStr (&L, " -> ");
      LHex8 (&L, T->New);
      LStr (&L, (T->State == WUT_CLEARED) ? ", cleared at " : ", READ-BACK MISMATCH at ");
      LDec (&L, T->ClearMs);
      LStr (&L, "ms");
      break;
  }

  L = LineAt (W, T->Line + 1);
  LStr (&L, "susphy trial: PP at-clear=");
  if ((T->State == WUT_CLEARED) || (T->State == WUT_MISMATCH)) {
    LPp (&L, W, T->PpAtClear);
  } else {
    LStr (&L, "-");
  }

  LStr (&L, " now=");
  LPp (&L, W, PpMask (W));
  if (T->CcsMs == WUH_NO_CHANGE) {
    LStr (&L, " ccs@none");
  } else {
    LStr (&L, " ccs@");
    LDec (&L, T->CcsMs);
    LStr (&L, "ms");
  }
}

void WutInit (const WUH_RESULT *R, WUH_WATCH *W, WUH_TRIAL *T)
{
  unsigned  I;

  for (I = 0; I < sizeof (*T); I++) {
    ((unsigned char *)T)[I] = 0;
  }

  T->CcsMs = WUH_NO_CHANGE;
  if (!R->Ok) {
    return;
  }

  /* the two trial lines go before the verdict */
  T->State = WUT_WAIT;
  T->Line  = W->NumLines - 1;
  CopyLine (W->Lines[T->Line + 2], W->Lines[T->Line]);
  W->NumLines += WUT_LINES;
  TrialFormat (W, T);
}

int WutStep (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, WUH_WATCH *W, WUH_TRIAL *T, int HoldSecond, WUH_U32 ElapsedMs)
{
  unsigned  I;
  int       Seen = 0;
  int       NoData = 0;
  int       Changed = 0;

  if (T->State == WUT_OFF) {
    return 0;
  }

  for (I = 0; I < W->Ports; I++) {
    Seen   |= W->CcsSeen[I];
    NoData |= W->NodataSeen[I];
  }

  if (Seen && (T->CcsMs == WUH_NO_CHANGE)) {
    T->CcsMs = ElapsedMs;
    Changed  = 1;
  }

  if ((T->State == WUT_WAIT) && (HoldSecond >= WUT_CLEAR_SECOND)) {
    Changed = 1;
    if (Seen) {
      T->State = WUT_SKIPPED;
    } else if (NoData) {                                  /* a port read all ones: the block is not trustworthy, write nothing */
      T->State = WUT_NOREAD;
    } else {
      int  Rc;

      T->PpAtClear = PpMask (W);
      Rc           = WuhSusphyClear (Cfg, Io, R, &T->Old, &T->New);
      T->ClearMs   = ElapsedMs;
      T->State     = (Rc < 0) ? WUT_NOREAD : ((Rc != 0) ? WUT_CLEARED : WUT_MISMATCH);
    }
  }

  TrialFormat (W, T);
  return Changed;
}
#endif
