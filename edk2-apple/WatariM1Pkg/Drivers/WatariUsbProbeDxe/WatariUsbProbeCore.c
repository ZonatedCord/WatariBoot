/** @file
  Watari Boot, watari-usb gate G1b: the pure part of the USB probe reader. See WatariUsbProbeCore.h.
  Reads only: the sole accessor is WUP_READ32. No libc.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariUsbProbeCore.h"

WUP_VERDICT
WupDecide (
  WUP_U32  Params2,
  WUP_U32  Config,
  WUP_U32  Error,
  WUP_U32  Tcr
  )
{
  if ((Error & WUP_DART_ERROR_FLAG) != 0) {
    return WupVerdictErrorPending;
  }

  if ((Tcr & WUP_DART_TCR_BYPASS) == WUP_DART_TCR_BYPASS) {
    return WupVerdictAlreadyBypass;
  }

  if ((Params2 & WUP_DART_PARAMS2_BYPASS) == 0) {
    return WupVerdictNoBypassSupport;
  }

  if ((Config & WUP_DART_CONFIG_LOCK) != 0) {
    return WupVerdictLockedTranslating;
  }

  return WupVerdictCanSetBypass;
}

/* A switch, not a pointer table: the bench's EL1 reader is a flat position-independent image with no relocations. */
static const char *
WupModeName (
  unsigned  PrtCapDir
  )
{
  switch (PrtCapDir & 3) {
    case 1:  return "host";
    case 2:  return "device";
    case 3:  return "otg";
    default: return "none";
  }
}

const char *
WupVerdictName (
  WUP_VERDICT  V
  )
{
  switch (V) {
    case WupVerdictAlreadyBypass:      return "already-bypass";
    case WupVerdictCanSetBypass:       return "can-set-bypass";
    case WupVerdictLockedTranslating:  return "locked-translating";
    case WupVerdictNoBypassSupport:    return "no-bypass-support";
    case WupVerdictErrorPending:       return "error-pending";
    default:                           return "not-read";
  }
}

void
WupProbe (
  WUP_RESULT  *Result,
  WUP_READ32  Read32,
  void        *Ctx
  )
{
  unsigned  I;
  WUP_U32   Id;

  Result->Combined = WupVerdictNotRead;
  for (I = 0; I < 2; I++) {
    WUP_DART  *D = &Result->Dart[I];

    D->Sid     = I;
    D->Verdict = WupVerdictNotRead;
    D->Params1 = D->Params2 = D->Error = D->ErrorAddrLo = D->ErrorAddrHi = D->Config = D->StreamsEnable = D->Tcr = 0;
    if (!D->Present) {
      continue;
    }

    D->Params1       = Read32 (Ctx, D->Base + WUP_DART_PARAMS1);
    D->Params2       = Read32 (Ctx, D->Base + WUP_DART_PARAMS2);
    D->Error         = Read32 (Ctx, D->Base + WUP_DART_ERROR);
    D->ErrorAddrLo   = Read32 (Ctx, D->Base + WUP_DART_ERROR_ADDR_LO);
    D->ErrorAddrHi   = Read32 (Ctx, D->Base + WUP_DART_ERROR_ADDR_HI);
    D->Config        = Read32 (Ctx, D->Base + WUP_DART_CONFIG);
    D->StreamsEnable = Read32 (Ctx, D->Base + WUP_DART_STREAMS_ENABLE);
    D->Tcr           = Read32 (Ctx, D->Base + WUP_DART_TCR (D->Sid));
    D->Verdict       = WupDecide (D->Params2, D->Config, D->Error, D->Tcr);
    if (Result->Combined == WupVerdictNotRead || D->Verdict > Result->Combined) {
      Result->Combined = D->Verdict;
    }
  }

  Result->Dwc3.Gctl = Result->Dwc3.Gsnpsid = Result->Dwc3.Ghwparams0 = 0;
  Result->Dwc3.PrtCapDir = 0;
  Result->Dwc3.Core      = "unknown";
  if (Result->Dwc3.Present) {
    Result->Dwc3.Gctl       = Read32 (Ctx, Result->Dwc3.Base + WUP_DWC3_GCTL);
    Result->Dwc3.Gsnpsid    = Read32 (Ctx, Result->Dwc3.Base + WUP_DWC3_GSNPSID);
    Result->Dwc3.Ghwparams0 = Read32 (Ctx, Result->Dwc3.Base + WUP_DWC3_GHWPARAMS0);
    Result->Dwc3.PrtCapDir  = (Result->Dwc3.Gctl >> 12) & 3;
    Id = Result->Dwc3.Gsnpsid >> 16;
    if (Id == 0x5533) {
      Result->Dwc3.Core = "dwc3";
    } else if (Id == 0x3331) {
      Result->Dwc3.Core = "dwc31";
    }
  }
}

/* ---- formatting: no snprintf, lines built by hand and cut at the line size ------------------------------------------ */

typedef struct {
  char      *S;
  unsigned  N;
  unsigned  Cap;     /* bytes available including the NUL */
} WUP_LINE;

static void
LineInit (
  WUP_LINE  *L,
  char      *S,
  unsigned  Cap
  )
{
  L->S   = S;
  L->N   = 0;
  L->Cap = Cap;
  S[0]   = 0;
}

static void
LineStr (
  WUP_LINE    *L,
  const char  *T
  )
{
  while (*T != 0 && L->N + 1 < L->Cap) {
    L->S[L->N++] = *T++;
  }

  L->S[L->N] = 0;
}

static void
LineHex8 (
  WUP_LINE  *L,
  WUP_U32   V
  )
{
  static const char  Digits[] = "0123456789abcdef";
  int                I;

  for (I = 28; I >= 0 && L->N + 1 < L->Cap; I -= 4) {
    L->S[L->N++] = Digits[(V >> I) & 0xf];
  }

  L->S[L->N] = 0;
}

static void
LineDec (
  WUP_LINE  *L,
  unsigned  V
  )
{
  char      T[12];
  unsigned  N = 0;

  do {
    T[N++] = (char)('0' + V % 10);
    V     /= 10;
  } while (V != 0 && N < sizeof (T));

  while (N != 0 && L->N + 1 < L->Cap) {
    L->S[L->N++] = T[--N];
  }

  L->S[L->N] = 0;
}

unsigned
WupFormat (
  const WUP_RESULT  *R,
  char              *Lines,
  unsigned          LineSize,
  unsigned          MaxLines
  )
{
  unsigned  Count = 0;
  unsigned  I;
  WUP_LINE  L;
  char      *Out;

#define NEXT_LINE()  do { if (Count >= MaxLines) return Count; Out = Lines + (Count * LineSize); LineInit (&L, Out, LineSize); Count++; } while (0)

  NEXT_LINE ();
  LineStr (&L, "USB: probe ctl=");
  LineDec (&L, R->Ctl);
  LineStr (&L, " powered=");
  LineDec (&L, R->Powered);
  LineStr (&L, " read-only");

  for (I = 0; I < 2; I++) {
    const WUP_DART  *D = &R->Dart[I];

    NEXT_LINE ();
    LineStr (&L, "USB: dart");
    LineDec (&L, I);
    if (!D->Present) {
      LineStr (&L, " FAIL not-mapped (block not powered)");
      continue;
    }

    LineStr (&L, " verdict ");
    LineStr (&L, WupVerdictName (D->Verdict));
    LineStr (&L, " cfg=");
    LineHex8 (&L, D->Config);
    LineStr (&L, " tcr");
    LineDec (&L, D->Sid);
    LineStr (&L, "=");
    LineHex8 (&L, D->Tcr);
    LineStr (&L, " p2=");
    LineHex8 (&L, D->Params2);

    NEXT_LINE ();
    LineStr (&L, "USB: dart");
    LineDec (&L, I);
    LineStr (&L, " regs p1=");
    LineHex8 (&L, D->Params1);
    LineStr (&L, " se=");
    LineHex8 (&L, D->StreamsEnable);
    LineStr (&L, " err=");
    LineHex8 (&L, D->Error);
    if ((D->Error & WUP_DART_ERROR_FLAG) != 0) {
      NEXT_LINE ();
      LineStr (&L, "USB: dart");
      LineDec (&L, I);
      LineStr (&L, " ERROR code=");
      LineHex8 (&L, D->Error & 0xfff);
      LineStr (&L, " sid=");
      LineDec (&L, (D->Error >> 24) & 0xf);
      LineStr (&L, " addr=");
      LineHex8 (&L, D->ErrorAddrHi);
      LineStr (&L, ":");
      LineHex8 (&L, D->ErrorAddrLo);
    }
  }

  NEXT_LINE ();
  LineStr (&L, "USB: dart verdict ");
  LineStr (&L, WupVerdictName (R->Combined));
  LineStr (&L, " (worst of the DARTs read)");

  NEXT_LINE ();
  LineStr (&L, "USB: dwc3");
  if (!R->Dwc3.Present) {
    LineStr (&L, " FAIL not-mapped (block not powered)");
  } else if (R->Dwc3.Core[0] == 'u') {
    LineStr (&L, " FAIL unsupported id=");
    LineHex8 (&L, R->Dwc3.Gsnpsid);
    LineStr (&L, " gctl=");
    LineHex8 (&L, R->Dwc3.Gctl);
  } else {
    LineStr (&L, " id=");
    LineHex8 (&L, R->Dwc3.Gsnpsid);
    LineStr (&L, " core=");
    LineStr (&L, R->Dwc3.Core);
    LineStr (&L, " gctl=");
    LineHex8 (&L, R->Dwc3.Gctl);
    LineStr (&L, " mode=");
    LineStr (&L, WupModeName (R->Dwc3.PrtCapDir));
    LineStr (&L, " hwp0=");
    LineHex8 (&L, R->Dwc3.Ghwparams0);
  }

#undef NEXT_LINE
  return Count;
}
