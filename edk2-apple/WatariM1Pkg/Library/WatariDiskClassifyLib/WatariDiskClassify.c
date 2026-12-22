/** @file
  Watari Boot, watari-usb U-32a: WatariDiskClassify (see Include/Library/WatariDiskClassifyLib.h).
  Written from docs/design/watari-usb/G5-ARCHITECTURE.md 4.1/4.2 and the UEFI specification (GPT, protective MBR, CRC32).

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#include <Library/WatariDiskClassifyLib.h>

#define SECTOR      WDC_SECTOR_SIZE
#define ENTRY_SIZE  128u
#define ENTRY_SECT  (WDC_ENTRY_COUNT * ENTRY_SIZE / SECTOR)   /* 32 */

/* Allowed type GUIDs, raw mixed-endian. The four Windows values are [hypothesis: see 4.1]; the host tests compare them with wtag.py. */
static const WDC_U8 mAllowed[6][16] = {
  { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B },  /* ESP C12A7328-F81F-11D2-BA4B-00A0C93EC93B */
  { 0x16, 0xE3, 0xC9, 0xE3, 0x5C, 0x0B, 0xB8, 0x4D, 0x81, 0x7D, 0xF9, 0x2D, 0xF0, 0x02, 0x15, 0xAE },  /* MSR E3C9E316-0B5C-4DB8-817D-F92DF00215AE */
  { 0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 },  /* basic data EBD0A0A2-B9E5-4433-87C0-68B6B72699C7 */
  { 0xA4, 0xBB, 0x94, 0xDE, 0xD1, 0x06, 0x40, 0x4D, 0xA1, 0x6A, 0xBF, 0xD5, 0x01, 0x79, 0xD6, 0xAC },  /* recovery DE94BBA4-06D1-4D40-A16A-BFD50179D6AC */
  { 0x03, 0x0C, 0x65, 0x68, 0x92, 0xFE, 0x9A, 0x40, 0x99, 0xEE, 0x5E, 0xEE, 0x56, 0xC9, 0x08, 0xF3 },  /* Watari tag 68650C03-FE92-409A-99EE-5EEE56C908F3 */
  { 0x38, 0xE9, 0x33, 0x4F, 0x57, 0xA4, 0xF9, 0x40, 0xB6, 0x99, 0xAC, 0x58, 0x58, 0x7B, 0xF3, 0x64 }   /* Watari scratch 4F33E938-A457-40F9-B699-AC58587BF364 */
};
#define TAG_INDEX 4

static const char mTagPrefix[] = "WATARI-TARGET 1 ";

typedef struct {
  WDC_U64  My, Alt, First, Last, EntLba;
  WDC_U32  EntCrc;
  WDC_U8   Guid[16];
} HDR;

static WDC_U32 Le32 (const WDC_U8 *P) { return (WDC_U32)P[0] | ((WDC_U32)P[1] << 8) | ((WDC_U32)P[2] << 16) | ((WDC_U32)P[3] << 24); }
static WDC_U64 Le64 (const WDC_U8 *P) { return (WDC_U64)Le32 (P) | ((WDC_U64)Le32 (P + 4) << 32); }

/* CRC-32 (IEEE 802.3, reflected 0xEDB88320, the one the UEFI GPT uses); Crc is the running value as returned, start at 0. */
static WDC_U32 Crc32 (WDC_U32 Crc, const WDC_U8 *P, WDC_U32 N)
{
  WDC_U32  I, K;

  Crc = ~Crc;
  for (I = 0; I < N; I++) {
    Crc ^= P[I];
    for (K = 0; K < 8; K++) {
      Crc = (Crc >> 1) ^ (0xEDB88320u & (WDC_U32)(0 - (Crc & 1u)));
    }
  }

  return ~Crc;
}

static int Same (const WDC_U8 *A, const WDC_U8 *B, WDC_U32 N)
{
  WDC_U32  I;

  for (I = 0; I < N; I++) {
    if (A[I] != B[I]) {
      return 0;
    }
  }

  return 1;
}

static int AllZero (const WDC_U8 *P, WDC_U32 N)
{
  WDC_U32  I;

  for (I = 0; I < N; I++) {
    if (P[I] != 0) {
      return 0;
    }
  }

  return 1;
}

/* Read and check the header at HdrLba, then the CRC of its entry array (streamed). Returns Fail reason or WdcOk. */
static WATARI_DISK_REASON LoadCopy (
  WATARI_DISK_READ_FN Read, void *Ctx, WDC_U64 Total, WDC_U64 HdrLba, WDC_U8 *Buf, HDR *H, WATARI_DISK_REASON Damaged)
{
  WDC_U32  I, Crc, HdrCrc, N, Hsize, Esz;
  WDC_U64  Nsec;
  WDC_U8   Tmp[92];

  if (Read (Ctx, HdrLba, 1, Buf) != 0) {
    return WdcReadError;
  }

  if (!Same (Buf, (const WDC_U8 *)"EFI PART", 8)) {
    return Damaged;
  }

  Hsize = Le32 (Buf + 12);
  Esz   = Le32 (Buf + 84);
  N     = Le32 (Buf + 80);
  if (Le32 (Buf + 8) != 0x00010000u || Hsize != 92 || Esz != ENTRY_SIZE || N != WDC_ENTRY_COUNT) {
    return Damaged;
  }

  for (I = 0; I < 92; I++) {
    Tmp[I] = (I >= 16 && I < 20) ? 0 : Buf[I];
  }

  HdrCrc = Le32 (Buf + 16);
  if (Crc32 (0, Tmp, 92) != HdrCrc) {
    return Damaged;
  }

  H->My     = Le64 (Buf + 24);
  H->Alt    = Le64 (Buf + 32);
  H->First  = Le64 (Buf + 40);
  H->Last   = Le64 (Buf + 48);
  H->EntLba = Le64 (Buf + 72);
  H->EntCrc = Le32 (Buf + 88);
  for (I = 0; I < 16; I++) {
    H->Guid[I] = Buf[56 + I];
  }

  if (H->My != HdrLba || H->First > H->Last || H->Last >= Total) {
    return Damaged;
  }

  Nsec = ENTRY_SECT;
  /* Total >= 70 here, so Total - 1 - Nsec cannot wrap; compare before adding (EntLba is untrusted, a sum could wrap). */
  if (H->EntLba < 2 || H->EntLba > Total - 1 - Nsec || !(H->EntLba + Nsec <= H->First || H->EntLba > H->Last)) {
    return Damaged;   /* entry array before LBA 2, over the last LBA (backup header), or overlapping the usable area */
  }

  Crc = 0;
  for (I = 0; I < ENTRY_SECT; I++) {
    if (Read (Ctx, H->EntLba + I, 1, Buf) != 0) {
      return WdcReadError;
    }

    Crc = Crc32 (Crc, Buf, SECTOR);
  }

  return (Crc == H->EntCrc) ? WdcOk : Damaged;
}

static int HexChar (WDC_U8 V) { return (V < 10) ? (int)('0' + V) : (int)('A' + V - 10); }

/* Is Sec the tag sector for the disk GUID (raw mixed-endian): the ASCII line, then zeros to the end. */
static int TagMatches (const WDC_U8 *Sec, const WDC_U8 *G)
{
  WDC_U32              I, Pos = 0, K;
  WDC_U8               Line[16 + 36];
  WDC_U8               Bytes[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };

  for (I = 0; I < 16; I++) {
    Line[Pos++] = (WDC_U8)mTagPrefix[I];
  }

  for (K = 0; K < 16; K++) {
    if (K == 4 || K == 6 || K == 8 || K == 10) {
      Line[Pos++] = '-';
    }

    Line[Pos++] = (WDC_U8)HexChar (G[Bytes[K]] >> 4);
    Line[Pos++] = (WDC_U8)HexChar (G[Bytes[K]] & 15);
  }

  return Same (Sec, Line, Pos) && AllZero (Sec + Pos, SECTOR - Pos);
}

#define FAIL(V, R)  do { if (Reason != NULL) { *Reason = (R); } return (V); } while (0)

WATARI_DISK_VERDICT
WatariDiskClassify (
  WATARI_DISK_READ_FN  Read,
  void                 *Ctx,
  WDC_U64              TotalLba,
  WDC_U32              BlockSize,
  WDC_WORK             *Work,
  WATARI_DISK_REASON   *Reason
  )
{
  HDR                 P, B;
  WATARI_DISK_REASON  R;
  WDC_U32             I, J, S, Used, Tags, Foreign, Mbr;
  WDC_U8              *A, *Bb;
  WDC_U64             Want;

  if (Reason != NULL) {
    *Reason = WdcOk;
  }

  if (Read == NULL || Work == NULL || BlockSize != SECTOR || TotalLba < 70) {
    FAIL (DiskUnreadable, WdcBadGeometry);
  }

  A  = Work->A;
  Bb = Work->B;

  /* Protective MBR: signature, entry 0 type 0xEE from LBA 1 over the whole disk (or 0xFFFFFFFF), entries 1-3 all zero. */
  if (Read (Ctx, 0, 1, A) != 0) {
    FAIL (DiskUnreadable, WdcReadError);
  }

  Want = (TotalLba - 1 > 0xFFFFFFFFull) ? 0xFFFFFFFFull : (TotalLba - 1);
  Mbr  = (A[510] == 0x55 && A[511] == 0xAA && A[450] == 0xEE && Le32 (A + 454) == 1 && Le32 (A + 458) == Want &&
          AllZero (A + 462, 48));
  if (!Mbr) {
    FAIL (DiskUnreadable, WdcMbrNotProtective);
  }

  R = LoadCopy (Read, Ctx, TotalLba, 1, A, &P, WdcPrimaryDamaged);
  if (R != WdcOk) {
    FAIL (DiskUnreadable, R);
  }

  if (P.Alt != TotalLba - 1) {
    FAIL (DiskUnreadable, WdcBackupMisplaced);
  }

  R = LoadCopy (Read, Ctx, TotalLba, P.Alt, A, &B, WdcBackupDamaged);
  if (R != WdcOk) {
    FAIL (DiskUnreadable, R);
  }

  if (B.Alt != 1 || B.EntLba == P.EntLba) {
    FAIL (DiskUnreadable, WdcBackupDamaged);   /* the backup must point back at LBA 1 and have its own entry array */
  }

  if (!Same (P.Guid, B.Guid, 16) || P.First != B.First || P.Last != B.Last) {
    FAIL (DiskUnreadable, WdcCopiesDiffer);
  }

  /* Entries: compare both copies byte for byte, parse the primary. */
  Used = 0;
  for (S = 0; S < ENTRY_SECT; S++) {
    if (Read (Ctx, P.EntLba + S, 1, A) != 0 || Read (Ctx, B.EntLba + S, 1, Bb) != 0) {
      FAIL (DiskUnreadable, WdcReadError);
    }

    if (!Same (A, Bb, SECTOR)) {
      FAIL (DiskUnreadable, WdcCopiesDiffer);
    }

    for (I = 0; I < SECTOR / ENTRY_SIZE; I++) {
      const WDC_U8  *E = A + I * ENTRY_SIZE;
      WDC_PART      *Pt;
      WDC_U64       St, En;

      if (AllZero (E, 16)) {
        if (!AllZero (E, ENTRY_SIZE)) {
          FAIL (DiskUnreadable, WdcEntryInvalid);   /* an unused entry holding data */
        }

        continue;
      }

      St = Le64 (E + 32);
      En = Le64 (E + 40);
      if (St < P.First || En < St || En > P.Last || AllZero (E + 16, 16)) {
        FAIL (DiskUnreadable, WdcEntryInvalid);
      }

      Pt        = &Work->Part[Used];
      Pt->Start = St;
      Pt->End   = En;
      for (J = 0; J < 16; J++) {
        Pt->Guid[J] = E[16 + J];
      }

      Pt->Allowed = 0;
      Pt->IsTag   = 0;
      for (J = 0; J < 6; J++) {
        if (Same (E, mAllowed[J], 16)) {
          Pt->Allowed = 1;
          Pt->IsTag   = (J == TAG_INDEX);
        }
      }

      for (J = 0; J < Used; J++) {
        if (Same (Work->Part[J].Guid, Pt->Guid, 16)) {
          FAIL (DiskUnreadable, WdcEntryInvalid);   /* unique partition GUIDs must be unique */
        }

        if (Work->Part[J].Start <= En && St <= Work->Part[J].End) {
          FAIL (DiskUnreadable, WdcOverlap);
        }
      }

      Used++;
    }
  }

  if (Used == 0) {
    FAIL (DiskUntagged, WdcZeroPartitions);
  }

  Foreign = 0;
  Tags    = 0;
  for (I = 0; I < Used; I++) {
    Foreign |= !Work->Part[I].Allowed;
    Tags    += Work->Part[I].IsTag;
  }

  if (Foreign) {
    FAIL (DiskForeign, WdcForeignType);
  }

  if (Tags != 1) {
    FAIL (DiskUntagged, WdcTagCount);
  }

  for (I = 0; I < Used && !Work->Part[I].IsTag; I++) {
  }

  if (Work->Part[I].End - Work->Part[I].Start + 1 != WDC_TAG_SECTORS) {
    FAIL (DiskUntagged, WdcTagSize);
  }

  if (Read (Ctx, Work->Part[I].Start, 1, A) != 0) {
    FAIL (DiskUnreadable, WdcReadError);
  }

  if (!TagMatches (A, P.Guid)) {
    FAIL (DiskUntagged, WdcTagWrong);
  }

  return DiskApproved;
}

const char *
WatariDiskVerdictName (WATARI_DISK_VERDICT Verdict)
{
  switch (Verdict) {
    case DiskApproved:   return "DiskApproved";
    case DiskForeign:    return "DiskForeign";
    case DiskUntagged:   return "DiskUntagged";
    default:             return "DiskUnreadable";
  }
}

const char *
WatariDiskReasonName (WATARI_DISK_REASON Reason)
{
  static const char *const Names[] = {
    "ok", "bad geometry", "read error", "MBR not protective", "primary GPT damaged", "backup header not at the last LBA",
    "backup GPT damaged", "primary and backup GPT differ", "invalid partition entry", "overlapping partitions",
    "zero partitions", "foreign partition type", "tag partition count", "tag partition size", "tag line wrong"
  };

  return ((unsigned)Reason < sizeof (Names) / sizeof (Names[0])) ? Names[Reason] : "?";
}
