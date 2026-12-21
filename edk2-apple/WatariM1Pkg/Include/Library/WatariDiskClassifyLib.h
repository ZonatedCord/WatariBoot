/** @file
  Watari Boot, watari-usb U-32a: WatariDiskClassify, the pure disk guard decision (docs/design/watari-usb/G5-ARCHITECTURE.md 4.1, 4.2).

  Classifies one disk from raw reads: protective MBR, primary GPT, backup GPT, tag sector. It reads through a callback and has no
  write callback at all: it cannot write. No allocation, no libc, no EDK2 library; the caller supplies a WDC_WORK.
  Verdict order (4.1): unreadable, foreign, untagged, approved; foreign wins over a valid tag.
  Host reference with the same rules: tools/usb-install/wtag.py (fixtures: make-scratch-image.py).

  Built on the host with -DWDC_HOST (tests/Makefile) and, later, by the EDK2 mass-storage driver (U-32b).

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#ifndef WATARI_DISK_CLASSIFY_LIB_H_
#define WATARI_DISK_CLASSIFY_LIB_H_

#ifdef WDC_HOST
#include <stddef.h>
#include <stdint.h>
typedef uint8_t   WDC_U8;
typedef uint32_t  WDC_U32;
typedef uint64_t  WDC_U64;
#else
#include <Uefi.h>
typedef UINT8   WDC_U8;
typedef UINT32  WDC_U32;
typedef UINT64  WDC_U64;
#endif

#define WDC_SECTOR_SIZE   512
#define WDC_ENTRY_COUNT   128   /* the only array size accepted (a fail-closed tightening of 4.1) */
#define WDC_TAG_SECTORS   2048  /* the tag partition is exactly 1 MiB [hypothesis: 4.2 "1 MiB"] */

typedef enum {
  DiskApproved,    /* both GPT copies valid and equal, every type allowed, one valid tag partition */
  DiskForeign,     /* any partition type outside the allow-list */
  DiskUntagged,    /* no tag partition, two of them, wrong size, or a tag naming another disk GUID */
  DiskUnreadable   /* no protective MBR, hybrid MBR, a GPT copy missing, damaged or different, read error */
} WATARI_DISK_VERDICT;

/* Why: the first rule that decided. For the panel line and the tests; not part of the verdict. */
typedef enum {
  WdcOk = 0,
  WdcBadGeometry,      /* block size not 512, fewer than 70 sectors, no callback */
  WdcReadError,
  WdcMbrNotProtective, /* no signature, no 0xEE entry, wrong start/size, hybrid */
  WdcPrimaryDamaged,
  WdcBackupMisplaced,
  WdcBackupDamaged,
  WdcCopiesDiffer,
  WdcEntryInvalid,     /* outside usable range, dirty unused entry, zero or duplicate unique GUID */
  WdcOverlap,
  WdcZeroPartitions,
  WdcForeignType,
  WdcTagCount,
  WdcTagSize,
  WdcTagWrong
} WATARI_DISK_REASON;

/* Read Count sectors at Lba into Buf. Return 0 only if all Count sectors were read; any other value is a failure (short read included).
   The callback MUST bounds-check: return nonzero unless Lba + Count <= TotalLba (written so the sum cannot wrap, e.g. Lba <= TotalLba && Count <= TotalLba - Lba).
   The library only asks for LBAs below TotalLba, but the callback is the last line of defence (U-32b). */
typedef int (*WATARI_DISK_READ_FN)(void *Ctx, WDC_U64 Lba, WDC_U32 Count, void *Buf);

typedef struct {
  WDC_U64  Start;
  WDC_U64  End;
  WDC_U8   Guid[16];
  WDC_U8   Allowed;   /* type is in the allow-list */
  WDC_U8   IsTag;
} WDC_PART;

typedef struct {
  WDC_U8    A[WDC_SECTOR_SIZE];
  WDC_U8    B[WDC_SECTOR_SIZE];
  WDC_PART  Part[WDC_ENTRY_COUNT];
} WDC_WORK;

/**
  Classify the disk of TotalLba sectors of BlockSize (only 512 is accepted). Reason may be NULL.
  Pre: Read is valid for LBA 0..TotalLba-1. Post: only Read was called, never a write; Work is scratch.
**/
WATARI_DISK_VERDICT
WatariDiskClassify (
  WATARI_DISK_READ_FN  Read,
  void                 *Ctx,
  WDC_U64              TotalLba,
  WDC_U32              BlockSize,
  WDC_WORK             *Work,
  WATARI_DISK_REASON   *Reason
  );

const char *
WatariDiskVerdictName (WATARI_DISK_VERDICT Verdict);

const char *
WatariDiskReasonName (WATARI_DISK_REASON Reason);

#endif
