/** @file
  Host tests of WatariXhciRingCore: TRB encoding, ERST entry, event ring summary. SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <stdio.h>
#include <string.h>
#include "WatariXhciRingCore.h"

static int  mChecks, mFails;
#define CHECK(C)  do { mChecks++; if (!(C)) { mFails++; printf ("FAIL %s:%d %s\n", __FILE__, __LINE__, #C); } } while (0)

int
main (void)
{
  WXR_TRB         T, Ring[32];
  WXR_ERST_ENTRY  E = { 0x12345040, 0x8, 256, 0 };
  WXR_SUMMARY     Sum;
  WXR_U64         Base;
  WXR_U32         N;

  CHECK (sizeof (WXR_TRB) == 16 && sizeof (WXR_ERST_ENTRY) == 16);
  WxrTrbMake (&T, 0x812345670ULL, WXR_CC_SUCCESS, WXR_TRB_TRANSFER_EVENT, 1);
  CHECK (T.ParamLo == 0x12345670 && T.ParamHi == 0x8 && T.Status == 0x01000000 && T.Control == ((32u << 10) | 1));
  CHECK (WxrTrbType (&T) == 32 && WxrCompletionCode (&T) == 1 && WxrTrbParameter (&T) == 0x812345670ULL);

  CHECK (WxrErstSegment (&E, &Base, &N) && Base == 0x812345040ULL && N == 256);
  E.Size = 8;    CHECK (!WxrErstSegment (&E, &Base, &N));
  E.Size = 5000; CHECK (!WxrErstSegment (&E, &Base, &N));
  E.Size = 16; E.BaseLo = 0; E.BaseHi = 0; CHECK (!WxrErstSegment (&E, &Base, &N));

  memset (Ring, 0, sizeof Ring);
  memset (&Sum, 0, sizeof Sum);
  WxrTrbMake (&Ring[0], 0x01000000, WXR_CC_SUCCESS, WXR_TRB_PORT_STATUS_CHANGE, 1);
  WxrTrbMake (&Ring[1], 0x800001000ULL, WXR_CC_SUCCESS, WXR_TRB_COMMAND_COMPLETION, 1);
  WxrTrbMake (&Ring[2], 0x800002000ULL, WXR_CC_SHORT_PACKET, WXR_TRB_TRANSFER_EVENT, 1);
  WxrTrbMake (&Ring[3], 0x800003000ULL, 6 /* stall */, WXR_TRB_TRANSFER_EVENT, 1);
  WxrTrbMake (&Ring[4], 0x800000000ULL, 4, WXR_TRB_TRANSFER_EVENT, 1);
  WxrSummarise (Ring, 32, &Sum);
  CHECK (Sum.Events == 5 && Sum.PortChanges == 1 && Sum.Commands == 1 && Sum.Transfers == 3);
  CHECK (Sum.Errors == 2 && Sum.FirstError == 6 && Sum.HighestPointer == 0x800003000ULL);

  printf ("test_ring: %d checks, %d failed\n", mChecks, mFails);
  return mFails != 0;
}
