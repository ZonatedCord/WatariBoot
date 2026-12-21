/* SPDX-License-Identifier: MIT
   Host tests of WatariDiskClassify: an in-memory image, mutated per case, table of verdicts. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Library/WatariDiskClassifyLib.h>

#define S      512
#define TOTAL  8192u      /* 4 MiB */
#define DATA0  2048u
#define TAG0   2560u      /* data 2048..2559 */
#define SCR0   4608u      /* tag 2560..4607 (1 MiB) */
#define SCR1   6143u
#define LASTU  (TOTAL - 34)

static int gFail, gRun;
#define CHECK(c, ...) do { gRun++; if (!(c)) { gFail++; printf ("FAIL %s:%d ", __FILE__, __LINE__); printf (__VA_ARGS__); printf ("\n"); } } while (0)

/* Raw type GUIDs, written independently of the library from the text forms (mixed-endian). */
static const unsigned char T_ESP[16]  = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };
static const unsigned char T_MSR[16]  = { 0x16, 0xE3, 0xC9, 0xE3, 0x5C, 0x0B, 0xB8, 0x4D, 0x81, 0x7D, 0xF9, 0x2D, 0xF0, 0x02, 0x15, 0xAE };
static const unsigned char T_BASIC[16]= { 0xA2, 0xA0, 0xD0, 0xEB, 0xE5, 0xB9, 0x33, 0x44, 0x87, 0xC0, 0x68, 0xB6, 0xB7, 0x26, 0x99, 0xC7 };
static const unsigned char T_REC[16]  = { 0xA4, 0xBB, 0x94, 0xDE, 0xD1, 0x06, 0x40, 0x4D, 0xA1, 0x6A, 0xBF, 0xD5, 0x01, 0x79, 0xD6, 0xAC };
static const unsigned char T_TAG[16]  = { 0x03, 0x0C, 0x65, 0x68, 0x92, 0xFE, 0x9A, 0x40, 0x99, 0xEE, 0x5E, 0xEE, 0x56, 0xC9, 0x08, 0xF3 };
static const unsigned char T_SCR[16]  = { 0x38, 0xE9, 0x33, 0x4F, 0x57, 0xA4, 0xF9, 0x40, 0xB6, 0x99, 0xAC, 0x58, 0x58, 0x7B, 0xF3, 0x64 };
/* APFS 7C3457EF-0000-11AA-AA11-00306543ECAC, Linux filesystem 0FC63DAF-8483-4772-8E79-3D69D8477DE4 */
static const unsigned char T_APFS[16] = { 0xEF, 0x57, 0x34, 0x7C, 0x00, 0x00, 0xAA, 0x11, 0xAA, 0x11, 0x00, 0x30, 0x65, 0x43, 0xEC, 0xAC };
static const unsigned char T_LINUX[16]= { 0xAF, 0x3D, 0xC6, 0x0F, 0x83, 0x84, 0x72, 0x47, 0x8E, 0x79, 0x3D, 0x69, 0xD8, 0x47, 0x7D, 0xE4 };
static const unsigned char DISK_GUID[16] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x08, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF, 0x01 };
static const char          DISK_TEXT[]   = "44332211-6655-0877-99AA-BBCCDDEEFF01";

static unsigned Crc (const unsigned char *p, unsigned n)
{
  unsigned c = 0xFFFFFFFFu, i, k;

  for (i = 0; i < n; i++) {
    c ^= p[i];
    for (k = 0; k < 8; k++) {
      c = (c & 1) ? (c >> 1) ^ 0xEDB88320u : c >> 1;
    }
  }

  return ~c;
}

static void Put32 (unsigned char *p, unsigned v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static void Put64 (unsigned char *p, unsigned long long v) { Put32 (p, (unsigned)v); Put32 (p + 4, (unsigned)(v >> 32)); }

typedef struct { unsigned char *B; unsigned long long Total; } IMG;

static unsigned char *Ent (IMG *I, int n) { return I->B + 2 * S + n * 128; }        /* primary entry */
static unsigned char *BEnt (IMG *I, int n) { return I->B + (TOTAL - 33) * (size_t)S + n * 128; }
static unsigned char *PHdr (IMG *I) { return I->B + S; }
static unsigned char *BHdr (IMG *I) { return I->B + (TOTAL - 1) * (size_t)S; }
static unsigned char *TagSec (IMG *I) { return I->B + TAG0 * (size_t)S; }

static void SetEntry (unsigned char *e, const unsigned char *type, int id, unsigned long long s, unsigned long long l)
{
  memset (e, 0, 128);
  memcpy (e, type, 16);
  memset (e + 16, 0xA0 + id, 16);
  e[16] = (unsigned char)id;
  Put64 (e + 32, s);
  Put64 (e + 40, l);
}

static void FixHdr (unsigned char *h, unsigned entcrc)
{
  Put32 (h + 88, entcrc);
  Put32 (h + 16, 0);
  Put32 (h + 16, Crc (h, 92));
}

/* Recompute entry CRCs and header CRCs of both copies, mirroring the primary entries into the backup unless Mirror is 0. */
static void Fix (IMG *I, int Mirror)
{
  if (Mirror) {
    memcpy (BEnt (I, 0), Ent (I, 0), 128 * 128);
  }

  FixHdr (PHdr (I), Crc (Ent (I, 0), 128 * 128));
  FixHdr (BHdr (I), Crc (BEnt (I, 0), 128 * 128));
}

static void WriteTag (IMG *I, const char *guidtext)
{
  char line[64];

  memset (TagSec (I), 0, S);
  snprintf (line, sizeof line, "WATARI-TARGET 1 %s", guidtext);
  memcpy (TagSec (I), line, strlen (line));
}

static void Build (IMG *I)
{
  unsigned char *h;

  I->Total = TOTAL;
  I->B     = calloc (TOTAL, S);
  /* protective MBR */
  I->B[446 + 4] = 0xEE;
  Put32 (I->B + 454, 1);
  Put32 (I->B + 458, TOTAL - 1);
  I->B[510] = 0x55;
  I->B[511] = 0xAA;
  SetEntry (Ent (I, 0), T_BASIC, 1, DATA0, TAG0 - 1);
  SetEntry (Ent (I, 1), T_TAG, 2, TAG0, SCR0 - 1);
  SetEntry (Ent (I, 2), T_SCR, 3, SCR0, SCR1);
  for (int k = 0; k < 2; k++) {
    h = k ? BHdr (I) : PHdr (I);
    memcpy (h, "EFI PART", 8);
    Put32 (h + 8, 0x00010000);
    Put32 (h + 12, 92);
    Put64 (h + 24, k ? TOTAL - 1 : 1);
    Put64 (h + 32, k ? 1 : TOTAL - 1);
    Put64 (h + 40, 34);
    Put64 (h + 48, LASTU);
    memcpy (h + 56, DISK_GUID, 16);
    Put64 (h + 72, k ? TOTAL - 33 : 2);
    Put32 (h + 80, 128);
    Put32 (h + 84, 128);
  }

  Fix (I, 1);
  WriteTag (I, DISK_TEXT);
}

static IMG Copy (const IMG *src)
{
  IMG c = *src;

  c.B = malloc ((size_t)src->Total * S);
  memcpy (c.B, src->B, (size_t)src->Total * S);
  return c;
}

/* ---- the read callback: bounds-checked, counts calls, can fail the k-th call ---- */
typedef struct { const IMG *I; long Calls; long FailAt; unsigned long long Total; int BadCount; } FAKE;

static int FakeRead (void *ctx, WDC_U64 lba, WDC_U32 count, void *buf)
{
  FAKE  *f = ctx;
  long  n  = f->Calls++;

  if (count != 1 || lba >= f->Total || lba + count > f->Total) {   /* bounds-checking callback, as the header requires */
    f->BadCount++;
  }

  if (n == f->FailAt || lba + count > f->I->Total) {
    return 1;      /* injected failure, or short read past the end of the backing image */
  }

  memcpy (buf, f->I->B + lba * S, (size_t)count * S);
  return 0;
}

static WDC_WORK gWork;

static WATARI_DISK_VERDICT Run (const IMG *i, long failAt, WATARI_DISK_REASON *r, long *calls)
{
  FAKE  f = { i, 0, failAt, i->Total, 0 };
  WATARI_DISK_VERDICT v = WatariDiskClassify (FakeRead, &f, i->Total, 512, &gWork, r);

  CHECK (f.BadCount == 0, "read outside the disk or with count != 1");
  if (calls != NULL) {
    *calls = f.Calls;
  }

  return v;
}

typedef void (*MUT)(IMG *);
typedef struct { const char *Name; MUT M; WATARI_DISK_VERDICT Want; } CASE;

static void m_none (IMG *i) { (void)i; }
static void m_apfs_valid_tag (IMG *i) { memcpy (Ent (i, 0), T_APFS, 16); Fix (i, 1); }
static void m_linux (IMG *i) { memcpy (Ent (i, 0), T_LINUX, 16); Fix (i, 1); }
static void m_exfat_is_basic (IMG *i) { (void)i; }       /* exFAT shares the basic data type: only a tag or its absence matters */
static void m_ntfs_untagged (IMG *i) { memset (Ent (i, 1), 0, 256); Fix (i, 1); }                  /* data only, no tag, no scratch */
static void m_zero_parts (IMG *i) { memset (Ent (i, 0), 0, 128 * 3); Fix (i, 1); }
static void m_two_tags (IMG *i) { memcpy (Ent (i, 2), T_TAG, 16); Fix (i, 1); }
static void m_no_tag (IMG *i) { memcpy (Ent (i, 1), T_SCR, 16); Fix (i, 1); }
static void m_tag_other_disk (IMG *i) { WriteTag (i, "00000000-0000-4000-8000-000000000000"); }
static void m_tag_lower (IMG *i) { WriteTag (i, "44332211-6655-0877-99aa-bbccddeeff01"); }
static void m_tag_newline (IMG *i) { TagSec (i)[16 + 36] = '\n'; }
static void m_tag_size_short (IMG *i) { Put64 (Ent (i, 1) + 40, SCR0 - 2); Fix (i, 1); }
static void m_tag_size_long (IMG *i) { SetEntry (Ent (i, 1), T_TAG, 2, TAG0, SCR0); Put64 (Ent (i, 2) + 32, SCR0 + 1); Fix (i, 1); }
static void m_primary_hdr_byte (IMG *i) { PHdr (i)[40] ^= 0xFF; }
static void m_primary_hdr_sig (IMG *i) { PHdr (i)[0] = 'X'; }
static void m_primary_entries_byte (IMG *i) { Ent (i, 0)[5] ^= 0x01; }
static void m_backup_hdr_byte (IMG *i) { BHdr (i)[40] ^= 0xFF; }
static void m_backup_entries_byte (IMG *i) { BEnt (i, 1)[100] ^= 0x01; }
static void m_backup_missing (IMG *i) { memset (BHdr (i), 0, S); }
static void m_backup_not_last (IMG *i) { Put64 (PHdr (i) + 32, TOTAL - 2); Fix (i, 1); }
static void m_copies_differ (IMG *i) { BEnt (i, 0)[56] ^= 0x01; Fix (i, 0); }          /* both valid, entries differ */
static void m_guid_differs (IMG *i) { BHdr (i)[60] ^= 0x01; Fix (i, 1); }
static void m_mbr_sig (IMG *i) { i->B[510] = 0; }
static void m_mbr_hybrid (IMG *i) { i->B[446 + 16 + 4] = 0x07; }
static void m_mbr_hybrid_data (IMG *i) { i->B[446 + 16 + 8] = 1; }
static void m_mbr_not_ee (IMG *i) { i->B[450] = 0x07; }
static void m_mbr_start0 (IMG *i) { Put32 (i->B + 454, 0); }
static void m_mbr_size (IMG *i) { Put32 (i->B + 458, 100); }
static void m_mbr_size_max (IMG *i) { Put32 (i->B + 458, 0xFFFFFFFFu); }
static void m_dup_guid (IMG *i) { memcpy (Ent (i, 2) + 16, Ent (i, 0) + 16, 16); Fix (i, 1); }
static void m_zero_guid (IMG *i) { memset (Ent (i, 0) + 16, 0, 16); Fix (i, 1); }
static void m_unused_dirty (IMG *i) { Ent (i, 7)[127] = 1; Fix (i, 1); }
static void m_unused_name (IMG *i) { Ent (i, 7)[60] = 'x'; Fix (i, 1); }
static void m_gap_ok (IMG *i) { memcpy (Ent (i, 9), Ent (i, 2), 128); memset (Ent (i, 2), 0, 128); Fix (i, 1); }   /* a gap is legal */
static void m_out_of_range (IMG *i) { Put64 (Ent (i, 2) + 40, LASTU + 1); Fix (i, 1); }
static void m_before_first (IMG *i) { Put64 (Ent (i, 0) + 32, 33); Fix (i, 1); }
static void m_overlap (IMG *i) { Put64 (Ent (i, 0) + 40, TAG0); Fix (i, 1); }
static void m_end_before_start (IMG *i) { Put64 (Ent (i, 2) + 40, SCR0 - 1); Fix (i, 1); }
static void m_ent_count (IMG *i) { Put32 (PHdr (i) + 80, 127); Fix (i, 1); }
static void m_ent_overlap_usable (IMG *i) { Put64 (PHdr (i) + 72, 40); Fix (i, 1); }
static void m_ent_wrap (IMG *i) { Put64 (PHdr (i) + 72, 0xFFFFFFFFFFFFFFF6ull); Fix (i, 1); }
static void m_ent_wrap_backup (IMG *i) { Put64 (BHdr (i) + 72, 0xFFFFFFFFFFFFFFF6ull); Fix (i, 1); }
static void m_ent_over_backup_hdr (IMG *i) { Put64 (BHdr (i) + 72, TOTAL - 20); Fix (i, 1); }
static void m_backup_alt (IMG *i) { Put64 (BHdr (i) + 32, 2); Fix (i, 1); }
static void m_shared_entries (IMG *i) { Put64 (BHdr (i) + 72, 2); Fix (i, 1); }
static void m_hdr_size (IMG *i) { Put32 (PHdr (i) + 12, 96); Fix (i, 1); }
static void m_last_beyond (IMG *i) { Put64 (PHdr (i) + 48, TOTAL); Put64 (BHdr (i) + 48, TOTAL); Fix (i, 1); }
static void m_scratch_esp (IMG *i) { memcpy (Ent (i, 2), T_ESP, 16); Fix (i, 1); }
static void m_data_msr (IMG *i) { memcpy (Ent (i, 0), T_MSR, 16); Fix (i, 1); }
static void m_data_rec (IMG *i) { memcpy (Ent (i, 0), T_REC, 16); Fix (i, 1); }
static void m_data_one_bit (IMG *i) { Ent (i, 0)[0] ^= 0x80; Fix (i, 1); }
static void m_foreign_and_untagged (IMG *i) { memcpy (Ent (i, 0), T_APFS, 16); memset (Ent (i, 1), 0, 128); Fix (i, 1); }
static void m_foreign_and_damaged (IMG *i) { memcpy (Ent (i, 0), T_APFS, 16); Fix (i, 1); PHdr (i)[40] ^= 1; }

static const CASE kCases[] = {
  { "APFS partition with a valid tag (foreign wins)", m_apfs_valid_tag, DiskForeign },   /* first: the design's first test */
  { "valid scratch image", m_none, DiskApproved },
  { "Linux partition with a valid tag", m_linux, DiskForeign },
  { "exFAT/basic data with a valid tag (same type as NTFS)", m_exfat_is_basic, DiskApproved },
  { "untagged NTFS (data only)", m_ntfs_untagged, DiskUntagged },
  { "zero partitions", m_zero_parts, DiskUntagged },
  { "two tag partitions", m_two_tags, DiskUntagged },
  { "no tag partition", m_no_tag, DiskUntagged },
  { "tag names another disk", m_tag_other_disk, DiskUntagged },
  { "tag GUID in lower case", m_tag_lower, DiskUntagged },
  { "tag line followed by a newline", m_tag_newline, DiskUntagged },
  { "tag partition one sector short", m_tag_size_short, DiskUntagged },
  { "tag partition one sector long", m_tag_size_long, DiskUntagged },
  { "primary header byte changed", m_primary_hdr_byte, DiskUnreadable },
  { "primary header signature", m_primary_hdr_sig, DiskUnreadable },
  { "primary entries byte changed", m_primary_entries_byte, DiskUnreadable },
  { "backup header byte changed", m_backup_hdr_byte, DiskUnreadable },
  { "backup entries byte changed", m_backup_entries_byte, DiskUnreadable },
  { "backup header missing", m_backup_missing, DiskUnreadable },
  { "backup not at the last LBA", m_backup_not_last, DiskUnreadable },
  { "copies valid but different entries", m_copies_differ, DiskUnreadable },
  { "copies valid but different disk GUID", m_guid_differs, DiskUnreadable },
  { "MBR signature missing", m_mbr_sig, DiskUnreadable },
  { "hybrid MBR (second entry typed)", m_mbr_hybrid, DiskUnreadable },
  { "hybrid MBR (second entry has data)", m_mbr_hybrid_data, DiskUnreadable },
  { "MBR entry 0 not 0xEE", m_mbr_not_ee, DiskUnreadable },
  { "MBR start LBA 0", m_mbr_start0, DiskUnreadable },
  { "MBR size wrong", m_mbr_size, DiskUnreadable },
  { "MBR size 0xFFFFFFFF on a small disk", m_mbr_size_max, DiskUnreadable },
  { "duplicate partition GUIDs", m_dup_guid, DiskUnreadable },
  { "zero partition GUID", m_zero_guid, DiskUnreadable },
  { "unused entry holds data (last byte)", m_unused_dirty, DiskUnreadable },
  { "unused entry holds data (name)", m_unused_name, DiskUnreadable },
  { "gap in the entry array is legal", m_gap_ok, DiskApproved },
  { "partition past the usable range", m_out_of_range, DiskUnreadable },
  { "partition before the usable range", m_before_first, DiskUnreadable },
  { "overlapping partitions", m_overlap, DiskUnreadable },
  { "partition end before start", m_end_before_start, DiskUnreadable },
  { "entry count 127", m_ent_count, DiskUnreadable },
  { "entry array inside the usable area", m_ent_overlap_usable, DiskUnreadable },
  { "entry LBA 2^64-10 (sum would wrap)", m_ent_wrap, DiskUnreadable },
  { "backup entry LBA 2^64-10", m_ent_wrap_backup, DiskUnreadable },
  { "entry array over the backup header LBA", m_ent_over_backup_hdr, DiskUnreadable },
  { "backup header AlternateLBA not 1", m_backup_alt, DiskUnreadable },
  { "backup shares the primary entry array", m_shared_entries, DiskUnreadable },
  { "header size 96", m_hdr_size, DiskUnreadable },
  { "last usable LBA beyond the disk", m_last_beyond, DiskUnreadable },
  { "ESP as the scratch type", m_scratch_esp, DiskApproved },
  { "MSR in the data slot", m_data_msr, DiskApproved },
  { "recovery in the data slot", m_data_rec, DiskApproved },
  { "type GUID one bit off an allowed one", m_data_one_bit, DiskForeign },
  { "foreign beats untagged", m_foreign_and_untagged, DiskForeign },
  { "unreadable beats foreign", m_foreign_and_damaged, DiskUnreadable },
};

int main (void)
{
  IMG                  base, c;
  size_t               n;
  WATARI_DISK_REASON   r;
  long                 calls, k;
  WATARI_DISK_VERDICT  v;
  int                  i, b;

  Build (&base);

  for (n = 0; n < sizeof kCases / sizeof kCases[0]; n++) {
    c = Copy (&base);
    kCases[n].M (&c);
    v = Run (&c, -1, &r, NULL);
    CHECK (v == kCases[n].Want, "%s: got %s (%s), want %s", kCases[n].Name, WatariDiskVerdictName (v), WatariDiskReasonName (r),
           WatariDiskVerdictName (kCases[n].Want));
    CHECK ((v == DiskApproved) == (r == WdcOk), "%s: reason %s does not match verdict", kCases[n].Name, WatariDiskReasonName (r));
    free (c.B);
  }

  /* every single-byte change of the tag sector, two values each: refused */
  for (i = 0; i < S; i++) {
    for (b = 0; b < 2; b++) {
      unsigned char old = TagSec (&base)[i];

      c = Copy (&base);
      TagSec (&c)[i] = b ? (old != 0xFF ? 0xFF : 0) : (unsigned char)(old ^ 1);
      v = Run (&c, -1, &r, NULL);
      CHECK (v == DiskUntagged, "tag byte %d (%d) gave %s", i, b, WatariDiskVerdictName (v));
      free (c.B);
    }
  }

  /* the read count of an approved disk, then a failure of every single read gives Unreadable */
  v = Run (&base, -1, &r, &calls);
  CHECK (v == DiskApproved && calls > 100, "approved image: %ld reads", calls);
  for (k = 0; k < calls; k++) {
    v = Run (&base, k, &r, NULL);
    CHECK (v == DiskUnreadable && r == WdcReadError, "read %ld failing gave %s (%s)", k, WatariDiskVerdictName (v), WatariDiskReasonName (r));
  }

  /* short disk: the image is truncated but the caller claims the full size: reads past the end fail */
  c       = base;
  c.Total = TOTAL - 1;       /* backing store lacks the backup header */
  {
    FAKE f = { &c, 0, -1, TOTAL, 0 };

    v = WatariDiskClassify (FakeRead, &f, TOTAL, 512, &gWork, &r);
    CHECK (v == DiskUnreadable, "truncated backing: %s", WatariDiskVerdictName (v));
  }

  /* the disk is smaller than its table claims (backup at the old last LBA, new disk shorter): unreadable */
  c       = base;
  {
    FAKE f = { &c, 0, -1, TOTAL, 0 };

    v = WatariDiskClassify (FakeRead, &f, TOTAL - 8, 512, &gWork, &r);
    CHECK (v == DiskUnreadable, "disk shorter than the table: %s", WatariDiskVerdictName (v));
  }

  /* zero-size and tiny disks, wrong block size, no callback */
  {
    FAKE f = { &base, 0, -1, TOTAL, 0 };
    unsigned long long sizes[] = { 0, 1, 2, 34, 69 };

    for (n = 0; n < sizeof sizes / sizeof sizes[0]; n++) {
      f.Calls = 0;
      v       = WatariDiskClassify (FakeRead, &f, sizes[n], 512, &gWork, &r);
      CHECK (v == DiskUnreadable && r == WdcBadGeometry && f.Calls == 0, "total %llu: %s", sizes[n], WatariDiskVerdictName (v));
    }

    v = WatariDiskClassify (FakeRead, &f, TOTAL, 4096, &gWork, &r);
    CHECK (v == DiskUnreadable && r == WdcBadGeometry, "4096-byte blocks");
    v = WatariDiskClassify (NULL, &f, TOTAL, 512, &gWork, &r);
    CHECK (v == DiskUnreadable, "no callback");
    v = WatariDiskClassify (FakeRead, &f, TOTAL, 512, &gWork, NULL);
    CHECK (v == DiskApproved, "Reason may be NULL");
  }

  /* the disk holding all zeros, and random-looking garbage */
  c = Copy (&base);
  memset (c.B, 0, (size_t)c.Total * S);
  CHECK (Run (&c, -1, &r, NULL) == DiskUnreadable, "blank disk is unreadable (not a Watari disk)");
  for (i = 0; i < (int)(c.Total * S); i++) {
    c.B[i] = (unsigned char)(i * 2654435761u >> 13);
  }

  CHECK (Run (&c, -1, &r, NULL) == DiskUnreadable, "garbage disk");
  free (c.B);

  printf ("%d checks, %d failed\n", gRun, gFail);
  free (base.B);
  return gFail != 0;
}
