/** @file
  Watari Boot, watari-usb U-38: see WatariUsbWriteTestCore.h. No libc, no EDK2 library. Written from UEFI 2.10 chapter 5
  (GPT) and G5-ARCHITECTURE 4.1/4.2; no copied code.

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariUsbWriteTestCore.h"

/* 4F33E938-A457-40F9-B699-AC58587BF364 as stored on disk (mixed endian), G5-ARCHITECTURE 4.1 */
static const WUB_U8  mScratchType[16] = {
  0x38, 0xE9, 0x33, 0x4F, 0x57, 0xA4, 0xF9, 0x40, 0xB6, 0x99, 0xAC, 0x58, 0x58, 0x7B, 0xF3, 0x64
};
static const char    mScratchName[] = "WATARI-SCRATCH";

/* ---- small helpers ---- */

static WUB_U32
Le32 (
  const WUB_U8  *P
  )
{
  return (WUB_U32)P[0] | ((WUB_U32)P[1] << 8) | ((WUB_U32)P[2] << 16) | ((WUB_U32)P[3] << 24);
}

static WUB_U64
Le64 (
  const WUB_U8  *P
  )
{
  return (WUB_U64)Le32 (P) | ((WUB_U64)Le32 (P + 4) << 32);
}

typedef struct {
  char     Text[160];
  WUB_U32  Len;
} LINE;

static void
Add (
  LINE        *L,
  const char  *S
  )
{
  while (*S != 0 && L->Len < sizeof (L->Text) - 1) {
    L->Text[L->Len++] = *S++;
  }

  L->Text[L->Len] = 0;
}

static void
AddU (
  LINE     *L,
  WUB_U64  V
  )
{
  char     T[24];
  WUB_U32  N = sizeof (T) - 1;

  T[N] = 0;
  do {
    T[--N] = (char)('0' + (WUB_U32)(V % 10));
    V     /= 10;
  } while (V != 0);

  Add (L, &T[N]);
}

static void
AddHex (
  LINE          *L,
  const WUB_U8  *P,
  WUB_U32       Count
  )
{
  static const char  Digits[] = "0123456789abcdef";
  char               T[3];
  WUB_U32            I;

  for (I = 0; I < Count; I++) {
    T[0] = Digits[P[I] >> 4];
    T[1] = Digits[P[I] & 15];
    T[2] = 0;
    Add (L, T);
  }
}

static void
AddSeed (
  LINE     *L,
  WUB_U32  Seed
  )
{
  WUB_U8  B[4];

  B[0] = (WUB_U8)(Seed >> 24);
  B[1] = (WUB_U8)(Seed >> 16);
  B[2] = (WUB_U8)(Seed >> 8);
  B[3] = (WUB_U8)Seed;
  Add (L, "0x");
  AddHex (L, B, 4);
}

static void
Start (
  LINE        *L,
  const char  *S
  )
{
  L->Len     = 0;
  L->Text[0] = 0;
  Add (L, "USBWT: ");
  Add (L, S);
}

static void
Say (
  const WWT_IO  *Io,
  const char    *S
  )
{
  LINE  L;

  Start (&L, S);
  Io->Print (Io->Ctx, L.Text);
}

/* CRC-32 of Len bytes with the 4 bytes at Skip taken as zero (Skip >= Len: none). */
static WUB_U32
Crc32 (
  const WUB_U8  *P,
  WUB_U32       Len,
  WUB_U32       Skip
  )
{
  WUB_U32  C = 0xFFFFFFFFu;
  WUB_U32  I, K;

  for (I = 0; I < Len; I++) {
    C ^= (I - Skip < 4u) ? 0u : (WUB_U32)P[I];
    for (K = 0; K < 8; K++) {
      C = (C >> 1) ^ (0xEDB88320u & (0u - (C & 1u)));
    }
  }

  return ~C;
}

/* ---- the plan ---- */

int
WwtRangeAllows (
  const WWT_PLAN  *Plan,
  WUB_U64         Lba,
  WUB_U32         Count
  )
{
  WUB_U64  Off;

  if ((Count == 0) || (Count > WWT_CHUNK_SECTORS) || (Plan->Sectors == 0) || (Plan->Start < 2) || (Lba < Plan->Start)) {
    return 0;
  }

  Off = Lba - Plan->Start;
  if ((Off >= Plan->Sectors) || (Count > Plan->Sectors - Off)) {
    return 0;
  }

  if ((Plan->End < Plan->Start) || (Plan->Sectors - 1 > Plan->End - Plan->Start)) {
    return 0;
  }

  /* Lba <= End here; the last LBA of the disk is TotalLba - 1 */
  return (Plan->TotalLba >= 4) && (Plan->End <= Plan->TotalLba - 2);
}

static int
NameIsScratch (
  const WUB_U8  *Entry
  )
{
  const WUB_U8  *N = Entry + 56;
  WUB_U32       I;

  for (I = 0; I < 36; I++) {
    WUB_U8  Want = (I < sizeof (mScratchName) - 1) ? (WUB_U8)mScratchName[I] : 0;

    if ((N[2 * I] != Want) || (N[2 * I + 1] != 0)) {
      return 0;
    }

    if (Want == 0) {
      break;
    }
  }

  return 1;
}

static int
TypeIs (
  const WUB_U8  *Entry,
  const WUB_U8  *Type
  )
{
  WUB_U32  I;

  for (I = 0; I < 16; I++) {
    if (Entry[I] != ((Type == 0) ? 0 : Type[I])) {
      return 0;
    }
  }

  return 1;
}

WWT_RESULT
WwtMakePlan (
  const WWT_IO  *Io,
  WUB_U64       TotalLba,
  WUB_U32       BlockSize,
  WUB_U64       MaxSectors,
  WUB_U8        *Head,
  WUB_U8        *Entries,
  WWT_PLAN      *Plan
  )
{
  static const char  Sig[] = "EFI PART";
  WUB_U64            First, Last, EntLba, S, E, Count;
  WUB_U32            I, Found, TypeHits, NameHits;

  Plan->Start    = 0;
  Plan->End      = 0;
  Plan->Sectors  = 0;
  Plan->TotalLba = TotalLba;

  if ((BlockSize != WWT_SECTOR) || (TotalLba < 70) || (TotalLba > (1ULL << 54))) {
    return WwtRefusedGeometry;
  }

  if (Io->Read (Io->Ctx, 1, 1, Head) != 0) {
    return WwtRefusedRead;
  }

  for (I = 0; I < 8; I++) {
    if (Head[I] != (WUB_U8)Sig[I]) {
      return WwtRefusedGpt;
    }
  }

  First  = Le64 (Head + 40);
  Last   = Le64 (Head + 48);
  EntLba = Le64 (Head + 72);
  if ((Le32 (Head + 12) != 92) || (Crc32 (Head, 92, 16) != Le32 (Head + 16)) || (Le64 (Head + 24) != 1) ||
      (Le32 (Head + 80) != 128) || (Le32 (Head + 84) != 128) || (EntLba != 2) ||
      (First < 34) || (Last < First) || (Last > TotalLba - 34))
  {
    return WwtRefusedGpt;
  }

  if (Io->Read (Io->Ctx, EntLba, WWT_ENTRY_BYTES / WWT_SECTOR, Entries) != 0) {
    return WwtRefusedRead;
  }

  if (Crc32 (Entries, WWT_ENTRY_BYTES, WWT_ENTRY_BYTES) != Le32 (Head + 88)) {
    return WwtRefusedGpt;
  }

  TypeHits = 0;
  NameHits = 0;
  Found    = 0;
  for (I = 0; I < 128; I++) {
    const WUB_U8  *Ent = Entries + I * 128;

    if (TypeIs (Ent, 0)) {
      continue;
    }

    if (NameIsScratch (Ent)) {
      NameHits++;
    }

    if (TypeIs (Ent, mScratchType)) {
      TypeHits++;
      Found = I;
    }
  }

  if ((TypeHits == 0) && (NameHits == 0)) {
    return WwtRefusedNoScratch;
  }

  if ((TypeHits > 1) || (NameHits > 1)) {
    return WwtRefusedTwoScratch;
  }

  /* exactly one of each, and they must be the same entry */
  if ((TypeHits != 1) || (NameHits != 1) || !NameIsScratch (Entries + Found * 128)) {
    return WwtRefusedNoScratch;
  }

  S = Le64 (Entries + Found * 128 + 32);
  E = Le64 (Entries + Found * 128 + 40);
  if ((S < First) || (E > Last) || (E < S)) {
    return WwtRefusedRange;
  }

  /* no other used entry may share a sector with it */
  for (I = 0; I < 128; I++) {
    const WUB_U8  *Ent = Entries + I * 128;

    if ((I != Found) && !TypeIs (Ent, 0) && (Le64 (Ent + 32) <= E) && (Le64 (Ent + 40) >= S)) {
      return WwtRefusedRange;
    }
  }

  Count = E - S + 1;
  if (Count > MaxSectors) {
    Count = MaxSectors;
  }

  Count &= ~(WUB_U64)1;   /* two equal halves */
  if (Count == 0) {
    return WwtRefusedRange;
  }

  Plan->Start   = S;
  Plan->End     = E;
  Plan->Sectors = Count;
  return WwtPass;
}

/* ---- the test ---- */

void
WwtPattern (
  WUB_U32  Seed,
  WUB_U64  RelSector,
  WUB_U32  Count,
  WUB_U8   *Buf
  )
{
  WUB_U64     Block = RelSector * (WWT_SECTOR / 32);
  WUB_U64     Blocks = (WUB_U64)Count * (WWT_SECTOR / 32);
  WUB_U64     N;
  WUB_U8      In[12];
  WUB_SHA256  Sha;
  WUB_U32     I;

  In[0] = (WUB_U8)(Seed >> 24);
  In[1] = (WUB_U8)(Seed >> 16);
  In[2] = (WUB_U8)(Seed >> 8);
  In[3] = (WUB_U8)Seed;
  for (N = 0; N < Blocks; N++) {
    for (I = 0; I < 8; I++) {
      In[4 + I] = (WUB_U8)((Block + N) >> (8 * I));
    }

    WubSha256Init (&Sha);
    WubSha256Update (&Sha, In, sizeof (In));
    WubSha256Final (&Sha, Buf + N * 32);
  }
}

static WUB_U64
Differences (
  const WUB_U8  *Got,
  const WUB_U8  *Want,
  WUB_U32       Len,
  WUB_U64       *Aa
  )
{
  WUB_U64  N = 0;
  WUB_U32  I;

  for (I = 0; I < Len; I++) {
    if (Got[I] != Want[I]) {
      N++;
      if ((Aa != 0) && (Got[I] == 0xAA)) {
        (*Aa)++;
      }
    }
  }

  return N;
}

static void
Progress (
  const WWT_IO  *Io,
  const char    *What,
  WUB_U64       Done,
  WUB_U64       Total,
  WUB_U64       *Next
  )
{
  LINE  L;

  if ((Done < *Next) && (Done != Total)) {
    return;
  }

  *Next = Done + (Total / 8 + 1);
  Start (&L, What);
  Add (&L, " ");
  AddU (&L, Done);
  Add (&L, "/");
  AddU (&L, Total);
  Add (&L, " sectors");
  Io->Print (Io->Ctx, L.Text);
}

WUB_U32
WwtMixSeed (
  WUB_U64       Counter,
  const WUB_U8  DiskGuid[16]
  )
{
  WUB_SHA256  Sha;
  WUB_U8      In[24];
  WUB_U8      Out[32];
  WUB_U32     I;

  for (I = 0; I < 8; I++) {
    In[I] = (WUB_U8)(Counter >> (8 * I));
  }

  for (I = 0; I < 16; I++) {
    In[8 + I] = DiskGuid[I];
  }

  WubSha256Init (&Sha);
  WubSha256Update (&Sha, In, sizeof (In));
  WubSha256Final (&Sha, Out);
  return ((WUB_U32)Out[0] << 24) | ((WUB_U32)Out[1] << 16) | ((WUB_U32)Out[2] << 8) | (WUB_U32)Out[3];
}

WWT_RESULT
WwtWriteChunk (
  const WWT_IO    *Io,
  const WWT_PLAN  *Plan,
  WUB_U64         Lba,
  WUB_U32         Count,
  const void      *Buf
  )
{
  if (!WwtRangeAllows (Plan, Lba, Count)) {
    return WwtStopRange;
  }

  return (Io->Write (Io->Ctx, Lba, Count, Buf) != 0) ? WwtStopWrite : WwtPass;
}

/* Read the region once before writing: no sector may already hold this run's pattern. */
static WWT_RESULT
Precheck (
  const WWT_IO    *Io,
  const WWT_PLAN  *Plan,
  WUB_U32         Seed,
  WUB_U8          *Chunk,
  WUB_U8          *Expect
  )
{
  WUB_U64  Off, Next = 0;
  WUB_U32  Count, S;

  for (Off = 0; Off < Plan->Sectors; Off += Count) {
    Count = (Plan->Sectors - Off > WWT_CHUNK_SECTORS) ? WWT_CHUNK_SECTORS : (WUB_U32)(Plan->Sectors - Off);
    if (Io->Read (Io->Ctx, Plan->Start + Off, Count, Chunk) != 0) {
      return WwtRefusedRead;
    }

    Io->Invalidate (Io->Ctx, Chunk, Count * WWT_SECTOR);
    WwtPattern (Seed, Off, Count, Expect);
    for (S = 0; S < Count; S++) {
      if (Differences (Chunk + S * WWT_SECTOR, Expect + S * WWT_SECTOR, WWT_SECTOR, 0) == 0) {
        return WwtRefusedAlready;
      }
    }

    Progress (Io, "precheck", Off + Count, Plan->Sectors, &Next);
  }

  return WwtPass;
}

WWT_RESULT
WwtRun (
  const WWT_IO  *Io,
  WUB_U64       TotalLba,
  WUB_U32       BlockSize,
  WUB_U64       MaxSectors,
  WUB_U32       Seed,
  WUB_U8        *Chunk,
  WUB_U8        *Expect,
  WUB_U8        *Entries,
  WWT_REPORT    *Report
  )
{
  WWT_RESULT  R;
  WWT_PLAN    Again;
  WUB_SHA256  Want, Got;
  LINE        L;
  WUB_U64     Off, Next, Half, Lba;
  WUB_U32     Count, Bytes, I;

  Report->Written            = 0;
  Report->StaleCached        = 0;
  Report->StaleAa            = 0;
  Report->BadAfterInvalidate = 0;
  for (I = 0; I < 32; I++) {
    Report->ExpectedSha[I] = 0;
    Report->ReadSha[I]     = 0;
  }

  /* Expect serves as the header buffer while planning */
  R = WwtMakePlan (Io, TotalLba, BlockSize, MaxSectors, Expect, Entries, &Report->Plan);
  if ((R == WwtPass) && !Io->StillApproved (Io->Ctx)) {
    R = WwtRefusedApproval;
  }

  if (R == WwtPass) {
    R = Precheck (Io, &Report->Plan, Seed, Chunk, Expect);
  }

  if (R == WwtPass) {
    /* the table again, just before the first write */
    R = WwtMakePlan (Io, TotalLba, BlockSize, MaxSectors, Expect, Entries, &Again);
    if ((R != WwtPass) || (Again.Start != Report->Plan.Start) || (Again.End != Report->Plan.End) ||
        (Again.Sectors != Report->Plan.Sectors))
    {
      R = WwtRefusedChanged;
    }
  }

  if (R != WwtPass) {
    Start (&L, "REFUSED (");
    Add (&L, WwtResultName (R));
    Add (&L, "): nothing written");
    Io->Print (Io->Ctx, L.Text);
    return R;
  }

  Half = Report->Plan.Sectors / 2;
  Start (&L, "scratch lba ");
  AddU (&L, Report->Plan.Start);
  Add (&L, "..");
  AddU (&L, Report->Plan.End);
  Add (&L, ", writing ");
  AddU (&L, Report->Plan.Sectors * WWT_SECTOR);
  Add (&L, " bytes (");
  AddU (&L, Report->Plan.Sectors);
  Add (&L, " sectors) seed ");
  AddSeed (&L, Seed);
  Io->Print (Io->Ctx, L.Text);
  Start (&L, "variant clean (written back) sectors 0..");
  AddU (&L, Half - 1);
  Add (&L, ", variant dirty (no cache maintenance) sectors ");
  AddU (&L, Half);
  Add (&L, "..");
  AddU (&L, Report->Plan.Sectors - 1);
  Io->Print (Io->Ctx, L.Text);

  WubSha256Init (&Want);
  Next = 0;
  for (Off = 0; Off < Report->Plan.Sectors; Off += Count) {
    WUB_U64  Limit = (Off < Half) ? Half : Report->Plan.Sectors;   /* no chunk crosses the variant boundary */

    Count = (Limit - Off > WWT_CHUNK_SECTORS) ? WWT_CHUNK_SECTORS : (WUB_U32)(Limit - Off);
    Bytes = Count * WWT_SECTOR;
    Lba   = Report->Plan.Start + Off;

    /* approval first (it reads the guard's state), then the fill, so nothing runs between a "dirty" fill and its write */
    if (!Io->StillApproved (Io->Ctx)) {
      R = (Report->Written == 0) ? WwtRefusedApproval : WwtStopApproval;
      break;
    }

    /* the expected hash is taken before the fill of Chunk, so the "dirty" lines are not disturbed after it */
    WwtPattern (Seed, Off, Count, Expect);
    WubSha256Update (&Want, Expect, Bytes);
    for (I = 0; I < Bytes; I++) {
      Chunk[I] = Expect[I];
    }

    if (Off < Half) {
      Io->WriteBack (Io->Ctx, Chunk, Bytes);
    }

    Io->Fence (Io->Ctx);
    R = WwtWriteChunk (Io, &Report->Plan, Lba, Count, Chunk);
    if (R != WwtPass) {
      break;
    }

    Report->Written += Count;
    Progress (Io, "write", Off + Count, Report->Plan.Sectors, &Next);
  }

  WubSha256Final (&Want, Report->ExpectedSha);

  if (R == WwtPass) {
    WubSha256Init (&Got);
    Next = 0;
    for (Off = 0; Off < Report->Plan.Sectors; Off += Count) {
      WUB_U64  Left = Report->Plan.Sectors - Off;

      Count = (Left > WWT_CHUNK_SECTORS) ? WWT_CHUNK_SECTORS : (WUB_U32)Left;
      Bytes = Count * WWT_SECTOR;
      WwtPattern (Seed, Off, Count, Expect);
      for (I = 0; I < Bytes; I++) {
        Chunk[I] = 0xAA;
      }

      Io->Fence (Io->Ctx);
      if (Io->Read (Io->Ctx, Report->Plan.Start + Off, Count, Chunk) != 0) {
        R = WwtStopRead;
        break;
      }

      Report->StaleCached += Differences (Chunk, Expect, Bytes, &Report->StaleAa);
      Io->Invalidate (Io->Ctx, Chunk, Bytes);
      Report->BadAfterInvalidate += Differences (Chunk, Expect, Bytes, 0);
      WubSha256Update (&Got, Chunk, Bytes);
      Progress (Io, "read", Off + Count, Report->Plan.Sectors, &Next);
    }

    if (R == WwtPass) {
      WubSha256Final (&Got, Report->ReadSha);
      for (I = 0; I < 32; I++) {
        if (Report->ReadSha[I] != Report->ExpectedSha[I]) {
          R = WwtFailData;
        }
      }

      if ((Report->StaleCached != 0) || (Report->BadAfterInvalidate != 0)) {
        R = WwtFailData;
      }

      Start (&L, "length ");
      AddU (&L, Report->Plan.Sectors * WWT_SECTOR);
      Add (&L, " bytes seed ");
      AddSeed (&L, Seed);
      Io->Print (Io->Ctx, L.Text);
      Start (&L, "expected sha256 ");
      AddHex (&L, Report->ExpectedSha, 32);
      Io->Print (Io->Ctx, L.Text);
      Start (&L, "read     sha256 ");
      AddHex (&L, Report->ReadSha, 32);
      Io->Print (Io->Ctx, L.Text);
      Start (&L, "read stale bytes cached=");
      AddU (&L, Report->StaleCached);
      Add (&L, " (0xAA ");
      AddU (&L, Report->StaleAa);
      Add (&L, ") after-invalidate=");
      AddU (&L, Report->BadAfterInvalidate);
      Io->Print (Io->Ctx, L.Text);
      Start (&L, "verify on another machine: verify-write-test.py check, seed ");
      AddSeed (&L, Seed);
      Add (&L, ", start lba ");
      AddU (&L, Report->Plan.Start);
      Add (&L, ", sectors ");
      AddU (&L, Report->Plan.Sectors);
      Io->Print (Io->Ctx, L.Text);
    }
  }

  if (R == WwtPass) {
    Say (Io, "PASS (read-back on this machine only; the proof is the comparison on another machine)");
    Say (Io, "note: a PASS does not prove DMA coherency (noncoherent type: Map/Unmap mask it; coherent: eviction); only a FAIL is conclusive");
  } else {
    Start (&L, "FAIL (");
    Add (&L, WwtResultName (R));
    Add (&L, ") after ");
    AddU (&L, Report->Written);
    Add (&L, " sectors written");
    Io->Print (Io->Ctx, L.Text);
  }

  return R;
}

const char *
WwtResultName (
  WWT_RESULT  R
  )
{
  static const char  *Names[] = {
    "pass",                 "bad geometry",            "GPT read error",        "GPT invalid",
    "no WATARI-SCRATCH",    "more than one scratch",   "scratch range invalid", "not approved",
    "pattern already there", "partition table changed",
    "approval lost",        "range check",             "write error",           "read error",
    "data differs"
  };

  return ((unsigned)R < sizeof (Names) / sizeof (Names[0])) ? Names[R] : "unknown";
}
