/** @file
  Watari Boot, watari-spi-kbd K-7: the pure part of WatariSpiKbdPlatformLib (node parser and policy). No libc, no EDK2 library, no boot
  services: built into the EDK2 library and into the host tests (-DWSKP_HOST). Fails closed: every doubt is a refusal.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Library/WatariSpiKbdPlatformLib.h>

/* Role names as the layer writes them in reg-names [verified: el2/boot/spi_windows.c g_win]. */
static WSKP_CONST char *const  mRoleName[WATARI_SPIKBD_ROLES] = { "spi3", "pinctrl_ap", "pinctrl_nub" };

/* Register-map tables the libraries of drivers/spi-hid know; a name outside this list is refused (never guess). One row per table. */
static WSKP_CONST char *const  mKnownRegmap[] = { "v1" };

static WSKP_U32 Be32 (WSKP_CONST unsigned char *P)
{
  return ((WSKP_U32)P[0] << 24) | ((WSKP_U32)P[1] << 16) | ((WSKP_U32)P[2] << 8) | P[3];
}

static WSKP_BOOL StrEq (WSKP_CONST char *A, WSKP_CONST char *B)
{
  while (*A != 0 && *A == *B) {
    A++;
    B++;
  }

  return *A == *B;
}

/* Length of the NUL-terminated string at S inside [S, S + Max); Max if there is no NUL (the caller checks). */
static WSKP_U32 BoundedLen (WSKP_CONST char *S, WSKP_U32 Max)
{
  WSKP_U32  L;

  for (L = 0; L < Max && S[L] != 0; L++) {
  }

  return L;
}

/* Role number of a name, or WATARI_SPIKBD_ROLES. */
static WSKP_U32 RoleOf (WSKP_CONST char *Name)
{
  WSKP_U32  R;

  for (R = 0; R < WATARI_SPIKBD_ROLES; R++) {
    if (StrEq (Name, mRoleName[R])) {
      return R;
    }
  }

  return WATARI_SPIKBD_ROLES;
}

WSKP_CONST char *WskpRoleName (WSKP_U32 Role)
{
  return (Role < WATARI_SPIKBD_ROLES) ? mRoleName[Role] : 0;
}

WSKP_STATUS WskpParseMode (WSKP_CONST char *Str, WSKP_U32 Size, WSKP_U32 *Mode)
{
  if ((Str == 0) || (Mode == 0)) {
    return WSKP_INVALID_PARAMETER;
  }

  if (BoundedLen (Str, Size) >= Size) {
    return WSKP_UNSUPPORTED;                  /* unterminated, or an empty property */
  }

  if (StrEq (Str, "probe")) {
    *Mode = WATARI_SPIKBD_MODE_PROBE;
  } else if (StrEq (Str, "poll")) {
    *Mode = WATARI_SPIKBD_MODE_POLL;
  } else if (StrEq (Str, "irq")) {
    *Mode = WATARI_SPIKBD_MODE_IRQ;
  } else {
    return WSKP_UNSUPPORTED;                  /* "off" included: the layer writes no node for off */
  }

  return WSKP_SUCCESS;
}

/* The layer's table: wr_poll / wr_irq per window [verified: el2/boot/spi_windows.c g_win, spi_windows_is_rw]. */
WSKP_BOOL WskpRoleRw (WSKP_U32 Mode, WSKP_U32 Role)
{
  if (Mode == WATARI_SPIKBD_MODE_POLL) {
    return (Role == WATARI_SPIKBD_ROLE_SPI3) || (Role == WATARI_SPIKBD_ROLE_PIN_AP);
  }

  if (Mode == WATARI_SPIKBD_MODE_IRQ) {
    return Role < WATARI_SPIKBD_ROLES;
  }

  return 0;                                    /* probe and anything else: read-only */
}

WSKP_STATUS WskpParseNode (WSKP_CONST WSKP_NODE_PROPS *P, WATARI_SPIKBD_NODE *Node)
{
  WATARI_SPIKBD_NODE  N;
  WSKP_U32            I;
  WSKP_U32            J;
  WSKP_U32            Off;
  WSKP_U32            Len;
  WSKP_U32            NumWin;
  WSKP_U32            Pins[2];
  WSKP_U32            Ctl[2];
  WSKP_STATUS         Status;
  WSKP_CONST unsigned char  *Reg;
  WSKP_BOOL           Known;

  if ((P == 0) || (Node == 0)) {
    return WSKP_INVALID_PARAMETER;
  }

  if (!P->CompatFound) {
    return WSKP_NOT_FOUND;
  }

  if (P->Duplicate) {
    return WSKP_UNSUPPORTED;                  /* two nodes: which one is right? never guess */
  }

  /* required properties present */
  if ((P->Mode == 0) || (P->Reg == 0) || (P->RegNames == 0) || (P->Pins == 0) || (P->PinCtrls == 0) || !P->GsivPresent ||
      (P->Powered == 0) || (P->Regmap == 0))
  {
    return WSKP_NOT_FOUND;
  }

  if ((P->AddressCells != 2) || (P->SizeCells != 2)) {
    return WSKP_UNSUPPORTED;
  }

  for (I = 0; I < sizeof (N); I++) {
    ((unsigned char *)&N)[I] = 0;
  }

  /* mode */
  Status = WskpParseMode (P->Mode, P->ModeSize, &N.Mode);
  if (Status != WSKP_SUCCESS) {
    return Status;
  }

  /* reg + reg-names: one to three windows, known unique roles, spi3 present, each exactly one 16 KB granule, aligned, no overlap */
  if ((P->RegSize == 0) || ((P->RegSize % 16) != 0) || ((P->RegSize / 16) > WATARI_SPIKBD_ROLES)) {
    return WSKP_UNSUPPORTED;
  }

  NumWin = P->RegSize / 16;
  Reg    = (WSKP_CONST unsigned char *)P->Reg;
  Off    = 0;
  for (I = 0; I < NumWin; I++) {
    WSKP_U64  Base;
    WSKP_U64  Size;
    WSKP_U32  Role;

    Len = BoundedLen (P->RegNames + Off, P->RegNamesSize - Off);
    if (Off + Len >= P->RegNamesSize) {
      return WSKP_UNSUPPORTED;                /* unterminated, or fewer names than windows */
    }

    Role = RoleOf (P->RegNames + Off);
    if (Role == WATARI_SPIKBD_ROLES) {
      return WSKP_UNSUPPORTED;                /* unknown name */
    }

    for (J = 0; J < I; J++) {
      if (N.Window[J].Role == Role) {
        return WSKP_UNSUPPORTED;              /* duplicate role */
      }
    }

    Base = ((WSKP_U64)Be32 (Reg + 16 * I) << 32) | Be32 (Reg + 16 * I + 4);
    Size = ((WSKP_U64)Be32 (Reg + 16 * I + 8) << 32) | Be32 (Reg + 16 * I + 12);
    if ((Size != WSKP_WINDOW_SIZE) || ((Base % WSKP_WINDOW_SIZE) != 0) || (Base == 0) || ((Base + Size) < Base)) {
      return WSKP_UNSUPPORTED;
    }

    for (J = 0; J < I; J++) {
      if ((Base < N.Window[J].Base + N.Window[J].Size) && (N.Window[J].Base < Base + Size)) {
        return WSKP_UNSUPPORTED;              /* overlap */
      }
    }

    N.Window[I].Role = Role;
    N.Window[I].Base = Base;
    N.Window[I].Size = Size;
    N.Window[I].Rw   = WskpRoleRw (N.Mode, Role);
    Off += Len + 1;
  }

  if (Off != P->RegNamesSize) {
    return WSKP_UNSUPPORTED;                  /* more names than windows */
  }

  N.NumWindows = NumWin;
  if (WskpFindWindow (&N, WATARI_SPIKBD_ROLE_SPI3) == 0) {
    return WSKP_UNSUPPORTED;                  /* the controller window must be there */
  }

  /* pins: two values, below the controller's pin count, different */
  if (P->PinsSize != 8) {
    return WSKP_UNSUPPORTED;
  }

  Pins[0] = Be32 ((WSKP_CONST unsigned char *)P->Pins);
  Pins[1] = Be32 ((WSKP_CONST unsigned char *)P->Pins + 4);
  if ((Pins[0] >= WSKP_PIN_LIMIT) || (Pins[1] >= WSKP_PIN_LIMIT) || (Pins[0] == Pins[1])) {
    return WSKP_UNSUPPORTED;
  }

  /* pin-ctrls: two different known pin-controller role names, exactly two strings */
  Off = 0;
  for (I = 0; I < 2; I++) {
    if (Off >= P->PinCtrlsSize) {
      return WSKP_UNSUPPORTED;
    }

    Len = BoundedLen (P->PinCtrls + Off, P->PinCtrlsSize - Off);
    if (Off + Len >= P->PinCtrlsSize) {
      return WSKP_UNSUPPORTED;
    }

    Ctl[I] = RoleOf (P->PinCtrls + Off);
    if ((Ctl[I] != WATARI_SPIKBD_ROLE_PIN_AP) && (Ctl[I] != WATARI_SPIKBD_ROLE_PIN_NUB)) {
      return WSKP_UNSUPPORTED;                /* spi3 is not a pin controller; unknown names too */
    }

    Off += Len + 1;
  }

  if ((Off != P->PinCtrlsSize) || (Ctl[0] == Ctl[1])) {
    return WSKP_UNSUPPORTED;
  }

  N.EnablePin  = Pins[0];
  N.ReadyPin   = Pins[1];
  N.EnableRole = Ctl[0];
  N.ReadyRole  = Ctl[1];

  /* gsiv: empty, or up to two distinct GIC SPI numbers, and only in mode irq */
  if (((P->GsivSize % 4) != 0) || ((P->GsivSize / 4) > WSKP_MAX_GSIV)) {
    return WSKP_UNSUPPORTED;
  }

  N.NumGsiv = P->GsivSize / 4;
  if ((N.NumGsiv != 0) && ((P->Gsiv == 0) || (N.Mode != WATARI_SPIKBD_MODE_IRQ))) {
    return WSKP_UNSUPPORTED;
  }

  for (I = 0; I < N.NumGsiv; I++) {
    N.Gsiv[I] = Be32 ((WSKP_CONST unsigned char *)P->Gsiv + 4 * I);
    if ((N.Gsiv[I] < WSKP_GSIV_MIN) || (N.Gsiv[I] > WSKP_GSIV_MAX)) {
      return WSKP_UNSUPPORTED;
    }

    for (J = 0; J < I; J++) {
      if (N.Gsiv[J] == N.Gsiv[I]) {
        return WSKP_UNSUPPORTED;
      }
    }
  }

  /* powered: four bits only; poll and irq need all four (the layer refuses otherwise, checked again here) */
  if (P->PoweredSize != 4) {
    return WSKP_UNSUPPORTED;
  }

  N.PoweredMask = Be32 ((WSKP_CONST unsigned char *)P->Powered);
  if ((N.PoweredMask & ~WATARI_SPIKBD_POWERED_ALL) != 0) {
    return WSKP_UNSUPPORTED;
  }

  if ((N.Mode != WATARI_SPIKBD_MODE_PROBE) && (N.PoweredMask != WATARI_SPIKBD_POWERED_ALL)) {
    return WSKP_UNSUPPORTED;
  }

  /* layout (optional) */
  if (P->Layout != 0) {
    if (P->LayoutSize != 4) {
      return WSKP_UNSUPPORTED;
    }

    N.HasLayout = 1;
    N.Layout    = Be32 ((WSKP_CONST unsigned char *)P->Layout);
  }

  /* regmap: a NUL-terminated name from the known list */
  Len = BoundedLen (P->Regmap, P->RegmapSize);
  if ((Len >= P->RegmapSize) || (Len == 0) || (Len >= WSKP_REGMAP_MAX)) {
    return WSKP_UNSUPPORTED;
  }

  Known = 0;
  for (I = 0; I < sizeof (mKnownRegmap) / sizeof (mKnownRegmap[0]); I++) {
    if (StrEq (P->Regmap, mKnownRegmap[I])) {
      Known = 1;
    }
  }

  if (!Known) {
    return WSKP_UNSUPPORTED;
  }

  for (I = 0; I <= Len; I++) {
    N.Regmap[I] = P->Regmap[I];
  }

  *Node = N;
  return WSKP_SUCCESS;
}

WSKP_CONST WATARI_SPIKBD_WINDOW *WskpFindWindow (WSKP_CONST WATARI_SPIKBD_NODE *Node, WSKP_U32 Role)
{
  WSKP_U32  I;

  if (Node == 0) {
    return 0;
  }

  for (I = 0; (I < Node->NumWindows) && (I < WATARI_SPIKBD_ROLES); I++) {
    if (Node->Window[I].Role == Role) {
      return &Node->Window[I];
    }
  }

  return 0;
}

WSKP_BOOL WskpNodeOsUsable (WSKP_CONST WATARI_SPIKBD_NODE *Node)
{
  WSKP_CONST WATARI_SPIKBD_WINDOW  *Spi;
  WSKP_CONST WATARI_SPIKBD_WINDOW  *En;
  WSKP_CONST WATARI_SPIKBD_WINDOW  *Rd;

  if (Node == 0) {
    return 0;
  }

  if ((Node->Mode != WATARI_SPIKBD_MODE_POLL) && (Node->Mode != WATARI_SPIKBD_MODE_IRQ)) {
    return 0;
  }

  if ((Node->NumWindows != WATARI_SPIKBD_ROLES) || (Node->PoweredMask != WATARI_SPIKBD_POWERED_ALL)) {
    return 0;
  }

  Spi = WskpFindWindow (Node, WATARI_SPIKBD_ROLE_SPI3);
  En  = WskpFindWindow (Node, Node->EnableRole);
  Rd  = WskpFindWindow (Node, Node->ReadyRole);
  if ((Spi == 0) || (En == 0) || (Rd == 0) || !Spi->Rw || !En->Rw) {
    return 0;
  }

  return (Node->Mode == WATARI_SPIKBD_MODE_IRQ) ? (Rd->Rw ? 1 : 0) : 1;
}
