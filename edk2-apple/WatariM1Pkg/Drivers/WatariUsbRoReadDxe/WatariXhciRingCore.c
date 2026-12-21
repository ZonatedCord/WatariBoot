/** @file
  Watari Boot, watari-usb gate G3: event ring summary (see WatariXhciRingCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariXhciRingCore.h"

WXR_U32
WxrTrbType (
  const WXR_TRB  *Trb
  )
{
  return (Trb->Control >> 10) & 0x3f;
}

WXR_U32
WxrCompletionCode (
  const WXR_TRB  *Trb
  )
{
  return Trb->Status >> 24;
}

WXR_U64
WxrTrbParameter (
  const WXR_TRB  *Trb
  )
{
  return ((WXR_U64)Trb->ParamHi << 32) | Trb->ParamLo;
}

void
WxrTrbMake (
  WXR_TRB  *Trb,
  WXR_U64  Parameter,
  WXR_U32  CompletionCode,
  WXR_U32  Type,
  WXR_U32  Cycle
  )
{
  Trb->ParamLo = (WXR_U32)Parameter;
  Trb->ParamHi = (WXR_U32)(Parameter >> 32);
  Trb->Status  = CompletionCode << 24;
  Trb->Control = ((Type & 0x3f) << 10) | (Cycle & 1);
}

int
WxrErstSegment (
  const WXR_ERST_ENTRY  *Entry,
  WXR_U64               *Base,
  WXR_U32               *Count
  )
{
  WXR_U64  B;
  WXR_U32  N;

  B = (((WXR_U64)Entry->BaseHi << 32) | Entry->BaseLo) & ~(WXR_U64)0x3f;
  N = Entry->Size & 0xffff;
  if ((B == 0) || (N < 16) || (N > WXR_MAX_SEGMENT)) {
    return 0;
  }

  *Base  = B;
  *Count = N;
  return 1;
}

void
WxrSummarise (
  const WXR_TRB  *Segment,
  WXR_U32        Count,
  WXR_SUMMARY    *Sum
  )
{
  WXR_U32  I;
  WXR_U32  Type;
  WXR_U32  Code;

  for (I = 0; I < Count; I++) {
    Type = WxrTrbType (&Segment[I]);
    if (Type == 0) {
      continue;
    }

    Sum->Events++;
    if (Type == WXR_TRB_PORT_STATUS_CHANGE) {
      Sum->PortChanges++;
      continue;
    }

    if ((Type != WXR_TRB_TRANSFER_EVENT) && (Type != WXR_TRB_COMMAND_COMPLETION)) {
      continue;
    }

    if (Type == WXR_TRB_TRANSFER_EVENT) {
      Sum->Transfers++;
    } else {
      Sum->Commands++;
    }

    Code = WxrCompletionCode (&Segment[I]);
    if ((Code != WXR_CC_SUCCESS) && (Code != WXR_CC_SHORT_PACKET)) {
      Sum->Errors++;
      if (Sum->FirstError == 0) {
        Sum->FirstError = Code;
      }
    }

    if (WxrTrbParameter (&Segment[I]) > Sum->HighestPointer) {
      Sum->HighestPointer = WxrTrbParameter (&Segment[I]);
    }
  }
}
