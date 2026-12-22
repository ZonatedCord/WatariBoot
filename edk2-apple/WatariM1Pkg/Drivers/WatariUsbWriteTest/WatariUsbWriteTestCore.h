/** @file
  Watari Boot, watari-usb U-38: portable core of the USB write proof (gate G5a). No EDK2, no libc: host-tested with a fake
  device that logs every write (tests/).

  WwtRun() finds the ONE WATARI-SCRATCH partition in the primary GPT and writes a seeded, position-dependent pattern inside
  its LBA range only, then reads it back and compares. Every write goes through WwtRangeAllows() and the caller's approval
  callback (StillApproved) first; the first error stops the run. It can never ask for LBA 0, LBA 1 or the last LBA.
  All refusals happen before the first write (G5-ARCHITECTURE 4.1 write rule 4a). Before writing, the region is read once:
  a sector that already holds this run's pattern refuses the run (the mass-storage driver ignores the CSW data residue
  [verified: UsbMassBot.c UsbBotExecCommand], so a write that stores nothing can report success), and the partition table
  is read again.

  Coherency limits: with the noncoherent DMA type EDK2's Map writes the source buffer back and Unmap invalidates the read
  buffer [verified: MdeModulePkg/Bus/Pci/NonDiscoverablePciDeviceDxe/NonDiscoverablePciDeviceIo.c, NonCoherentPciIoMap and
  NonCoherentPciIoUnmap], so "dirty" equals "clean" and stale reads are masked. With the coherent type a PASS does not prove
  coherency (the dirty lines may have been evicted before the DMA): only a FAIL is conclusive.

  Region: the first min(partition, MaxSectors) sectors of the scratch partition, rounded down to an even count, in two
  halves. First half "clean": buffer filled, written back to memory by the test, then written. Second half "dirty": buffer
  filled immediately before the write with NO cache maintenance by the test (the write-direction coherency probe, G5-PRD).
  Read-back: the buffer is filled with 0xAA (dirty lines) before every read, compared as the CPU sees it, invalidated and
  compared again (stale-line detection, as the G3 probe). Reading back through the same controller can hide an error: the
  proof is tools/usb-install/verify-write-test.py on another machine.

  Pattern: 32-byte block i (counted from the start of the region) = SHA-256(seed as 4 bytes big endian || i as 8 bytes
  little endian), the stream of tools/usb-install/make-scratch-image.py.

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_WRITE_TEST_CORE_H_
#define WATARI_USB_WRITE_TEST_CORE_H_

#include "WatariUsbBotCore.h"    /* SHA-256 and the WUB_* types */

#define WWT_SECTOR         512u
#define WWT_CHUNK_SECTORS  128u   /* 64 KiB: the transfer size of one command of the mass-storage driver */
#define WWT_CHUNK_BYTES    (WWT_CHUNK_SECTORS * WWT_SECTOR)
#define WWT_ENTRY_BYTES    (128u * 128u)

typedef enum {
  WwtPass = 0,
  WwtRefusedGeometry,   /* refused: nothing written */
  WwtRefusedRead,       /* refused (GPT read failed): nothing written */
  WwtRefusedGpt,        /* refused: header or entry array invalid */
  WwtRefusedNoScratch,  /* refused: no scratch entry */
  WwtRefusedTwoScratch, /* refused: more than one */
  WwtRefusedRange,      /* refused: entry outside the usable area, inverted, overlapping, or too small */
  WwtRefusedApproval,   /* refused before the first write */
  WwtRefusedAlready,    /* refused: a sector of the region already holds this run's pattern (a no-op write would pass) */
  WwtRefusedChanged,    /* refused: the partition table differs when read again just before the first write */
  WwtStopApproval,      /* approval lost after at least one write */
  WwtStopRange,         /* the range check refused a chunk (never expected) */
  WwtStopWrite,
  WwtStopRead,
  WwtFailData           /* read-back differs (stale view and/or memory) */
} WWT_RESULT;

typedef struct {
  WUB_U64  Start;       /* first LBA of the scratch partition */
  WUB_U64  End;         /* last LBA of the scratch partition */
  WUB_U64  Sectors;     /* sectors the test writes, from Start (even, > 0) */
  WUB_U64  TotalLba;
} WWT_PLAN;

typedef struct {
  void      *Ctx;
  int       (*Read)(void *Ctx, WUB_U64 Lba, WUB_U32 Count, void *Buf);          /* 0 = all read */
  int       (*Write)(void *Ctx, WUB_U64 Lba, WUB_U32 Count, const void *Buf);   /* 0 = written */
  int       (*StillApproved)(void *Ctx);                                        /* nonzero = approved */
  void      (*WriteBack)(void *Ctx, void *Buf, WUB_U32 Bytes);                  /* "clean" half only */
  void      (*Invalidate)(void *Ctx, void *Buf, WUB_U32 Bytes);                 /* read direction only */
  void      (*Fence)(void *Ctx);
  void      (*Print)(void *Ctx, const char *Line);                              /* one line, no newline */
} WWT_IO;

typedef struct {
  WWT_PLAN  Plan;
  WUB_U64   Written;                 /* sectors accepted by Write */
  WUB_U64   StaleCached;             /* bytes wrong as the CPU first saw them */
  WUB_U64   StaleAa;                 /* of those, bytes still 0xAA */
  WUB_U64   BadAfterInvalidate;      /* bytes wrong after the invalidate */
  WUB_U8    ExpectedSha[32];
  WUB_U8    ReadSha[32];
} WWT_REPORT;

/* Nonzero only if Lba..Lba+Count-1 lies inside the plan's written region, is a chunk at most, and is neither LBA 0/1 nor
   the disk's last LBA. Written so no sum can wrap. */
int
WwtRangeAllows (
  const WWT_PLAN  *Plan,
  WUB_U64         Lba,
  WUB_U32         Count
  );

/* Read the primary GPT and fill Plan. Reads only. Head is a WWT_SECTOR buffer, Entries a WWT_ENTRY_BYTES buffer. */
WWT_RESULT
WwtMakePlan (
  const WWT_IO  *Io,
  WUB_U64       TotalLba,
  WUB_U32       BlockSize,
  WUB_U64       MaxSectors,
  WUB_U8        *Head,
  WUB_U8        *Entries,
  WWT_PLAN      *Plan
  );

/* Range check, then Write. The only way the test writes: WwtStopRange (nothing sent) or WwtStopWrite on failure. */
WWT_RESULT
WwtWriteChunk (
  const WWT_IO    *Io,
  const WWT_PLAN  *Plan,
  WUB_U64         Lba,
  WUB_U32         Count,
  const void      *Buf
  );

/* The pattern seed of one run: the first 4 bytes of SHA-256(Counter LE64 || DiskGuid). Only for uniqueness between runs
   (leftover data of an earlier run must not pass); it is not a secret and nothing depends on it being unpredictable. */
WUB_U32
WwtMixSeed (
  WUB_U64       Counter,
  const WUB_U8  DiskGuid[16]
  );

/* Fill Buf with Count sectors of the pattern, starting at sector RelSector of the region. */
void
WwtPattern (
  WUB_U32  Seed,
  WUB_U64  RelSector,
  WUB_U32  Count,
  WUB_U8   *Buf
  );

/* The whole test. Chunk and Expect are WWT_CHUNK_BYTES buffers, Entries WWT_ENTRY_BYTES. */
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
  );

const char *WwtResultName (WWT_RESULT R);

#endif
