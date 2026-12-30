/** @file
  Watari Boot, watari-usb U-32b: the disk guard decision core (docs/design/watari-usb/G5-ARCHITECTURE.md 4.1, 4.2).

  Portable: no EDK2 types, no libc, no allocation, no I/O of its own. Two parts, both driven by callbacks so that host tests can use a
  fake device with a write log:
   - WGC_UNIT: one disk unit. Classifies it once (WatariDiskClassify, reads only), and is the ONLY path to the device's write
     callback (WgcUnitWrite). A write reaches the device only if the unit was approved by the classifier, the device still has the
     identity that was approved, and the guard has given its final approval for exactly that identity.
   - WGC_GUARD: the final decision: exactly one USB device, a mass-storage device with exactly one interface and one unit, approved.
     Zero, two or more, a hub, another class, a second unit, or a device that arrives (or leaves) after the decision: refused, latched.
  Approval is bound to one WGC_IDENT (size + disk GUID + device path) and is revoked if the device changes.
  Written from G5-ARCHITECTURE.md 4.1; no copied code.

  Copyright (c) 2026, the Watari Boot authors.<BR>
  SPDX-License-Identifier: MIT
**/
#ifndef WATARI_USB_GUARD_CORE_H_
#define WATARI_USB_GUARD_CORE_H_

#include <Library/WatariDiskClassifyLib.h>

#define WGC_PATH_MAX     128
#define WGC_MAX_DEVICES  4
/* With hubs passed over (test builds only) the table also holds the hubs: two chained hubs are up to four of them (USB 2 and SuperSpeed
   sides), plus the disk and whatever else makes the decision a refusal. */
#define WGC_MAX_HUBBED   16

/* Identity of an approved disk: size, GPT disk GUID (raw, from the primary header), and the device path bytes of its handle. */
typedef struct {
  WDC_U64  TotalLba;
  WDC_U8   DiskGuid[16];
  WDC_U32  PathLen;
  WDC_U8   Path[WGC_PATH_MAX];
} WGC_IDENT;

int
WgcIdentEqual (
  const WGC_IDENT  *A,
  const WGC_IDENT  *B
  );

/* ---- the guard: final decision ---- */

typedef enum {
  WgcCollecting,   /* no decision yet: nothing is approved */
  WgcApproved,
  WgcRefused       /* latched; there is no way back */
} WGC_STATE;

typedef enum {
  WgcrNone = 0,
  WgcrNotSettled,   /* Decide called before the settle time: no latch, no approval */
  WgcrNoDevice,
  WgcrTooManyDevices,
  WgcrHub,
  WgcrNotMassStorage,   /* another class, a composite device, or not exactly one mass-storage interface */
  WgcrNoUnit,
  WgcrTooManyUnits,
  WgcrUnitVerdict,
  WgcrLateDevice,       /* a device (or interface) appeared after the decision */
  WgcrDeviceRemoved,
  WgcrDeviceChanged,    /* a unit found that its disk changed after the approval */
  WgcrMalformedPath,    /* a USB handle whose device path could not be parsed: never treated as the root hub */
  WgcrKeyCollision      /* same 64-bit key, different path bytes */
} WGC_REASON;

typedef enum {
  WgcIfMass,
  WgcIfHub,
  WgcIfOther,
  WgcIfBillboard   /* USB-C billboard (class 0x11) WITHOUT endpoints: text descriptors only, it can carry no data */
} WGC_IF_CLASS;

typedef struct {
  WDC_U8               Used;
  WDC_U64              Key;          /* opaque device key from the glue (device path without the interface node) */
  WDC_U32              KeyPathLen;   /* the path bytes the key was made from (compared in full), 0 = none given */
  WDC_U8               KeyPath[WGC_PATH_MAX];
  WDC_U32              MassMask;     /* interface numbers seen, by class */
  WDC_U32              HubMask;
  WDC_U32              OtherMask;
  WDC_U32              BillMask;
  WDC_U32              UnitCount;
  WATARI_DISK_VERDICT  UnitVerdict;  /* of the first unit */
  WGC_IDENT            UnitIdent;
  WDC_U32              LunMask;      /* logical units already reported through WgcGuardUnitLun */
} WGC_DEV;

typedef struct {
  WGC_STATE   State;
  WGC_REASON  Reason;
  WGC_DEV     Dev[WGC_MAX_HUBBED];
  WGC_IDENT   Approved;   /* valid only while State == WgcApproved */
  WDC_U8      AllowHubs;  /* 0 (default): a hub refuses. 1: a device whose every interface is a hub, or a billboard, is passed over */
} WGC_GUARD;

void WgcGuardInit (WGC_GUARD *G);

/* Build setting, default off, to be called right after WgcGuardInit: pass over devices that are only hubs. Nothing else changes: a
   device with a hub interface AND another one is still refused, and every arrival or removal after the decision still revokes.
   Same setting, for the USB-C adapters that hold the hubs: a device whose every interface is a billboard (WgcIfBillboard) is passed over
   too, and it alone may come or go after the decision (no data path, no disk behind it). The moment it shows any other interface or a
   disk unit it counts like any device: refused before the decision, revoked after it. Without the setting a billboard is WgcIfOther. */
void WgcGuardAllowHubs (WGC_GUARD *G);

/* 1 if a device that is not passed over (hub or billboard) is in the table: with hubs allowed the glue waits for one before it decides. */
int WgcGuardHasCandidate (const WGC_GUARD *G);

/* One USB interface seen (idempotent per Key + IfNum + class). Before the decision: recorded. After it: a new device or interface
   revokes the approval (WgcrLateDevice). A full table refuses (WgcrTooManyDevices). */
void WgcGuardInterface (WGC_GUARD *G, WDC_U64 Key, WDC_U32 IfNum, WGC_IF_CLASS Class);

/* Same, with the path bytes the Key was made from: a known Key with other bytes (or a path longer than WGC_PATH_MAX) refuses. */
void WgcGuardInterfaceP (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WDC_U32 IfNum, WGC_IF_CLASS Class);

/* One disk unit of device Key was classified (called by the unit gate's owner). Units beyond the first only bump UnitCount. A unit
   that appears after the decision revokes the approval. Ident is read only when Verdict is DiskApproved. */
void WgcGuardUnit (WGC_GUARD *G, WDC_U64 Key, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident);
void WgcGuardUnitP (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident);

/* WgcGuardUnitP for a caller that knows the LUN: before the decision, the same LUN reported again with the same answer is not a second
   unit (the driver is started again for a disk it declined). */
void WgcGuardUnitLun (WGC_GUARD *G, WDC_U64 Key, const WDC_U8 *KeyPath, WDC_U32 KeyPathLen, WDC_U32 Lun, WATARI_DISK_VERDICT Verdict, const WGC_IDENT *Ident);

/* The caller scanned the bus: only the Keys[0..N-1] are present. A device that is gone is removed; after the decision that revokes. */
void WgcGuardPrune (WGC_GUARD *G, const WDC_U64 *Keys, WDC_U32 N);

/* Take the final decision. Settled = the caller's settle time has elapsed. Not settled: returns WgcCollecting, nothing latched. A
   decision already taken is returned unchanged. */
WGC_STATE WgcGuardDecide (WGC_GUARD *G, int Settled);

/* Latch a refusal now (e.g. the bus never settled); also revokes an approval. */
void WgcGuardRefuse (WGC_GUARD *G, WGC_REASON R);

/* True only in WgcApproved and only for exactly the approved identity. */
int WgcGuardIsApproved (const WGC_GUARD *G, const WGC_IDENT *Ident);

/* A unit found its disk changed: if it is the approved identity, the approval is revoked for good. */
void WgcGuardRevoke (WGC_GUARD *G, const WGC_IDENT *Ident);

const char *WgcStateName (WGC_STATE S);
const char *WgcReasonName (WGC_REASON R);

/* ---- one unit ---- */

typedef int (*WGC_WRITE_FN)(void *DevCtx, WDC_U64 Lba, WDC_U32 Count, const void *Buf);   /* 0 = written */
typedef int (*WGC_APPROVAL_FN)(void *Ctx, const WGC_IDENT *Ident);                       /* nonzero = approved for this identity */
typedef void (*WGC_REVOKE_FN)(void *Ctx, const WGC_IDENT *Ident);

typedef enum {
  WgcWriteOk = 0,
  WgcWriteProtected,   /* EFI_WRITE_PROTECTED: nothing reached the device */
  WgcWriteBadRange,    /* EFI_INVALID_PARAMETER */
  WgcWriteDeviceError  /* the device's write callback failed */
} WGC_WRITE_STATUS;

typedef struct {
  WATARI_DISK_READ_FN  Read;
  WGC_WRITE_FN         Write;
  void                 *DevCtx;
  WGC_APPROVAL_FN      ApprovalFn;
  WGC_REVOKE_FN        RevokeFn;     /* may be NULL */
  void                 *GuardCtx;
  WDC_U32              BlockSize;
  WATARI_DISK_VERDICT  Verdict;
  WATARI_DISK_REASON   Reason;
  WDC_U8               IdentValid;
  WDC_U8               Invalidated;
  WGC_IDENT            Ident;
} WGC_UNIT;

/* Classify the unit (reads only, bounds-checked here as well) and, if approved, record its identity: size, the disk GUID read from
   LBA 1, and Path. Any failure, a missing callback, a Path longer than WGC_PATH_MAX or a block size other than 512 leaves a verdict
   that is not DiskApproved. Returns the verdict. */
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
  );

/* May Block I/O be installed for this unit? Only an approved, not invalidated one. */
int WgcUnitMayExpose (const WGC_UNIT *U);

/* The only path to the device's write callback. CurTotalLba and CurBlockSize are what the device reports now; any difference from the
   approved unit (size, or a block size other than the recorded one) invalidates the unit and the approval before anything is read. */
WGC_WRITE_STATUS
WgcUnitWrite (
  WGC_UNIT     *U,
  WDC_U64      CurTotalLba,
  WDC_U32      CurBlockSize,
  WDC_U64      Lba,
  WDC_U32      Count,
  const void   *Buf
  );

#endif
