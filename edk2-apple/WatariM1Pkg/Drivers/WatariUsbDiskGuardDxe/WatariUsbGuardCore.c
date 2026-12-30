/** @file
  Watari Boot, watari-usb U-32b: the disk guard decision core (see WatariUsbGuardCore.h).

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#include "WatariUsbGuardCore.h"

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

static void Clear (void *P, WDC_U32 N)
{
  WDC_U8   *B = (WDC_U8 *)P;
  WDC_U32  I;

  for (I = 0; I < N; I++) {
    B[I] = 0;
  }
}

int
WgcIdentEqual (
  const WGC_IDENT  *A,
  const WGC_IDENT  *B
  )
{
  if ((A == 0) || (B == 0)) {
    return 0;
  }

  return A->TotalLba == B->TotalLba && A->PathLen == B->PathLen && A->PathLen <= WGC_PATH_MAX &&
         Same (A->DiskGuid, B->DiskGuid, 16) && Same (A->Path, B->Path, A->PathLen);
}

/* ---- guard ---- */

static void CopyIdent (WGC_IDENT *To, const WGC_IDENT *From)
{
  WDC_U32  I;

  To->TotalLba = From->TotalLba;
  To->PathLen  = From->PathLen;
  for (I = 0; I < 16; I++) {
    To->DiskGuid[I] = From->DiskGuid[I];
  }

  for (I = 0; I < WGC_PATH_MAX; I++) {
    To->Path[I] = From->Path[I];
  }
}

static int HubOnly (const WGC_DEV *D)
{
  return D->HubMask != 0 && D->MassMask == 0 && D->OtherMask == 0 && D->BillMask == 0 && D->UnitCount == 0;
}

static int BillboardOnly (const WGC_DEV *D)
{
  return D->BillMask != 0 && D->MassMask == 0 && D->OtherMask == 0 && D->HubMask == 0 && D->UnitCount == 0;
}

static int PassedOver (const WGC_GUARD *G, const WGC_DEV *D)
{
  return G->AllowHubs && (HubOnly (D) || BillboardOnly (D));
}

void WgcGuardInit (WGC_GUARD *G)
{
  Clear (G, (WDC_U32)sizeof (*G));
  G->State  = WgcCollecting;
  G->Reason = WgcrNone;
}

void WgcGuardAllowHubs (WGC_GUARD *G)
{
  G->AllowHubs = 1;
}

int WgcGuardHasCandidate (const WGC_GUARD *G)
{
  WDC_U32  I;

  for (I = 0; I < WGC_MAX_HUBBED; I++) {
    if (G->Dev[I].Used && !HubOnly (&G->Dev[I]) && !BillboardOnly (&G->Dev[I])) {
      return 1;
    }
  }

  return 0;
}

static void Refuse (WGC_GUARD *G, WGC_REASON R)
{
  G->State  = WgcRefused;
  G->Reason = R;
  Clear (&G->Approved, (WDC_U32)sizeof (G->Approved));
}

/* After the decision only a refusal can follow. A refusal already latched keeps its first reason. */
static void Late (WGC_GUARD *G, WGC_REASON R)
{
  if (G->State != WgcRefused) {
    Refuse (G, R);
  }
}

static WGC_DEV *Find (WGC_GUARD *G, WDC_U64 Key)
{
  WDC_U32  I;

  for (I = 0; I < WGC_MAX_HUBBED; I++) {
    if (G->Dev[I].Used && G->Dev[I].Key == Key) {
      return &G->Dev[I];
    }
  }

  return 0;
}

static WGC_DEV *Add (WGC_GUARD *G, WDC_U64 Key)
{
  WDC_U32  I;

  for (I = 0; I < (G->AllowHubs ? WGC_MAX_HUBBED : WGC_MAX_DEVICES); I++) {
    if (!G->Dev[I].Used) {
      Clear (&G->Dev[I], (WDC_U32)sizeof (G->Dev[I]));
      G->Dev[I].Used = 1;
      G->Dev[I].Key  = Key;
      return &G->Dev[I];
    }
  }

  return 0;
}

/* Returns 0 if the path bytes disagree with the ones stored for the key (the caller refuses). Stores them on first sight. */
static int PathOk (WGC_DEV *D, const WDC_U8 *P, WDC_U32 N, int Fresh)
{
  WDC_U32  I;

  if (N > WGC_PATH_MAX) {
    return 0;
  }

  if (Fresh) {
    D->KeyPathLen = N;
    for (I = 0; I < N; I++) {
      D->KeyPath[I] = P[I];
    }

    return 1;
  }

  return D->KeyPathLen == N && (N == 0 || Same (D->KeyPath, P, N));
}

void WgcGuardInterface (WGC_GUARD *G, WDC_U64 Key, WDC_U32 IfNum, WGC_IF_CLASS Class)
{
  WgcGuardInterfaceP (G, Key, 0, 0, IfNum, Class);
}

void WgcGuardInterfaceP (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WDC_U32 IfNum, WGC_IF_CLASS Class)
{
  WGC_DEV  *D;
  WDC_U32  *Mask;
  WDC_U32  Bit;

  if ((KeyPath == 0 && KeyPathLen != 0) || KeyPathLen > WGC_PATH_MAX) {
    Late (G, WgcrMalformedPath);
    return;
  }

  if (Class == WgcIfBillboard && !G->AllowHubs) {
    Class = WgcIfOther;   /* default build: any class but mass storage refuses */
  }

  D = Find (G, Key);
  if (D == 0) {
    if (G->State != WgcCollecting && Class != WgcIfBillboard) {
      Late (G, WgcrLateDevice);
      return;
    }

    D = Add (G, Key);
    if (D == 0) {
      Late (G, WgcrTooManyDevices);   /* the table is full: more than one device anyway */
      return;
    }

    PathOk (D, KeyPath, KeyPathLen, 1);
  } else if (!PathOk (D, KeyPath, KeyPathLen, 0)) {
    Late (G, WgcrKeyCollision);
    return;
  }

  /* An interface number that does not fit the masks cannot be tracked: count it as foreign (fail closed). */
  if (IfNum > 31) {
    Class = WgcIfOther;
    IfNum = 31;
  }

  Bit  = 1u << IfNum;
  Mask = (Class == WgcIfMass) ? &D->MassMask : (Class == WgcIfHub) ? &D->HubMask : (Class == WgcIfBillboard) ? &D->BillMask : &D->OtherMask;
  if ((*Mask & Bit) != 0) {
    return;   /* idempotent */
  }

  *Mask |= Bit;
  if (G->State != WgcCollecting && !BillboardOnly (D)) {
    Late (G, WgcrLateDevice);   /* a new interface of a known device after the decision */
  }
}

void WgcGuardUnit (WGC_GUARD *G, WDC_U64 Key, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident)
{
  WgcGuardUnitP (G, Key, 0, 0, Verdict, Ident);
}

void WgcGuardUnitP (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident)
{
  WGC_DEV  *D = Find (G, Key);

  if ((KeyPath == 0 && KeyPathLen != 0) || KeyPathLen > WGC_PATH_MAX) {
    Late (G, WgcrMalformedPath);
    return;
  }

  if (D != 0 && !PathOk (D, KeyPath, KeyPathLen, 0)) {
    Late (G, WgcrKeyCollision);
    return;
  }

  if (D == 0) {
    if (G->State == WgcCollecting) {
      D = Add (G, Key);
      if (D == 0) {
        Refuse (G, WgcrTooManyDevices);
        return;
      }

      PathOk (D, KeyPath, KeyPathLen, 1);
    } else {
      Late (G, WgcrLateDevice);
      return;
    }
  }

  if (G->State != WgcCollecting) {
    Late (G, WgcrLateDevice);   /* a unit that shows up after the decision */
    return;
  }

  if (D->UnitCount == 0) {
    D->UnitVerdict = Verdict;
    if (Verdict == DiskApproved && Ident != 0) {
      CopyIdent (&D->UnitIdent, Ident);
    } else if (Verdict == DiskApproved) {
      D->UnitVerdict = DiskUnreadable;   /* approved without an identity cannot be bound: refuse */
    }
  }

  D->UnitCount++;
}

void WgcGuardUnitLun (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WDC_U32 Lun, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident)
{
  WGC_DEV  *D   = Find (G, Key);
  WDC_U32  Bit  = 1u << (Lun & 31);

  /* The same logical unit reported again with the same answer (UEFI starts a driver again after it declined a disk) is one unit,
     not two. Only before the decision, only for the same path bytes; anything that differs is counted as before (refusal). */
  if (D != 0 && G->State == WgcCollecting && Lun < 32 && (D->LunMask & Bit) != 0 && D->UnitCount != 0 &&
      KeyPathLen <= WGC_PATH_MAX && KeyPath != 0 && D->KeyPathLen == KeyPathLen && Same (D->KeyPath, KeyPath, KeyPathLen) &&
      ((Verdict != DiskApproved && D->UnitVerdict != DiskApproved) ||
       (Verdict == DiskApproved && D->UnitVerdict == DiskApproved && WgcIdentEqual (&D->UnitIdent, Ident)))) {
    return;
  }

  WgcGuardUnitP (G, Key, KeyPath, KeyPathLen, Verdict, Ident);
  D = Find (G, Key);
  if (D != 0 && Lun < 32) {
    D->LunMask |= Bit;
  }
}

void WgcGuardPrune (WGC_GUARD *G, const WDC_U64 *Keys, WDC_U32 N)
{
  WDC_U32  I, K;
  int      Present;

  for (I = 0; I < WGC_MAX_HUBBED; I++) {
    if (!G->Dev[I].Used) {
      continue;
    }

    Present = 0;
    for (K = 0; K < N; K++) {
      if (Keys[K] == G->Dev[I].Key) {
        Present = 1;
      }
    }

    if (!Present) {
      G->Dev[I].Used = 0;
      if (G->State != WgcCollecting && !(G->AllowHubs && BillboardOnly (&G->Dev[I]))) {
        Late (G, WgcrDeviceRemoved);
      }
    }
  }
}

static WDC_U32 Pop (WDC_U32 V)
{
  WDC_U32  N = 0;

  while (V != 0) {
    N += V & 1u;
    V >>= 1;
  }

  return N;
}

WGC_STATE WgcGuardDecide (WGC_GUARD *G, int Settled)
{
  WDC_U32  I, N = 0;
  WGC_DEV  *D = 0;

  if (G->State != WgcCollecting) {
    return G->State;
  }

  if (!Settled) {
    G->Reason = WgcrNotSettled;
    return WgcCollecting;
  }

  for (I = 0; I < WGC_MAX_HUBBED; I++) {
    if (G->Dev[I].Used && !PassedOver (G, &G->Dev[I])) {
      N++;
      D = &G->Dev[I];
    }
  }

  if (N == 0) {
    Refuse (G, WgcrNoDevice);
  } else if (N > 1) {
    Refuse (G, WgcrTooManyDevices);
  } else if (D->HubMask != 0) {
    Refuse (G, WgcrHub);
  } else if (D->OtherMask != 0 || D->BillMask != 0 || Pop (D->MassMask) != 1) {
    Refuse (G, WgcrNotMassStorage);
  } else if (D->UnitCount == 0) {
    Refuse (G, WgcrNoUnit);
  } else if (D->UnitCount > 1) {
    Refuse (G, WgcrTooManyUnits);
  } else if (D->UnitVerdict != DiskApproved) {
    Refuse (G, WgcrUnitVerdict);
  } else {
    G->State    = WgcApproved;
    G->Reason   = WgcrNone;
    CopyIdent (&G->Approved, &D->UnitIdent);
  }

  return G->State;
}

void WgcGuardRefuse (WGC_GUARD *G, WGC_REASON R)
{
  Late (G, R);
}

int WgcGuardIsApproved (const WGC_GUARD *G, const WGC_IDENT *Ident)
{
  return G != 0 && G->State == WgcApproved && WgcIdentEqual (&G->Approved, Ident);
}

void WgcGuardRevoke (WGC_GUARD *G, const WGC_IDENT *Ident)
{
  if (G->State == WgcApproved && WgcIdentEqual (&G->Approved, Ident)) {
    Refuse (G, WgcrDeviceChanged);
  }
}

const char *WgcStateName (WGC_STATE S)
{
  return S == WgcCollecting ? "collecting" : S == WgcApproved ? "approved" : "refused";
}

const char *WgcReasonName (WGC_REASON R)
{
  switch (R) {
    case WgcrNone:             return "none";
    case WgcrNotSettled:       return "not settled";
    case WgcrNoDevice:         return "no USB disk";
    case WgcrTooManyDevices:   return "more than one USB device";
    case WgcrHub:              return "hub";
    case WgcrNotMassStorage:   return "not a single mass-storage interface";
    case WgcrNoUnit:           return "no unit";
    case WgcrTooManyUnits:     return "more than one unit";
    case WgcrUnitVerdict:      return "disk refused by the classifier";
    case WgcrLateDevice:       return "device appeared after the decision";
    case WgcrDeviceRemoved:    return "device removed after the decision";
    case WgcrDeviceChanged:    return "disk changed after approval";
    case WgcrMalformedPath:    return "unparsable USB device path";
    case WgcrKeyCollision:     return "device key collision";
    default:                   return "?";
  }
}

/* ---- unit ---- */

typedef struct {
  WATARI_DISK_READ_FN  Read;
  void                 *Ctx;
  WDC_U64              Total;
} BOUNDED;

/* The classifier's own contract asks the callback to bounds-check; this is that callback. */
static int BoundedRead (void *C, WDC_U64 Lba, WDC_U32 Count, void *Buf)
{
  BOUNDED  *B = (BOUNDED *)C;

  if (B->Read == 0 || Count == 0 || Lba > B->Total || (WDC_U64)Count > B->Total - Lba) {
    return 1;
  }

  return B->Read (B->Ctx, Lba, Count, Buf);
}

WATARI_DISK_VERDICT
WgcUnitInit (
  WGC_UNIT             *U,
  WATARI_DISK_READ_FN  Read,
  WGC_WRITE_FN         Write,
  void                 *DevCtx,
  WDC_U64              TotalLba,
  WDC_U32              BlockSize,
  const WDC_U8         *Path,
  WDC_U32              PathLen,
  WGC_APPROVAL_FN      ApprovalFn,
  WGC_REVOKE_FN        RevokeFn,
  void                 *GuardCtx,
  WDC_WORK             *Work
  )
{
  BOUNDED  B;
  WDC_U32  I;

  Clear (U, (WDC_U32)sizeof (*U));
  U->Read       = Read;
  U->Write      = Write;
  U->DevCtx     = DevCtx;
  U->ApprovalFn = ApprovalFn;
  U->RevokeFn   = RevokeFn;
  U->GuardCtx   = GuardCtx;
  U->BlockSize  = BlockSize;
  U->Verdict    = DiskUnreadable;
  U->Reason     = WdcBadGeometry;

  if (Read == 0 || Work == 0 || (Path == 0 && PathLen != 0) || PathLen > WGC_PATH_MAX) {
    return U->Verdict;
  }

  B.Read  = Read;
  B.Ctx   = DevCtx;
  B.Total = TotalLba;

  U->Verdict = WatariDiskClassify (BoundedRead, &B, TotalLba, BlockSize, Work, &U->Reason);
  if (U->Verdict != DiskApproved) {
    return U->Verdict;
  }

  /* Identity: the GUID of the primary header the classifier just validated (LBA 1, bytes 56..71). */
  if (BoundedRead (&B, 1, 1, Work->A) != 0) {
    U->Verdict = DiskUnreadable;
    U->Reason  = WdcReadError;
    return U->Verdict;
  }

  U->Ident.TotalLba = TotalLba;
  for (I = 0; I < 16; I++) {
    U->Ident.DiskGuid[I] = Work->A[56 + I];
  }

  U->Ident.PathLen = PathLen;
  for (I = 0; I < PathLen; I++) {
    U->Ident.Path[I] = Path[I];
  }

  U->IdentValid = 1;
  return U->Verdict;
}

int WgcUnitMayExpose (const WGC_UNIT *U)
{
  return U != 0 && U->Verdict == DiskApproved && U->IdentValid && !U->Invalidated;
}

static void Invalidate (WGC_UNIT *U)
{
  U->Invalidated = 1;
  if (U->RevokeFn != 0) {
    U->RevokeFn (U->GuardCtx, &U->Ident);
  }
}

WGC_WRITE_STATUS
WgcUnitWrite (
  WGC_UNIT     *U,
  WDC_U64      CurTotalLba,
  WDC_U32      CurBlockSize,
  WDC_U64      Lba,
  WDC_U32      Count,
  const void   *Buf
  )
{
  WDC_U8   Sec[WDC_SECTOR_SIZE];
  WDC_U32  I;

  if (!WgcUnitMayExpose (U) || U->Write == 0 || U->Read == 0) {
    return WgcWriteProtected;
  }

  /* The disk is not the one that was approved: the size or the block size changed (checked before any read: Sec is 512 bytes). */
  if (CurTotalLba != U->Ident.TotalLba || CurBlockSize != U->BlockSize || CurBlockSize != WDC_SECTOR_SIZE) {
    Invalidate (U);
    return WgcWriteProtected;
  }

  if (U->ApprovalFn == 0 || !U->ApprovalFn (U->GuardCtx, &U->Ident)) {
    return WgcWriteProtected;   /* before the final decision, or after a refusal */
  }

  if (Count == 0 || Buf == 0 || Lba > CurTotalLba || (WDC_U64)Count > CurTotalLba - Lba) {
    return WgcWriteBadRange;
  }

  /* The disk GUID is read again before every write: a swapped disk of the same size is caught here. A failed read is a refusal. */
  if (U->Read (U->DevCtx, 1, 1, Sec) != 0) {
    return WgcWriteProtected;
  }

  for (I = 0; I < 16; I++) {
    if (Sec[56 + I] != U->Ident.DiskGuid[I]) {
      Invalidate (U);
      return WgcWriteProtected;
    }
  }

  return (U->Write (U->DevCtx, Lba, Count, Buf) == 0) ? WgcWriteOk : WgcWriteDeviceError;
}
