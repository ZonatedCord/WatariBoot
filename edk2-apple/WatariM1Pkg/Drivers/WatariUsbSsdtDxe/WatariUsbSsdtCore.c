/** @file
  Watari Boot, watari-usb G5 U-40: see WatariUsbSsdtCore.h.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariUsbSsdtCore.h"

#define WUS_OFF_CID  0x4Cu   /* last byte of the _CID EISAID dword */
#define WUS_OFF_CCA  0x58u   /* the _CCA value byte (ZeroOp 0x00 / OneOp 0x01) */
#define WUS_OFF_CSUM 0x09u

int
WusCheckNode (
  unsigned            Ctl,
  unsigned long long  Base,
  unsigned            Gsiv
  )
{
  return ((Ctl == 0u) && (Base == 0x382280000ULL) && (Gsiv == 809u)) ||
         ((Ctl == 1u) && (Base == 0x502280000ULL) && (Gsiv == 889u));
}

int
WusCcaMatches (
  unsigned    Cca,
  const char  *DmaType,
  unsigned    Size
  )
{
  const char  *Want = "coherent";
  unsigned    I;
  int         Coherent = (DmaType != 0) && (Size == sizeof "coherent");

  for (I = 0; Coherent && (I < Size); I++) {
    Coherent = DmaType[I] == Want[I];
  }

  return (Cca != 0) == Coherent;
}

/* The bytes that differ for controller 1, found by their context in the base image (the host test compares the result with iasl). */
static int
Patch (
  unsigned char        *Buf,
  const unsigned char  *Old,
  const unsigned char  *New,
  unsigned             N
  )
{
  unsigned  I;
  unsigned  J;

  for (I = 0; I + N <= WUS_SSDT_LEN; I++) {
    for (J = 0; (J < N) && (Buf[I + J] == Old[J]); J++) {
    }

    if (J == N) {
      for (J = 0; J < N; J++) {
        Buf[I + J] = New[J];
      }

      return 1;
    }
  }

  return 0;
}

static int
ForController1 (
  unsigned char  *Buf
  )
{
  static const unsigned char  Id0[]  = { 'U', 'S', 'B', '0' },                Id1[]  = { 'U', 'S', 'B', '1' };
  static const unsigned char  Dev0[] = { 'X', 'H', 'C', '0' },                Dev1[] = { 'X', 'H', 'C', '1' };
  static const unsigned char  Uid0[] = { '_', 'U', 'I', 'D', 0x00 },          Uid1[] = { '_', 'U', 'I', 'D', 0x01 };
  static const unsigned char  Min0[] = { 0x00, 0x00, 0x28, 0x82, 0x03 },      Min1[] = { 0x00, 0x00, 0x28, 0x02, 0x05 };
  static const unsigned char  Max0[] = { 0xff, 0x7f, 0x28, 0x82, 0x03 },      Max1[] = { 0xff, 0x7f, 0x28, 0x02, 0x05 };
  static const unsigned char  Irq0[] = { 0x89, 0x06, 0x00, 0x01, 0x01, 0x29 }, Irq1[] = { 0x89, 0x06, 0x00, 0x01, 0x01, 0x79 };

  return Patch (Buf, Id0, Id1, sizeof Id0) && Patch (Buf, Dev0, Dev1, sizeof Dev0) && Patch (Buf, Uid0, Uid1, sizeof Uid0) &&
         Patch (Buf, Min0, Min1, sizeof Min0) && Patch (Buf, Max0, Max1, sizeof Max0) && Patch (Buf, Irq0, Irq1, sizeof Irq0);
}

/* iasl output of the filled template: CTL 0, BASE 0x382280000, LEN 0x8000, GSIV 809, CID EISAID("PNP0D10"), CCA 1. */
static const unsigned char WusBase[WUS_SSDT_LEN] = {
   0x53, 0x53, 0x44, 0x54, 0xb2, 0x00, 0x00, 0x00, 0x02, 0x2b, 0x57, 0x41,
   0x54, 0x41, 0x52, 0x49, 0x57, 0x54, 0x52, 0x49, 0x55, 0x53, 0x42, 0x30,
   0x01, 0x00, 0x00, 0x00, 0x49, 0x4e, 0x54, 0x4c, 0x08, 0x04, 0x26, 0x20,
   0x10, 0x4d, 0x08, 0x5c, 0x5f, 0x53, 0x42, 0x5f, 0x5b, 0x82, 0x44, 0x08,
   0x58, 0x48, 0x43, 0x30, 0x08, 0x5f, 0x48, 0x49, 0x44, 0x0d, 0x57, 0x54,
   0x52, 0x49, 0x30, 0x30, 0x30, 0x31, 0x00, 0x08, 0x5f, 0x43, 0x49, 0x44,
   0x0c, 0x41, 0xd0, 0x0d, 0x10, 0x08, 0x5f, 0x55, 0x49, 0x44, 0x00, 0x08,
   0x5f, 0x43, 0x43, 0x41, 0x01, 0x14, 0x09, 0x5f, 0x53, 0x54, 0x41, 0x00,
   0xa4, 0x0a, 0x0f, 0x08, 0x5f, 0x43, 0x52, 0x53, 0x11, 0x3c, 0x0a, 0x39,
   0x8a, 0x2b, 0x00, 0x00, 0x0d, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x00, 0x28, 0x82, 0x03, 0x00, 0x00, 0x00, 0xff, 0x7f,
   0x28, 0x82, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
   0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x89, 0x06,
   0x00, 0x01, 0x01, 0x29, 0x03, 0x00, 0x00, 0x79, 0x00, 0x5b, 0x82, 0x0b,
   0x52, 0x48, 0x55, 0x42, 0x08, 0x5f, 0x41, 0x44, 0x52, 0x00
};

WUS_DECISION
WusDecide (
  int  HaveApproval,
  int  StillApproved
  )
{
  if (!HaveApproval) {
    return WusSkipNoApproval;
  }

  return StillApproved ? WusInstall : WusSkipRevoked;
}

WUS_DECISION
WusOnApproval (
  const WUS_STATE  *State,
  int              HaveApproval,
  int              StillApproved
  )
{
  if ((State != 0) && State->Installed) {
    return WusSkipAlready;
  }

  return WusDecide (HaveApproval, StillApproved);
}

void
WusMarkInstalled (
  WUS_STATE  *State
  )
{
  if (State != 0) {
    State->Installed = 1;
  }
}

int
WusBuildSsdt (
  unsigned       Ctl,
  unsigned       Cid,
  unsigned       Cca,
  unsigned char  *Buf,
  unsigned long  Cap,
  unsigned long  *Len
  )
{
  unsigned long  I;
  unsigned char  Sum;

  if ((Buf == 0) || (Len == 0) || (Ctl > 1u) || ((Cid != WUS_CID_PNP0D10) && (Cid != WUS_CID_PNP0D15)) || (Cca > 1u)) {
    return 1;
  }

  if (Cap < WUS_SSDT_LEN) {
    return 2;
  }

  for (I = 0; I < WUS_SSDT_LEN; I++) {
    Buf[I] = WusBase[I];
  }

  if ((Ctl == 1u) && !ForController1 (Buf)) {
    return 1;
  }

  Buf[WUS_OFF_CID] = (unsigned char)Cid;
  Buf[WUS_OFF_CCA] = (unsigned char)Cca;
  Buf[WUS_OFF_CSUM] = 0;
  Sum = 0;
  for (I = 0; I < WUS_SSDT_LEN; I++) {
    Sum = (unsigned char)(Sum + Buf[I]);
  }

  Buf[WUS_OFF_CSUM] = (unsigned char)(0u - Sum);
  *Len = WUS_SSDT_LEN;
  return 0;
}
