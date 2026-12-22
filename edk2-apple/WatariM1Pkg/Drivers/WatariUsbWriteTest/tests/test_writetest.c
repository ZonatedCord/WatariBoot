/*
 * SPDX-License-Identifier: MIT
 * Host tests of the U-38 write-test core: a fake disk in memory (loaded from a make-scratch-image.py file) with a write log.
 *   test_writetest <disk image> <output: the image after one clean run>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "WatariUsbWriteTestCore.h"

static int fails;
#define CHECK(c, what) do { if (c) { printf("ok   %s\n", what); } else { printf("FAIL %s (line %d)\n", what, __LINE__); fails++; } } while (0)

typedef struct {
  unsigned char  *Disk;
  unsigned long  Total;              /* sectors */
  unsigned       Writes, Reads;
  struct { unsigned long long Lba; unsigned Count; } Log[4096];
  unsigned       ApproveFor;         /* approval calls that answer yes */
  unsigned       ApproveCalls;
  int            WriteFailAt;        /* 1-based write number that fails, 0 = never */
  int            ReadFailLba;        /* -1 = never */
  int            CorruptLastWrite;   /* the device stores a flipped byte for every write */
  unsigned       WriteBacks;
  int            NoOpWrite;          /* the device reports success and stores nothing */
  int            ChangeEntryOnRead;  /* the N-th read of LBA 2 returns a moved scratch entry, 0 = never */
  int            Lba2Reads;
  char           Out[32768];
} FAKE;

static void Moved(unsigned char *entries);
static int FkRead(void *c, WUB_U64 lba, WUB_U32 n, void *b)
{
  FAKE *f = c;
  f->Reads++;
  if (lba >= f->Total || n > f->Total - lba || (f->ReadFailLba >= 0 && lba == (WUB_U64)f->ReadFailLba)) return 1;
  memcpy(b, f->Disk + lba * 512, (size_t)n * 512);
  if (lba == 2 && ++f->Lba2Reads == f->ChangeEntryOnRead) Moved((unsigned char *)b);
  return 0;
}

static int FkWrite(void *c, WUB_U64 lba, WUB_U32 n, const void *b)
{
  FAKE *f = c;
  if (f->Writes < 4096) { f->Log[f->Writes].Lba = lba; f->Log[f->Writes].Count = n; }
  f->Writes++;
  if (f->WriteFailAt == (int)f->Writes) return 1;
  if (lba >= f->Total || n > f->Total - lba) { printf("FAIL write outside the fake disk\n"); exit(1); }
  if (f->NoOpWrite) return 0;
  memcpy(f->Disk + lba * 512, b, (size_t)n * 512);
  if (f->CorruptLastWrite) f->Disk[lba * 512 + 7] ^= 1;
  return 0;
}

static int FkApproved(void *c) { FAKE *f = c; return ++f->ApproveCalls <= f->ApproveFor; }
static void FkWriteBack(void *c, void *b, WUB_U32 n) { (void)b; (void)n; ((FAKE *)c)->WriteBacks++; }
static void FkInvalidate(void *c, void *b, WUB_U32 n) { (void)c; (void)b; (void)n; }
static void FkFence(void *c) { (void)c; }
static void FkPrint(void *c, const char *l) { FAKE *f = c; strncat(f->Out, l, sizeof(f->Out) - strlen(f->Out) - 2); strcat(f->Out, "\n"); }

static unsigned char *Image;
static unsigned long  ImageSize;
static unsigned char  Chunk[WWT_CHUNK_BYTES], Expect[WWT_CHUNK_BYTES], Entries[WWT_ENTRY_BYTES];

static void Reset(FAKE *f)
{
  free(f->Disk);
  memset(f, 0, sizeof(*f));
  f->Disk = malloc(ImageSize);
  memcpy(f->Disk, Image, ImageSize);
  f->Total = ImageSize / 512;
  f->ApproveFor = ~0u;
  f->ReadFailLba = -1;
}

static WWT_RESULT Run(FAKE *f, unsigned long long max, WWT_REPORT *rep)
{
  WWT_IO io = { f, FkRead, FkWrite, FkApproved, FkWriteBack, FkInvalidate, FkFence, FkPrint };
  return WwtRun(&io, f->Total, 512, max, 0x57415257u, Chunk, Expect, Entries, rep);
}

static unsigned Crc(const unsigned char *p, unsigned n)
{
  unsigned c = ~0u;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1))); }
  return ~c;
}

static void Put32(unsigned char *p, unsigned v) { for (int i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (8 * i)); }
static void Put64(unsigned char *p, unsigned long long v) { for (int i = 0; i < 8; i++) p[i] = (unsigned char)(v >> (8 * i)); }
static unsigned char *Ent(FAKE *f, int i) { return f->Disk + 1024 + i * 128; }

/* after editing entries or header fields of the primary copy */
static void Fix(FAKE *f)
{
  unsigned char *h = f->Disk + 512;
  Put32(h + 88, Crc(f->Disk + 1024, WWT_ENTRY_BYTES));
  Put32(h + 16, 0);
  Put32(h + 16, Crc(h, 92));
}

/* shift the scratch entry's start by one sector and keep the entry array CRC matching the header */
static FAKE *Current;
static void Moved(unsigned char *entries)
{
  entries[2 * 128 + 32]++;
  Put32(Current->Disk + 512 + 88, Crc(entries, WWT_ENTRY_BYTES));
  Put32(Current->Disk + 512 + 16, 0);
  Put32(Current->Disk + 512 + 16, Crc(Current->Disk + 512, 92));
}

static int Refused(FAKE *f, WWT_RESULT want, unsigned long long max)
{
  WWT_REPORT rep;
  WWT_RESULT r = Run(f, max, &rep);
  if (r != want) printf("     got %s\n", WwtResultName(r));
  return r == want && f->Writes == 0 && strstr(f->Out, "nothing written") != NULL;
}

int main(int argc, char **argv)
{
  static FAKE f;
  WWT_REPORT rep;
  FILE *fp;
  WWT_RESULT r;
  unsigned long long s, e, total;

  if (argc != 3) return 2;
  fp = fopen(argv[1], "rb");
  if (!fp) return 2;
  fseek(fp, 0, SEEK_END); ImageSize = (unsigned long)ftell(fp); fseek(fp, 0, SEEK_SET);
  Image = malloc(ImageSize);
  if (fread(Image, 1, ImageSize, fp) != ImageSize) return 2;
  fclose(fp);
  total = ImageSize / 512;

  /* entry 2 of the builder is the scratch partition */
  Reset(&f);
  s = *(unsigned long long *)(void *)(Ent(&f, 2) + 32);
  e = *(unsigned long long *)(void *)(Ent(&f, 2) + 40);

  r = Run(&f, ~0ull >> 1, &rep);
  CHECK(r == WwtPass, "clean run: PASS");
  CHECK(rep.Plan.Start == s && rep.Plan.End == e && rep.Plan.Sectors == ((e - s + 1) & ~1ull), "region = the scratch entry");
  CHECK(memcmp(rep.ExpectedSha, rep.ReadSha, 32) == 0 && rep.Written == rep.Plan.Sectors, "SHA equal, every sector written");
  {
    unsigned long long n = 0, next = s; int inside = 1;
    for (unsigned i = 0; i < f.Writes; i++) {
      if (f.Log[i].Lba != next || f.Log[i].Lba < s || f.Log[i].Lba + f.Log[i].Count - 1 > e || f.Log[i].Count > WWT_CHUNK_SECTORS) inside = 0;
      next += f.Log[i].Count; n += f.Log[i].Count;
    }
    CHECK(inside && n == rep.Plan.Sectors, "write log: contiguous, inside the entry, each sector once");
    CHECK(memcmp(f.Disk, Image, s * 512) == 0 && memcmp(f.Disk + (e + 1) * 512, Image + (e + 1) * 512, ImageSize - (e + 1) * 512) == 0,
          "everything outside the entry is byte-identical");
    CHECK(f.WriteBacks > 0 && f.WriteBacks < f.Writes, "write-back only for the clean half");
    CHECK(f.ApproveCalls >= f.Writes + 1, "approval asked before every write");
  }
  CHECK(strstr(f.Out, "USBWT: PASS") && strstr(f.Out, "expected sha256 ") && strstr(f.Out, "seed 0x57415257"), "output lines");
  fp = fopen(argv[2], "wb");
  if (!fp || fwrite(f.Disk, 1, ImageSize, fp) != ImageSize) return 2;
  fclose(fp);

  Reset(&f); r = Run(&f, 301, &rep);
  CHECK(r == WwtPass && rep.Plan.Sectors == 300 && f.Disk[(s + 300) * 512] == Image[(s + 300) * 512] && rep.Written == 300, "size limit: rounded to even, nothing past it");

  Reset(&f); f.NoOpWrite = 1; r = Run(&f, 1000, &rep);
  CHECK(r == WwtFailData && f.Writes > 0 && !strstr(f.Out, "USBWT: PASS"), "no-op write (success reported, nothing stored): FAIL");
  Reset(&f); WwtPattern(0x57415257u, 0, 1, f.Disk + (s + 5) * 512);   /* not sector 0 of the region */
  CHECK(Run(&f, 1000, &rep) == WwtPass, "pattern of another position in the region: not a leftover");
  Reset(&f); WwtPattern(0x57415257u, 5, 1, f.Disk + (s + 5) * 512);
  CHECK(Refused(&f, WwtRefusedAlready, 1000), "one sector already holds this run's pattern: refused, no write");
  Reset(&f); f.ChangeEntryOnRead = 2; Current = &f; CHECK(Refused(&f, WwtRefusedChanged, 1000), "scratch entry changed before the first write: refused");
  CHECK(f.Lba2Reads == 2, "the entry array is read again");

  Reset(&f);
  {
    WWT_IO io = { &f, FkRead, FkWrite, FkApproved, FkWriteBack, FkInvalidate, FkFence, FkPrint };
    CHECK(WwtRun(&io, f.Total, 4096, 1000, 1, Chunk, Expect, Entries, &rep) == WwtRefusedGeometry && f.Writes == 0, "4096-byte blocks: refused, no write");
    WWT_PLAN p = { s, e, 100, total };
    CHECK(WwtWriteChunk(&io, &p, s - 1, 1, Chunk) == WwtStopRange && WwtWriteChunk(&io, &p, s + 100, 1, Chunk) == WwtStopRange && f.Writes == 0,
          "write chunk outside the plan: nothing sent");
    CHECK(WwtWriteChunk(&io, &p, s, 1, Chunk) == WwtPass && f.Writes == 1, "write chunk inside the plan: sent");
    WWT_PLAN big = { 100, 149, 100, total };
    CHECK(!WwtRangeAllows(&big, 150, 1) && !WwtRangeAllows(&big, 100, 1), "Sectors > End-Start+1: nothing allowed");
  }
  CHECK(WwtMixSeed(1, Image) != WwtMixSeed(2, Image) && WwtMixSeed(1, Image) != WwtMixSeed(1, Image + 512) && WwtMixSeed(7, Image) == WwtMixSeed(7, Image),
        "seed: depends on counter and GUID");

  Reset(&f); CHECK(Refused(&f, WwtRefusedRange, 0), "zero length: refused, no write");
  Reset(&f); CHECK(Refused(&f, WwtRefusedRange, 1), "one sector: refused, no write");
  Reset(&f); memset(Ent(&f, 2), 0, 128); Fix(&f); CHECK(Refused(&f, WwtRefusedNoScratch, 1000), "no scratch entry");
  Reset(&f); memcpy(Ent(&f, 3), Ent(&f, 2), 128); Fix(&f); CHECK(Refused(&f, WwtRefusedTwoScratch, 1000), "duplicated scratch entry");
  Reset(&f); Ent(&f, 2)[56] = 'X'; Fix(&f); CHECK(Refused(&f, WwtRefusedNoScratch, 1000), "scratch type with another name");
  Reset(&f); Ent(&f, 2)[0] ^= 1; Fix(&f); CHECK(Refused(&f, WwtRefusedNoScratch, 1000), "scratch name with another type");
  Reset(&f); Put64(Ent(&f, 2) + 32, 1); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, 1000), "entry starting at LBA 1");
  Reset(&f); Put64(Ent(&f, 2) + 32, 33); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, 1000), "entry starting before the usable area");
  Reset(&f); Put64(Ent(&f, 2) + 40, total - 1); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, 1000), "entry ending on the last LBA");
  Reset(&f); Put64(Ent(&f, 2) + 40, ~0ull); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, ~0ull), "entry end 2^64-1");
  Reset(&f); Put64(Ent(&f, 2) + 32, ~0ull - 1); Put64(Ent(&f, 2) + 40, 5); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, 1000), "inverted / wrapping entry");
  Reset(&f); Put64(Ent(&f, 2) + 32, 2048); Fix(&f); CHECK(Refused(&f, WwtRefusedRange, 1000), "scratch overlapping the data partition");
  Reset(&f); Put64(f.Disk + 512 + 48, total - 1); Fix(&f); CHECK(Refused(&f, WwtRefusedGpt, 1000), "usable area reaching the last LBA");
  Reset(&f); Put64(f.Disk + 512 + 40, 1); Fix(&f); CHECK(Refused(&f, WwtRefusedGpt, 1000), "usable area starting at LBA 1");
  Reset(&f); f.Disk[512 + 16] ^= 1; CHECK(Refused(&f, WwtRefusedGpt, 1000), "header CRC");
  Reset(&f); f.Disk[1024 + 300] ^= 1; CHECK(Refused(&f, WwtRefusedGpt, 1000), "entries CRC");
  Reset(&f); f.Disk[512] = 'X'; CHECK(Refused(&f, WwtRefusedGpt, 1000), "no GPT signature");
  Reset(&f); f.ReadFailLba = 1; CHECK(Refused(&f, WwtRefusedRead, 1000), "GPT read error");
  Reset(&f); f.ApproveFor = 0; CHECK(Refused(&f, WwtRefusedApproval, 1000), "not approved: no write");

  Reset(&f); f.ApproveFor = 3; r = Run(&f, 1000, &rep);
  CHECK(r == WwtStopApproval && f.Writes == 2 && strstr(f.Out, "USBWT: FAIL"), "approval lost mid-run: stops, no more writes");
  Reset(&f); f.WriteFailAt = 2; r = Run(&f, 1000, &rep);
  CHECK(r == WwtStopWrite && f.Writes == 2 && !strstr(f.Out, "USBWT: read"), "write error: stops at the first, no read-back");
  Reset(&f); f.ReadFailLba = (int)s; r = Run(&f, 1000, &rep);
  CHECK(r == WwtRefusedRead && f.Writes == 0 && !strstr(f.Out, "USBWT: PASS"), "region read error before writing: refused");
  Reset(&f); f.CorruptLastWrite = 1; r = Run(&f, 1000, &rep);
  CHECK(r == WwtFailData && memcmp(rep.ExpectedSha, rep.ReadSha, 32) != 0 && !strstr(f.Out, "USBWT: PASS"), "a flipped byte: FAIL, SHA differs");

  {
    WWT_PLAN p = { 100, 199, 100, 1000 };
    CHECK(WwtRangeAllows(&p, 100, 100) && WwtRangeAllows(&p, 199, 1), "range: inside");
    CHECK(!WwtRangeAllows(&p, 99, 1) && !WwtRangeAllows(&p, 200, 1) && !WwtRangeAllows(&p, 199, 2) && !WwtRangeAllows(&p, 100, 0) &&
          !WwtRangeAllows(&p, ~0ull, 2) && !WwtRangeAllows(&p, 1, 1) && !WwtRangeAllows(&p, 999, 1), "range: outside, zero, wrap");
    WWT_PLAN last = { 900, 999, 100, 1000 }, one = { 1, 50, 50, 1000 };
    CHECK(!WwtRangeAllows(&last, 900, 1) && !WwtRangeAllows(&one, 1, 1), "range: a plan touching LBA 1 or the last LBA allows nothing");
  }

  printf(fails ? "%d FAILED\n" : "all core tests passed\n", fails);
  return fails != 0;
}
