/** @file
  Host tests of WatariDartCore: the verdict table and the write set, on a fake pair of DARTs with a write log.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <stdio.h>
#include <string.h>
#include "WatariDartCore.h"

static int  mChecks, mFails;
#define CHECK(C)  do { mChecks++; if (!(C)) { mFails++; printf ("FAIL %s:%d %s\n", __FILE__, __LINE__, #C); } } while (0)

#define B0  0x382f00000ULL
#define B1  0x382f80000ULL
static const WDA_U64  BASES[2] = { B0, B1 };

typedef struct {
  WDA_U32  Regs[2][0x400 / 4];
  WDA_U64  LogAddr[32];
  WDA_U32  LogVal[32];
  unsigned NLog, Delays;
  int      Stuck;          /* a TCR write is ignored */
  int      Busy;           /* BUSY never clears */
} FAKE;

static unsigned
Inst (WDA_U64 A)
{
  return A >= B1 ? 1 : 0;
}

static WDA_U32
Rd (void *C, WDA_U64 A)
{
  FAKE     *F = C;
  unsigned I = Inst (A), O = (unsigned)(A - BASES[I]);

  if ((O == WDA_STREAM_COMMAND) && F->Busy) {
    return WDA_CMD_BUSY;
  }

  return F->Regs[I][O / 4];
}

static void
Wr (void *C, WDA_U64 A, WDA_U32 V)
{
  FAKE     *F = C;
  unsigned I = Inst (A), O = (unsigned)(A - BASES[I]);

  F->LogAddr[F->NLog]  = A;
  F->LogVal[F->NLog++] = V;
  if ((O >= 0x100) && F->Stuck) {
    return;
  }

  F->Regs[I][O / 4] = (O == WDA_STREAM_COMMAND) ? 0 : V;
}

static void
Delay (void *C, unsigned Us)
{
  ((FAKE *)C)->Delays += Us;
}

/* The M1 as G1 read it: unlocked, bypass supported, stream 0 on DART 0 and stream 1 on DART 1, translating. */
static void
Reset (FAKE *F)
{
  unsigned I;

  memset (F, 0, sizeof *F);
  for (I = 0; I < 2; I++) {
    F->Regs[I][WDA_PARAMS2 / 4]        = 1;
    F->Regs[I][WDA_STREAMS_ENABLE / 4] = 1u << I;
    F->Regs[I][WDA_TCR (I) / 4]        = WDA_TCR_TRANSLATE;
  }
}

int
main (void)
{
  FAKE          F;
  WDA_IO        Io = { Rd, Wr, Delay, &F };
  WDA_SNAPSHOT  S[2];
  unsigned      Mask, I;

  /* the truth table of the decision: (locked, bypass support, error, already bypass) */
  for (Mask = 0; Mask < 16; Mask++) {
    int          Locked = Mask & 1, Support = (Mask >> 1) & 1, Error = (Mask >> 2) & 1, Already = (Mask >> 3) & 1;
    WDA_VERDICT  Want;

    memset (S, 0, sizeof S);
    for (I = 0; I < 2; I++) {
      S[I].StreamsEnable = 1u << I;
      S[I].Params2       = (WDA_U32)Support;
      S[I].Config        = Locked ? WDA_CONFIG_LOCK : 0;
      S[I].Error         = Error ? WDA_ERROR_FLAG : 0;
      S[I].Tcr[I]        = Already ? WDA_TCR_BYPASS : WDA_TCR_TRANSLATE;
    }

    Want = (Locked && !Already) ? WdaLockedTranslating : Error ? WdaErrorPending : !Support ? WdaNoBypassSupport :
           Already ? WdaAlreadyBypass : WdaCanSetBypass;
    CHECK (WdaDecide (S) == Want);
  }

  /* bypass bits next to the translate bit are not "already bypass" */
  Reset (&F);
  for (I = 0; I < 2; I++) {
    F.Regs[I][WDA_TCR (I) / 4] = WDA_TCR_BYPASS | WDA_TCR_TRANSLATE;
    WdaProbe (&Io, BASES[I], &S[I]);
  }

  CHECK (WdaDecide (S) == WdaCanSetBypass);
  CHECK (F.NLog == 0);                                       /* probing writes nothing */

  /* one instance locked, one not: the worse verdict, no write */
  Reset (&F);
  F.Regs[1][WDA_CONFIG / 4] = WDA_CONFIG_LOCK;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_E_VERDICT && F.NLog == 0);
  /* error flag only on the second instance */
  Reset (&F);
  F.Regs[1][WDA_ERROR / 4] = WDA_ERROR_FLAG;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_E_VERDICT && F.NLog == 0);
  /* no enabled stream on one instance */
  Reset (&F);
  F.Regs[1][WDA_STREAMS_ENABLE / 4] = 1u << 5;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_E_VERDICT && F.NLog == 0);
  /* mode below dma: empty write log */
  Reset (&F);
  CHECK (WdaApplyBypass (&Io, BASES, 0) == WDA_E_MODE && F.NLog == 0);

  /* the write set: TCR of the enabled stream of each instance, then select + invalidate; nothing else */
  Reset (&F);
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_OK);
  CHECK (F.NLog == 6);
  CHECK (F.LogAddr[0] == B0 + WDA_TCR (0) && F.LogVal[0] == WDA_TCR_BYPASS);
  CHECK (F.LogAddr[1] == B0 + WDA_STREAM_SELECT && F.LogVal[1] == 1u);
  CHECK (F.LogAddr[2] == B0 + WDA_STREAM_COMMAND && F.LogVal[2] == WDA_CMD_INVALIDATE);
  CHECK (F.LogAddr[3] == B1 + WDA_TCR (1) && F.LogVal[3] == WDA_TCR_BYPASS);
  CHECK (F.LogAddr[4] == B1 + WDA_STREAM_SELECT && F.LogVal[4] == 2u);
  CHECK (F.LogAddr[5] == B1 + WDA_STREAM_COMMAND);
  CHECK (F.Regs[0][WDA_TCR (1) / 4] == 0 && F.Regs[1][WDA_TCR (0) / 4] == 0);
  /* again: already bypass, no write */
  F.NLog = 0;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_OK && F.NLog == 0);

  Reset (&F);
  F.Stuck = 1;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_E_READBACK && F.NLog == 1);
  Reset (&F);
  F.Busy = 1;
  CHECK (WdaApplyBypass (&Io, BASES, 1) == WDA_E_TIMEOUT && F.Delays == WDA_BUSY_POLLS * 1000);

  printf ("test_dart: %d checks, %d failed\n", mChecks, mFails);
  return mFails != 0;
}
