/** @file
  Watari Boot, watari-usb gate G3: the DART step (see WatariDartCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariDartCore.h"

static WDA_U32
Rd (
  const WDA_IO  *Io,
  WDA_U64       Base,
  unsigned      Off
  )
{
  return Io->Read32 (Io->Ctx, Base + Off);
}

void
WdaProbe (
  const WDA_IO  *Io,
  WDA_U64       Base,
  WDA_SNAPSHOT  *Snap
  )
{
  unsigned  Sid;

  Snap->Params1       = Rd (Io, Base, WDA_PARAMS1);
  Snap->Params2       = Rd (Io, Base, WDA_PARAMS2);
  Snap->Config        = Rd (Io, Base, WDA_CONFIG);
  Snap->StreamsEnable = Rd (Io, Base, WDA_STREAMS_ENABLE);
  Snap->Error         = Rd (Io, Base, WDA_ERROR);
  Snap->ErrorAddrLo   = Rd (Io, Base, WDA_ERROR_ADDR_LO);
  Snap->ErrorAddrHi   = Rd (Io, Base, WDA_ERROR_ADDR_HI);
  for (Sid = 0; Sid < WDA_STREAMS; Sid++) {
    Snap->Tcr[Sid] = Rd (Io, Base, WDA_TCR (Sid));
  }
}

static int
TcrIsBypass (
  WDA_U32  Tcr
  )
{
  return ((Tcr & WDA_TCR_BYPASS) == WDA_TCR_BYPASS) && ((Tcr & WDA_TCR_TRANSLATE) == 0);
}

static int
AllEnabledBypass (
  const WDA_SNAPSHOT  *Snap
  )
{
  unsigned  Sid;
  int       Any;

  Any = 0;
  for (Sid = 0; Sid < WDA_STREAMS; Sid++) {
    if ((Snap->StreamsEnable & (1u << Sid)) != 0) {
      if (!TcrIsBypass (Snap->Tcr[Sid])) {
        return 0;
      }

      Any = 1;
    }
  }

  return Any;
}

WDA_VERDICT
WdaDecideOne (
  const WDA_SNAPSHOT  *Snap
  )
{
  if (((Snap->Config & WDA_CONFIG_LOCK) != 0) && !AllEnabledBypass (Snap)) {
    return WdaLockedTranslating;
  }

  if ((Snap->Error & WDA_ERROR_FLAG) != 0) {
    return WdaErrorPending;
  }

  if ((Snap->Params2 & WDA_PARAMS2_BYPASS) == 0) {
    return WdaNoBypassSupport;
  }

  if ((Snap->StreamsEnable & ((1u << WDA_STREAMS) - 1)) == 0) {
    return WdaNoEnabledStream;
  }

  return AllEnabledBypass (Snap) ? WdaAlreadyBypass : WdaCanSetBypass;
}

WDA_VERDICT
WdaDecide (
  const WDA_SNAPSHOT  Snap[WDA_INSTANCES]
  )
{
  WDA_VERDICT  A;
  WDA_VERDICT  B;

  A = WdaDecideOne (&Snap[0]);
  B = WdaDecideOne (&Snap[1]);
  return A > B ? A : B;
}

const char *
WdaVerdictName (
  WDA_VERDICT  Verdict
  )
{
  switch (Verdict) {
    case WdaAlreadyBypass:     return "already-bypass";
    case WdaCanSetBypass:      return "can-set-bypass";
    case WdaNoEnabledStream:   return "no-enabled-stream";
    case WdaNoBypassSupport:   return "no-bypass-support";
    case WdaErrorPending:      return "error-pending";
    case WdaLockedTranslating: return "locked-translating";
    default:                   return "?";
  }
}

int
WdaApplyBypass (
  const WDA_IO   *Io,
  const WDA_U64  Base[WDA_INSTANCES],
  int            DmaMode
  )
{
  WDA_SNAPSHOT  Snap[WDA_INSTANCES];
  WDA_VERDICT   Verdict;
  unsigned      I;
  unsigned      Sid;
  unsigned      Poll;
  WDA_U32       Mask;

  if (!DmaMode) {
    return WDA_E_MODE;
  }

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (Io, Base[I], &Snap[I]);
  }

  Verdict = WdaDecide (Snap);
  if (Verdict == WdaAlreadyBypass) {
    return WDA_OK;
  }

  if (Verdict != WdaCanSetBypass) {
    return WDA_E_VERDICT;
  }

  for (I = 0; I < WDA_INSTANCES; I++) {
    Mask = 0;
    for (Sid = 0; Sid < WDA_STREAMS; Sid++) {
      if (((Snap[I].StreamsEnable & (1u << Sid)) == 0) || TcrIsBypass (Snap[I].Tcr[Sid])) {
        continue;
      }

      Io->Write32 (Io->Ctx, Base[I] + WDA_TCR (Sid), WDA_TCR_BYPASS);
      if (Rd (Io, Base[I], WDA_TCR (Sid)) != WDA_TCR_BYPASS) {
        return WDA_E_READBACK;
      }

      Mask |= 1u << Sid;
    }

    if (Mask == 0) {
      continue;
    }

    Io->Write32 (Io->Ctx, Base[I] + WDA_STREAM_SELECT, Mask);
    Io->Write32 (Io->Ctx, Base[I] + WDA_STREAM_COMMAND, WDA_CMD_INVALIDATE);
    for (Poll = 0; (Rd (Io, Base[I], WDA_STREAM_COMMAND) & WDA_CMD_BUSY) != 0; Poll++) {
      if (Poll >= WDA_BUSY_POLLS) {
        return WDA_E_TIMEOUT;
      }

      Io->Delay (Io->Ctx, 1000);
    }
  }

  return WDA_OK;
}
