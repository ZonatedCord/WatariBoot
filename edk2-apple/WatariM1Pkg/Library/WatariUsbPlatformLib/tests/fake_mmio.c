/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "fake_mmio.h"

static struct { uintptr_t Addr; uint32_t Val; int Used; } Cells[FAKE_CELLS];
static FAKE_WRITE  Log[FAKE_LOG_SIZE];
static unsigned    NWrites, NReads, NUnmapped;
static uint64_t    DelayTotal;
static int         Full;

static int Find (uintptr_t A)
{
  for (unsigned I = 0; I < FAKE_CELLS; I++) {
    if (Cells[I].Used && Cells[I].Addr == A) {
      return (int)I;
    }
  }

  return -1;
}

static void Store (uintptr_t A, uint32_t V)
{
  int  I = Find (A);

  if (I < 0) {
    for (unsigned K = 0; K < FAKE_CELLS; K++) {
      if (!Cells[K].Used) {
        I = (int)K;
        break;
      }
    }
  }

  if (I < 0) {
    Full = 1;
    return;
  }

  Cells[I].Used = 1;
  Cells[I].Addr = A;
  Cells[I].Val  = V;
}

static uint32_t Rd (uintptr_t A)
{
  int  I = Find (A);

  NReads++;
  if (I < 0) {
    NUnmapped++;
    return 0;
  }

  return Cells[I].Val;
}

static void Wr (uintptr_t A, uint32_t V)
{
  if (NWrites < FAKE_LOG_SIZE) {
    Log[NWrites].Addr = A;
    Log[NWrites].Val  = V;
  }

  NWrites++;
  Store (A, V);
}

static void Dl (uintptr_t Us)
{
  DelayTotal += Us;
}

const WATARI_MMIO_OPS  FakeOps = { Rd, Wr, Dl };

void FakeReset (void)
{
  for (unsigned I = 0; I < FAKE_CELLS; I++) {
    Cells[I].Used = 0;
  }

  NWrites = NReads = NUnmapped = 0;
  DelayTotal = 0;
  Full = 0;
}

void FakeSet (uintptr_t Addr, uint32_t Val) { Store (Addr, Val); }
unsigned FakeWriteCount (void) { return NWrites; }
int FakeLogOverflow (void) { return NWrites > FAKE_LOG_SIZE; }
const FAKE_WRITE *FakeLogAt (unsigned I) { return (I < NWrites && I < FAKE_LOG_SIZE) ? &Log[I] : 0; }
unsigned FakeReadCount (void) { return NReads; }
unsigned FakeUnmappedReads (void) { return NUnmapped; }
uint64_t FakeDelayTotalUs (void) { return DelayTotal; }
int FakeCellsFull (void) { return Full; }
