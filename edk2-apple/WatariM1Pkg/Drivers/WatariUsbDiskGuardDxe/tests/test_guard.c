/* SPDX-License-Identifier: MIT
   Host tests of the disk guard core (U-32b). The device is a FAKE: a memory copy of a regular-file image with a write log.
   Nothing here touches a real device. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariUsbGuardCore.h"

static int  gFail, gChecks;
#define CHECK(c) do { gChecks++; if (!(c)) { gFail++; printf ("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define MAXLOG 64
typedef struct {
  unsigned char  *Data;
  WDC_U64        Total;
  int            Writes;          /* write log: every write that reached the device */
  WDC_U64        WLba[MAXLOG];
  WDC_U32        WCount[MAXLOG];
  int            Reads, OobReads; /* out-of-range reads (the guard must never issue one) */
  int            FailReadLba;     /* -1 none; else reads touching this LBA fail */
  int            FailWrite;
} FAKE;

static unsigned char *Load (const char *Dir, const char *Name, WDC_U64 *Total)
{
  char           P[1024];
  FILE           *F;
  long           Sz;
  unsigned char  *B;

  snprintf (P, sizeof P, "%s/%s", Dir, Name);
  F = fopen (P, "rb");
  if (F == NULL) { printf ("cannot open %s\n", P); exit (2); }
  fseek (F, 0, SEEK_END); Sz = ftell (F); rewind (F);
  B = malloc ((size_t)Sz);
  if (fread (B, 1, (size_t)Sz, F) != (size_t)Sz) { exit (2); }
  fclose (F);
  *Total = (WDC_U64)Sz / 512;
  return B;
}

static void FakeOpen (FAKE *D, const char *Dir, const char *Name)
{
  memset (D, 0, sizeof *D);
  D->Data = Load (Dir, Name, &D->Total);
  D->FailReadLba = -1;
}

static int FRead (void *C, WDC_U64 Lba, WDC_U32 Count, void *Buf)
{
  FAKE  *D = (FAKE *)C;

  D->Reads++;
  if (Lba > D->Total || (WDC_U64)Count > D->Total - Lba) { D->OobReads++; return 1; }
  if (D->FailReadLba >= 0 && (WDC_U64)D->FailReadLba >= Lba && (WDC_U64)D->FailReadLba < Lba + Count) { return 1; }
  memcpy (Buf, D->Data + Lba * 512, (size_t)Count * 512);
  return 0;
}

static int FWrite (void *C, WDC_U64 Lba, WDC_U32 Count, const void *Buf)
{
  FAKE  *D = (FAKE *)C;

  if (D->Writes < MAXLOG) { D->WLba[D->Writes] = Lba; D->WCount[D->Writes] = Count; }
  D->Writes++;
  if (D->FailWrite) { return 1; }
  memcpy (D->Data + Lba * 512, Buf, (size_t)Count * 512);
  return 0;
}

/* approval callbacks */
static int  ApproveYes (void *C, const WGC_IDENT *I) { (void)C; (void)I; return 1; }   /* a hostile or broken guard */
static int  ApproveGuard (void *C, const WGC_IDENT *I) { return WgcGuardIsApproved ((const WGC_GUARD *)C, I); }
static void RevokeGuard (void *C, const WGC_IDENT *I) { WgcGuardRevoke ((WGC_GUARD *)C, I); }

static WDC_WORK  gWork;
static const WDC_U8  PathA[] = { 1, 2, 3, 4, 5, 6, 7 };
static const WDC_U8  PathB[] = { 1, 2, 3, 4, 5, 6, 8 };
static unsigned char Block[512 * 2];

/* one device + unit + guard, wired as the DXE does */
typedef struct {
  FAKE       Dev;
  WGC_UNIT   Unit;
  WGC_GUARD  G;
} RIG;

static void RigOpen (RIG *R, const char *Dir, const char *Img)
{
  FakeOpen (&R->Dev, Dir, Img);
  WgcGuardInit (&R->G);
  WgcUnitInit (&R->Unit, FRead, FWrite, &R->Dev, R->Dev.Total, 512, PathA, sizeof PathA, ApproveGuard, RevokeGuard, &R->G, &gWork);
}

static void Report (RIG *R, WDC_U64 Key)
{
  WgcGuardInterface (&R->G, Key, 0, WgcIfMass);
  WgcGuardUnit (&R->G, Key, R->Unit.Verdict, R->Unit.IdentValid ? &R->Unit.Ident : NULL);
}

static WGC_WRITE_STATUS TryWrite (RIG *R, WDC_U64 Lba)
{
  memset (Block, 0xA5, sizeof Block);
  return WgcUnitWrite (&R->Unit, R->Dev.Total, 512, Lba, 2, Block);
}

static void Free (RIG *R) { free (R->Dev.Data); }

/* ---- tests ---- */

static void t_no_write_before_approval (const char *Dir)
{
  RIG  R;

  RigOpen (&R, Dir, "good.img");
  CHECK (R.Unit.Verdict == DiskApproved);
  CHECK (WgcUnitMayExpose (&R.Unit));
  CHECK (R.Dev.Writes == 0);                    /* classification only read */
  CHECK (R.Dev.OobReads == 0);
  CHECK (R.G.State == WgcCollecting);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected);   /* nothing reported yet */
  Report (&R, 1);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected);   /* reported but not decided */
  CHECK (WgcGuardDecide (&R.G, 0) == WgcCollecting); /* not settled */
  CHECK (TryWrite (&R, 100) == WgcWriteProtected);
  CHECK (R.Dev.Writes == 0);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  CHECK (TryWrite (&R, 100) == WgcWriteOk);
  CHECK (R.Dev.Writes == 1 && R.Dev.WLba[0] == 100 && R.Dev.WCount[0] == 2);
  CHECK (R.Dev.Data[100 * 512] == 0xA5 && R.Dev.Data[101 * 512 + 511] == 0xA5);
  /* range */
  CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total, 512, R.Dev.Total - 1, 2, Block) == WgcWriteBadRange);
  CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total, 512, 0xFFFFFFFFFFFFFFFFull, 1, Block) == WgcWriteBadRange);
  CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total, 512, 5, 0, Block) == WgcWriteBadRange);
  CHECK (R.Dev.Writes == 1);
  R.Dev.FailWrite = 1;
  CHECK (TryWrite (&R, 200) == WgcWriteDeviceError);
  CHECK (R.Dev.Writes == 2);
  CHECK (R.Dev.OobReads == 0);
  Free (&R);
}

static void t_refused_disks (const char *Dir)
{
  static const char  *Names[] = { "apfs.img", "untagged.img", "damaged_primary.img", "damaged_backup.img" };
  unsigned            I;
  RIG                 R;

  for (I = 0; I < sizeof Names / sizeof Names[0]; I++) {
    RigOpen (&R, Dir, Names[I]);
    CHECK (R.Unit.Verdict != DiskApproved);
    CHECK (!WgcUnitMayExpose (&R.Unit));
    Report (&R, 1);
    CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrUnitVerdict);
    CHECK (TryWrite (&R, 100) == WgcWriteProtected);
    /* a hostile guard that approves everything still cannot write to a refused unit */
    R.Unit.ApprovalFn = ApproveYes;
    CHECK (TryWrite (&R, 100) == WgcWriteProtected);
    CHECK (R.Dev.Writes == 0);
    CHECK (R.Dev.OobReads == 0);
    Free (&R);
  }
}

static void t_zero_two_late (const char *Dir)
{
  RIG  A, B, C;

  /* zero devices */
  RigOpen (&A, Dir, "good.img");
  CHECK (WgcGuardDecide (&A.G, 1) == WgcRefused && A.G.Reason == WgcrNoDevice);
  CHECK (!WgcGuardIsApproved (&A.G, &A.Unit.Ident));
  CHECK (TryWrite (&A, 100) == WgcWriteProtected && A.Dev.Writes == 0);
  CHECK (WgcGuardDecide (&A.G, 1) == WgcRefused);   /* latched */
  /* a device after a zero-device refusal does not undo it */
  Report (&A, 1);
  CHECK (A.G.State == WgcRefused && TryWrite (&A, 100) == WgcWriteProtected && A.Dev.Writes == 0);
  Free (&A);

  /* two devices: both approved on their own, the guard still approves neither */
  RigOpen (&A, Dir, "good.img");
  FakeOpen (&B.Dev, Dir, "good2.img");
  WgcUnitInit (&B.Unit, FRead, FWrite, &B.Dev, B.Dev.Total, 512, PathB, sizeof PathB, ApproveGuard, RevokeGuard, &A.G, &gWork);
  CHECK (A.Unit.Verdict == DiskApproved && B.Unit.Verdict == DiskApproved);
  Report (&A, 1);
  WgcGuardInterface (&A.G, 2, 0, WgcIfMass);
  WgcGuardUnit (&A.G, 2, B.Unit.Verdict, &B.Unit.Ident);
  CHECK (WgcGuardDecide (&A.G, 1) == WgcRefused && A.G.Reason == WgcrTooManyDevices);
  CHECK (TryWrite (&A, 100) == WgcWriteProtected);
  CHECK (WgcUnitWrite (&B.Unit, B.Dev.Total, 512, 100, 2, Block) == WgcWriteProtected);
  CHECK (A.Dev.Writes == 0 && B.Dev.Writes == 0);
  Free (&A); free (B.Dev.Data);

  /* a second device arriving before the settle time ends */
  RigOpen (&A, Dir, "good.img");
  Report (&A, 1);
  CHECK (WgcGuardDecide (&A.G, 0) == WgcCollecting);
  WgcGuardInterface (&A.G, 2, 0, WgcIfOther);
  CHECK (WgcGuardDecide (&A.G, 1) == WgcRefused);
  CHECK (TryWrite (&A, 100) == WgcWriteProtected && A.Dev.Writes == 0);
  Free (&A);

  /* the bus never settled: a latched refusal, also over an approved unit */
  RigOpen (&A, Dir, "good.img");
  Report (&A, 1);
  WgcGuardRefuse (&A.G, WgcrNotSettled);
  CHECK (WgcGuardDecide (&A.G, 1) == WgcRefused && A.G.Reason == WgcrNotSettled);
  CHECK (TryWrite (&A, 100) == WgcWriteProtected && A.Dev.Writes == 0);
  Free (&A);
  RigOpen (&A, Dir, "good.img");
  Report (&A, 1);
  WgcGuardDecide (&A.G, 1);
  WgcGuardRefuse (&A.G, WgcrNotSettled);
  CHECK (A.G.State == WgcRefused && TryWrite (&A, 100) == WgcWriteProtected && A.Dev.Writes == 0);
  Free (&A);

  /* five devices: table full */
  RigOpen (&A, Dir, "good.img");
  { WDC_U64 K; for (K = 1; K <= 5; K++) WgcGuardInterface (&A.G, K, 0, WgcIfMass); }
  CHECK (A.G.State == WgcRefused && A.G.Reason == WgcrTooManyDevices);
  Free (&A);

  /* late device after an approval: approval revoked, writes stop */
  RigOpen (&C, Dir, "good.img");
  Report (&C, 1);
  CHECK (WgcGuardDecide (&C.G, 1) == WgcApproved);
  CHECK (TryWrite (&C, 100) == WgcWriteOk && C.Dev.Writes == 1);
  WgcGuardInterface (&C.G, 9, 0, WgcIfMass);
  CHECK (C.G.State == WgcRefused && C.G.Reason == WgcrLateDevice);
  CHECK (!WgcGuardIsApproved (&C.G, &C.Unit.Ident));
  CHECK (TryWrite (&C, 100) == WgcWriteProtected && C.Dev.Writes == 1);
  Free (&C);

  /* late interface on the known device, late unit, removal */
  RigOpen (&C, Dir, "good.img");
  Report (&C, 1);
  WgcGuardDecide (&C.G, 1);
  WgcGuardInterface (&C.G, 1, 0, WgcIfMass);        /* the same interface again: harmless */
  CHECK (C.G.State == WgcApproved);
  WgcGuardInterface (&C.G, 1, 1, WgcIfMass);
  CHECK (C.G.State == WgcRefused && C.G.Reason == WgcrLateDevice);
  Free (&C);

  RigOpen (&C, Dir, "good.img");
  Report (&C, 1);
  WgcGuardDecide (&C.G, 1);
  WgcGuardUnit (&C.G, 1, DiskApproved, &C.Unit.Ident);   /* a second unit after the decision */
  CHECK (C.G.State == WgcRefused);
  CHECK (TryWrite (&C, 100) == WgcWriteProtected && C.Dev.Writes == 0);
  Free (&C);

  RigOpen (&C, Dir, "good.img");
  Report (&C, 1);
  { WDC_U64 K[1] = { 1 };
    WgcGuardPrune (&C.G, K, 1);
    CHECK (C.G.State == WgcCollecting);
    WgcGuardDecide (&C.G, 1);
    CHECK (C.G.State == WgcApproved);
    WgcGuardPrune (&C.G, K, 1);
    CHECK (C.G.State == WgcApproved);
    WgcGuardPrune (&C.G, K, 0);
    CHECK (C.G.State == WgcRefused && C.G.Reason == WgcrDeviceRemoved); }
  CHECK (TryWrite (&C, 100) == WgcWriteProtected && C.Dev.Writes == 0);
  Free (&C);
}

static void t_shapes (const char *Dir)
{
  RIG  R;

  /* a hub alone, a hub plus the disk, a composite device, no unit, two units, two mass interfaces */
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterface (&R.G, 1, 0, WgcIfHub);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrHub);
  Free (&R);

  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardInterface (&R.G, 1, 1, WgcIfOther);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNotMassStorage);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 0);
  Free (&R);

  RigOpen (&R, Dir, "good.img");
  WgcGuardInterface (&R.G, 1, 0, WgcIfMass);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNoUnit);
  Free (&R);

  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardUnit (&R.G, 1, DiskApproved, &R.Unit.Ident);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyUnits);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 0);
  Free (&R);

  /* U-39: a declined LUN reported again is one unit; a second LUN, or another answer for the same LUN, is not */
  {
    static const WDC_U8  P[4] = { 1, 2, 3, 4 };

    RigOpen (&R, Dir, "good.img");
    WgcGuardInterfaceP (&R.G, 1, P, 4, 0, WgcIfMass);
    WgcGuardUnitLun (&R.G, 1, P, 4, 0, DiskUnreadable, 0);
    WgcGuardUnitLun (&R.G, 1, P, 4, 0, DiskUnreadable, 0);
    CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrUnitVerdict);
    Free (&R);

    RigOpen (&R, Dir, "good.img");
    WgcGuardInterfaceP (&R.G, 1, P, 4, 0, WgcIfMass);
    WgcGuardUnitLun (&R.G, 1, P, 4, 0, DiskUnreadable, 0);
    WgcGuardUnitLun (&R.G, 1, P, 4, 1, DiskUnreadable, 0);
    CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyUnits);
    Free (&R);

    RigOpen (&R, Dir, "good.img");
    WgcGuardInterfaceP (&R.G, 1, P, 4, 0, WgcIfMass);
    Report (&R, 2);   /* only to fill R.Unit.Ident; key 2 is pruned below */
    { const WDC_U64 K = 1; WgcGuardPrune (&R.G, &K, 1); }
    WgcGuardUnitLun (&R.G, 1, P, 4, 0, DiskUnreadable, 0);
    WgcGuardUnitLun (&R.G, 1, P, 4, 0, DiskApproved, &R.Unit.Ident);
    CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyUnits);
    Free (&R);
  }

  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardInterface (&R.G, 1, 1, WgcIfMass);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNotMassStorage);
  Free (&R);

  /* interface number beyond the masks counts as foreign */
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardInterface (&R.G, 1, 200, WgcIfMass);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused);
  Free (&R);

  /* an approved unit reported without an identity cannot be approved */
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterface (&R.G, 1, 0, WgcIfMass);
  WgcGuardUnit (&R.G, 1, DiskApproved, NULL);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused);
  Free (&R);

  /* the verdict reaches the panel names */
  CHECK (strcmp (WgcReasonName (WgcrTooManyDevices), "?") != 0 && strcmp (WgcStateName (WgcRefused), "refused") == 0);
}

static void t_identity (const char *Dir)
{
  RIG        R, Other;
  WGC_IDENT  I;

  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardDecide (&R.G, 1);
  CHECK (WgcGuardIsApproved (&R.G, &R.Unit.Ident));
  I = R.Unit.Ident; I.TotalLba++;          CHECK (!WgcGuardIsApproved (&R.G, &I));
  I = R.Unit.Ident; I.DiskGuid[3] ^= 1;    CHECK (!WgcGuardIsApproved (&R.G, &I));
  I = R.Unit.Ident; I.Path[6] ^= 1;        CHECK (!WgcGuardIsApproved (&R.G, &I));
  I = R.Unit.Ident; I.PathLen--;           CHECK (!WgcGuardIsApproved (&R.G, &I));
  CHECK (!WgcGuardIsApproved (&R.G, NULL));
  CHECK (R.Unit.Ident.TotalLba == R.Dev.Total && R.Unit.Ident.PathLen == sizeof PathA);
  /* the GUID is the one in the primary header */
  CHECK (memcmp (R.Unit.Ident.DiskGuid, R.Dev.Data + 512 + 56, 16) == 0);

  /* the same image under another path is another identity */
  FakeOpen (&Other.Dev, Dir, "good.img");
  WgcUnitInit (&Other.Unit, FRead, FWrite, &Other.Dev, Other.Dev.Total, 512, PathB, sizeof PathB, ApproveGuard, RevokeGuard, &R.G, &gWork);
  CHECK (Other.Unit.Verdict == DiskApproved && !WgcGuardIsApproved (&R.G, &Other.Unit.Ident));
  CHECK (WgcUnitWrite (&Other.Unit, Other.Dev.Total, 512, 100, 2, Block) == WgcWriteProtected && Other.Dev.Writes == 0);
  free (Other.Dev.Data);

  /* the size reported by the device changes: invalidated, guard revoked, and it stays so */
  CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total + 1, 512, 100, 2, Block) == WgcWriteProtected);
  CHECK (R.Unit.Invalidated && !WgcUnitMayExpose (&R.Unit));
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrDeviceChanged);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 0);
  Free (&R);

  /* the disk is swapped for another of the same size (other GUID): caught at the next write, latched */
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardDecide (&R.G, 1);
  CHECK (TryWrite (&R, 100) == WgcWriteOk && R.Dev.Writes == 1);
  { WDC_U64 T; unsigned char *G2 = Load (Dir, "good2.img", &T);
    unsigned char *Old = R.Dev.Data;
    R.Dev.Data = G2;
    CHECK (TryWrite (&R, 100) == WgcWriteProtected);
    CHECK (R.Dev.Writes == 1 && R.Unit.Invalidated && R.G.State == WgcRefused);
    R.Dev.Data = Old;                       /* swapping back does not restore the approval */
    CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 1);
    free (G2); }
  Free (&R);

  /* a failed GUID re-read refuses the write but changes nothing else */
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardDecide (&R.G, 1);
  R.Dev.FailReadLba = 1;
  CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 0);
  R.Dev.FailReadLba = -1;
  CHECK (TryWrite (&R, 100) == WgcWriteOk && R.Dev.Writes == 1);
  Free (&R);
}

static void t_block_size_and_path (const char *Dir)
{
  RIG  R;
  WDC_U64 K = 1;
  static const WDC_U8 P1[] = { 1, 2, 3 }, P2[] = { 1, 2, 4 };

  /* same LBA count, other block size: protected, invalidated, guard revoked, nothing read or written */
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardDecide (&R.G, 1);
  { int Reads = R.Dev.Reads;
    CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total, 4096, 100, 2, Block) == WgcWriteProtected);
    CHECK (R.Dev.Reads == Reads); }
  CHECK (R.Unit.Invalidated && R.G.State == WgcRefused && R.G.Reason == WgcrDeviceChanged);
  CHECK (TryWrite (&R, 100) == WgcWriteProtected && R.Dev.Writes == 0);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  WgcGuardDecide (&R.G, 1);
  CHECK (WgcUnitWrite (&R.Unit, R.Dev.Total, 0, 100, 2, Block) == WgcWriteProtected && R.Dev.Writes == 0);
  Free (&R);

  /* key collision: same key, other path bytes; and malformed path arguments */
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterfaceP (&R.G, K, P1, 3, 0, WgcIfMass);
  WgcGuardInterfaceP (&R.G, K, P1, 3, 0, WgcIfMass);
  CHECK (R.G.State == WgcCollecting);
  WgcGuardInterfaceP (&R.G, K, P2, 3, 0, WgcIfMass);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrKeyCollision);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterfaceP (&R.G, K, P1, 3, 0, WgcIfMass);
  WgcGuardUnitP (&R.G, K, P2, 3, DiskApproved, &R.Unit.Ident);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrKeyCollision);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterfaceP (&R.G, K, NULL, 5, 0, WgcIfMass);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrMalformedPath);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterfaceP (&R.G, K, P1, WGC_PATH_MAX + 1, 0, WgcIfMass);
  CHECK (R.G.State == WgcRefused);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterfaceP (&R.G, K, P1, 3, 0, WgcIfMass);
  WgcGuardUnitP (&R.G, K, P1, 3, DiskApproved, &R.Unit.Ident);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  Free (&R);
}

static void t_init_args (const char *Dir)
{
  FAKE      D;
  WGC_UNIT  U;
  WDC_U8    Long[WGC_PATH_MAX + 1] = { 0 };

  FakeOpen (&D, Dir, "good.img");
  CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, WGC_PATH_MAX + 1, ApproveYes, NULL, NULL, &gWork) != DiskApproved);
  CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, WGC_PATH_MAX, ApproveYes, NULL, NULL, &gWork) == DiskApproved);
  CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, NULL, 4, ApproveYes, NULL, NULL, &gWork) != DiskApproved);
  CHECK (WgcUnitInit (&U, NULL, FWrite, &D, D.Total, 512, Long, 1, ApproveYes, NULL, NULL, &gWork) != DiskApproved);
  CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 4096, Long, 1, ApproveYes, NULL, NULL, &gWork) != DiskApproved);
  CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, 1, ApproveYes, NULL, NULL, NULL) != DiskApproved);
  /* a unit without a write callback or without an approval callback never writes */
  WgcUnitInit (&U, FRead, NULL, &D, D.Total, 512, Long, 1, ApproveYes, NULL, NULL, &gWork);
  CHECK (WgcUnitWrite (&U, D.Total, 512, 100, 1, Block) == WgcWriteProtected);
  WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, 1, NULL, NULL, NULL, &gWork);
  CHECK (WgcUnitWrite (&U, D.Total, 512, 100, 1, Block) == WgcWriteProtected);
  CHECK (D.Writes == 0 && D.OobReads == 0);
  /* read faults in classification: never approved */
  { int L; int Bad = 0;
    for (L = 0; L < 40; L++) {
      D.FailReadLba = L;
      if (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, 1, ApproveYes, NULL, NULL, &gWork) == DiskApproved && L <= 1) { Bad++; }
    }
    CHECK (Bad == 0);
    D.FailReadLba = (int)(D.Total - 1);
    CHECK (WgcUnitInit (&U, FRead, FWrite, &D, D.Total, 512, Long, 1, ApproveYes, NULL, NULL, &gWork) != DiskApproved); }
  CHECK (D.Writes == 0 && D.OobReads == 0);
  free (D.Data);
}

/* The --usb-hubs setting: hubs are passed over, and nothing else gets easier. Keys 100+ are hubs. */
static void t_hubs (const char *Dir)
{
  RIG      R;
  WDC_U64  K;

#define HUBBED()                                                                          \
  RigOpen (&R, Dir, "good.img");                                                          \
  WgcGuardAllowHubs (&R.G);                                                               \
  for (K = 101; K <= 104; K++) { WgcGuardInterface (&R.G, K, 0, WgcIfHub); }

  /* off by default: the same census refuses */
  RigOpen (&R, Dir, "good.img");
  CHECK (R.G.AllowHubs == 0);
  WgcGuardInterface (&R.G, 101, 0, WgcIfHub);
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused);
  Free (&R);

  /* four hub devices and the tagged disk */
  HUBBED ();
  CHECK (!WgcGuardHasCandidate (&R.G));
  Report (&R, 1);
  CHECK (WgcGuardHasCandidate (&R.G));
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  CHECK (TryWrite (&R, 100) == WgcWriteOk);
  WgcGuardInterface (&R.G, 101, 0, WgcIfHub);             /* seen again: nothing new */
  CHECK (R.G.State == WgcApproved);
  WgcGuardInterface (&R.G, 2, 0, WgcIfMass);              /* a late stick */
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrLateDevice && TryWrite (&R, 101) == WgcWriteProtected);
  Free (&R);

  /* a late hub revokes too */
  HUBBED ();
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  WgcGuardInterface (&R.G, 120, 0, WgcIfHub);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrLateDevice);
  Free (&R);

  /* only hubs: no disk */
  HUBBED ();
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNoDevice);
  Free (&R);

  /* a second stick, and a keyboard or mouse receiver, on the hub */
  HUBBED ();
  Report (&R, 1);
  WgcGuardInterface (&R.G, 2, 0, WgcIfMass);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyDevices);
  Free (&R);
  HUBBED ();
  Report (&R, 1);
  WgcGuardInterface (&R.G, 2, 0, WgcIfOther);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyDevices);
  Free (&R);

  /* the other class alone, and a device that is a hub and something else */
  HUBBED ();
  WgcGuardInterface (&R.G, 2, 0, WgcIfOther);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNotMassStorage);
  Free (&R);
  HUBBED ();
  Report (&R, 1);
  WgcGuardInterface (&R.G, 1, 1, WgcIfHub);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrHub);
  Free (&R);

  /* a hub that goes away after the approval revokes */
  HUBBED ();
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  { WDC_U64 Keys[] = { 1, 101, 102, 103 }; WgcGuardPrune (&R.G, Keys, 4); }
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrDeviceRemoved);
  Free (&R);

  /* the table is still bounded */
  RigOpen (&R, Dir, "good.img");
  WgcGuardAllowHubs (&R.G);
  for (K = 1; K <= WGC_MAX_HUBBED + 1; K++) { WgcGuardInterface (&R.G, K, 0, WgcIfHub); }
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrTooManyDevices);
  Free (&R);
#undef HUBBED
}

/* A USB-C billboard next to the hubs (the owner's adapter): passed over only with the setting, only while it is nothing else. */
static void t_billboard (const char *Dir)
{
  RIG      R;
  WDC_U64  K;

  /* default build: refused, with the disk and alone */
  RigOpen (&R, Dir, "good.img");
  WgcGuardInterface (&R.G, 200, 0, WgcIfBillboard);
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyDevices);
  Free (&R);
  RigOpen (&R, Dir, "good.img");
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  WgcGuardInterface (&R.G, 200, 0, WgcIfBillboard);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrLateDevice);
  Free (&R);

#define ADAPTER()                                                                         \
  RigOpen (&R, Dir, "good.img");                                                          \
  WgcGuardAllowHubs (&R.G);                                                               \
  WgcGuardInterface (&R.G, 101, 0, WgcIfHub);                                             \
  WgcGuardInterface (&R.G, 102, 0, WgcIfHub);                                             \
  WgcGuardInterface (&R.G, 200, 0, WgcIfBillboard)

  /* the census of 2026-12-29 on the M1: two hubs, a billboard, the stick */
  ADAPTER ();
  CHECK (!WgcGuardHasCandidate (&R.G));
  Report (&R, 1);
  CHECK (WgcGuardHasCandidate (&R.G));
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved && TryWrite (&R, 100) == WgcWriteOk);
  /* it goes, comes back, and another one comes: still approved */
  { WDC_U64 Keys[] = { 1, 101, 102 }; WgcGuardPrune (&R.G, Keys, 3); }
  CHECK (R.G.State == WgcApproved);
  WgcGuardInterface (&R.G, 200, 0, WgcIfBillboard);
  WgcGuardInterface (&R.G, 201, 0, WgcIfBillboard);
  CHECK (R.G.State == WgcApproved && TryWrite (&R, 101) == WgcWriteOk);
  /* the same device turns out to be something else: revoked */
  WgcGuardInterface (&R.G, 201, 1, WgcIfMass);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrLateDevice && TryWrite (&R, 102) == WgcWriteProtected);
  Free (&R);

  /* the disk or a hub leaving still revokes */
  ADAPTER ();
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  { WDC_U64 Keys[] = { 1, 101, 200 }; WgcGuardPrune (&R.G, Keys, 3); }
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrDeviceRemoved);
  Free (&R);

  /* a billboard with a second face, before the decision: hub, other class, mass storage, a disk unit */
  for (K = 0; K < 3; K++) {
    ADAPTER ();
    Report (&R, 1);
    WgcGuardInterface (&R.G, 200, 1, K == 0 ? WgcIfHub : K == 1 ? WgcIfOther : WgcIfMass);
    CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrTooManyDevices);
    Free (&R);
  }

  ADAPTER ();
  Report (&R, 1);
  WgcGuardUnit (&R.G, 200, DiskUntagged, 0);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused);
  Free (&R);

  /* a stick that also shows a billboard interface is not a plain stick */
  ADAPTER ();
  Report (&R, 1);
  WgcGuardInterface (&R.G, 1, 1, WgcIfBillboard);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNotMassStorage);
  Free (&R);

  /* only hubs and a billboard: no disk; a refusal stays a refusal */
  ADAPTER ();
  CHECK (WgcGuardDecide (&R.G, 1) == WgcRefused && R.G.Reason == WgcrNoDevice);
  WgcGuardInterface (&R.G, 202, 0, WgcIfBillboard);
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrNoDevice);
  Free (&R);

  /* late billboards cannot overflow the table quietly */
  ADAPTER ();
  Report (&R, 1);
  CHECK (WgcGuardDecide (&R.G, 1) == WgcApproved);
  for (K = 300; K < 300 + WGC_MAX_HUBBED; K++) { WgcGuardInterface (&R.G, K, 0, WgcIfBillboard); }
  CHECK (R.G.State == WgcRefused && R.G.Reason == WgcrTooManyDevices);
  Free (&R);
#undef ADAPTER
}

int main (int Argc, char **Argv)
{
  const char  *Dir = Argc > 1 ? Argv[1] : "build/fx";

  t_no_write_before_approval (Dir);
  t_refused_disks (Dir);
  t_zero_two_late (Dir);
  t_shapes (Dir);
  t_identity (Dir);
  t_block_size_and_path (Dir);
  t_init_args (Dir);
  t_hubs (Dir);
  t_billboard (Dir);
  printf ("%d checks, %d failed\n", gChecks, gFail);
  return gFail ? 1 : 0;
}
