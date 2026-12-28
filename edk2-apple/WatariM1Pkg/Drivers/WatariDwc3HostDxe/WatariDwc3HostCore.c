/** @file
  Watari Boot, watari-usb gate G2: WatariDwc3HostInit, pure part. See WatariDwc3HostCore.h.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariDwc3HostCore.h"

typedef struct {
  char      *P;
  unsigned  N;
} LINE;

static void LStr (LINE *L, const char *S)
{
  while (*S != 0 && L->N < WUH_LINE_SIZE - 1) {
    L->P[L->N++] = *S++;
  }
  L->P[L->N] = 0;
}

static void LHex (LINE *L, WUH_U32 V, unsigned Digits)
{
  unsigned  I;

  for (I = Digits; I > 0; I--) {
    unsigned  D = (V >> (4 * (I - 1))) & 0xf;
    char      C[2];

    C[0] = (char)(D < 10 ? '0' + D : 'a' + D - 10);
    C[1] = 0;
    LStr (L, C);
  }
}

static void LDec (LINE *L, unsigned V)
{
  char      T[12];
  unsigned  N = 0;

  do {
    T[N++] = (char)('0' + V % 10);
    V     /= 10;
  } while (V != 0);
  while (N > 0) {
    char  C[2];

    C[0] = T[--N];
    C[1] = 0;
    LStr (L, C);
  }
}

static LINE NewLine (WUH_RESULT *R)
{
  LINE  L;

  if (R->NumLines >= WUH_MAX_LINES) {
    R->NumLines = WUH_MAX_LINES - 1;           /* never happens (the budget is 26, the longest run uses 25), and a full table overwrites the last line */
  }

  L.P    = R->Lines[R->NumLines++];
  L.N    = 0;
  L.P[0] = 0;
  LStr (&L, "USB: ");
  return L;
}

static int VendorOn (const WUH_CFG *Cfg)
{
  return (Cfg->Profile == WUH_PROFILE_LINUX) || ((Cfg->Profile == WUH_PROFILE_DEFAULT) && Cfg->VendorCio);
}

static int Usb3SusphyOn (const WUH_CFG *Cfg)
{
  return (Cfg->Profile == WUH_PROFILE_LINUX) || ((Cfg->Profile == WUH_PROFILE_DEFAULT) && Cfg->Usb3Susphy);
}

/* DCTL, GCTL and GUSB2PHYCFG are writable; GUSB3PIPECTL only when the profile (or the opt-in) sets its SUSPHY or, in the UBOOT profile,
 * its PHYSOFTRST; the three vendor offsets only with the vendor block on. Within a register only the listed bits may change. Anything
 * else is refused and counted (a bug, the tests assert BadWrites == 0), so no code path of this file can reach USBCMD or any other
 * xHCI register. */
int WuhWriteAllowed (const WUH_CFG *Cfg, unsigned Off, WUH_U32 Old, WUH_U32 New)
{
  int      UBoot = (Cfg->Profile == WUH_PROFILE_UBOOT);
  WUH_U32  Mask;

  switch (Off) {
    case WUH_DWC3_DCTL:
      if (UBoot) {
        return 0;
      }

      Mask = WUH_DCTL_CSFTRST | WUH_DCTL_RUN_STOP;
      break;
    case WUH_DWC3_GCTL:
      Mask = WUH_GCTL_PRTCAPDIR_MASK;
      if (UBoot) {
        Mask |= WUH_GCTL_CORESOFTRESET;
      }

      if (Cfg->Profile != WUH_PROFILE_DEFAULT) {
        Mask |= WUH_GCTL_SCALEDOWN_MASK | WUH_GCTL_DISSCRAMBLE | WUH_GCTL_DSBLCLKGTNG;
      }

      break;
    case WUH_DWC3_GUSB2PHYCFG:
      Mask = UBoot ? WUH_PHYSOFTRST : WUH_SUSPHY_U2;
      break;
    case WUH_DWC3_GUSB3PIPECTL:
      if (!UBoot && !Usb3SusphyOn (Cfg)) {
        return 0;
      }

      Mask = UBoot ? WUH_PHYSOFTRST : WUH_SUSPHY_U3;
      break;
    case WUH_VND_CD38:
    case WUH_VND_CD3C:
      return VendorOn (Cfg);
    case WUH_VND_CD40:
      Mask = WUH_VND_CD40_MASK;
      if (!VendorOn (Cfg)) {
        return 0;
      }

      break;
    default:
      return 0;
  }

  return ((Old ^ New) & ~Mask) == 0;
}

/* The one place a register is written. Old is the value just read (the vendor words written whole pass V twice). */
static int Wr (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, unsigned Off, WUH_U32 Old, WUH_U32 V)
{
  if (!WuhWriteAllowed (Cfg, Off, Old, V)) {
    R->BadWrites++;
    return 0;
  }

  Io->Write32 (Io->Ctx, Cfg->Dwc3Base + Off, V);
  return 1;
}

static WUH_U32 Rd (const WUH_CFG *Cfg, const WUH_IO *Io, unsigned Off)
{
  return Io->Read32 (Io->Ctx, Cfg->Dwc3Base + Off);
}

static void Fail2 (WUH_RESULT *R, const char *Why, WUH_U32 Value, int WithValue, int WithRegs, WUH_U32 U2, WUH_U32 U3)
{
  LINE  L = NewLine (R);

  LStr (&L, "dwc3 host FAIL ");
  LStr (&L, Why);
  if (WithValue) {
    LStr (&L, "=");
    LHex (&L, Value, 8);
  }

  if (WithRegs) {
    LStr (&L, " u2=");
    LHex (&L, U2, 8);
    LStr (&L, " u3=");
    LHex (&L, U3, 8);
  }

  if (R->HostWritten) {
    LStr (&L, " prtcapdir=host-left");       /* the core was left in host mode: a later gate must not assume device mode */
  }

  R->Ok = 0;
}

static void Fail (WUH_RESULT *R, const char *Why, WUH_U32 Value, int WithValue)
{
  Fail2 (R, Why, Value, WithValue, 0, 0, 0);
}

static void Refuse (WUH_RESULT *R, const char *Why)
{
  Fail (R, Why, 0, 0);
  R->Refused = 1;
}

const char *WuhCheck (const WUH_CFG *Cfg)
{
  if ((Cfg->Profile < WUH_PROFILE_DEFAULT) || (Cfg->Profile > WUH_PROFILE_LINUX)) {
    return "refused bad-profile";
  }

  if (!Cfg->ModeIsHost) {
    return "refused mode-not-host";
  }

  if ((Cfg->Powered & WUH_POWERED_ALL) != WUH_POWERED_ALL) {
    return "refused powered-incomplete";
  }

  if (Cfg->ParseError != 0) {
    return Cfg->ParseError;
  }

  if (!Cfg->HaveDwc3 || !Cfg->HaveDart0 || !Cfg->HaveDart1) {
    return "refused window-missing";
  }

  /* Defence in depth: with the 16 KB alignment rule below, any length >= WUH_DWC3_MIN_LEN (0xcd00) is already >= 0x10000, so this check
   * cannot fire today; it documents the requirement should the alignment or the minimum ever change. */
  if (VendorOn (Cfg) && (Cfg->Dwc3Len < WUH_VND_MIN_LEN)) {
    return "refused window-bad";
  }

  if ((Cfg->Dwc3Len < WUH_DWC3_MIN_LEN) || ((Cfg->Dwc3Base + Cfg->Dwc3Len) < Cfg->Dwc3Base) ||
      ((Cfg->Dwc3Base & WUH_WINDOW_ALIGN_MASK) != 0) || ((Cfg->Dwc3Len & WUH_WINDOW_ALIGN_MASK) != 0))
  {
    return "refused window-bad";
  }

  return 0;
}

static WUH_U32 Be32 (const unsigned char *P)
{
  return ((WUH_U32)P[0] << 24) | ((WUH_U32)P[1] << 16) | ((WUH_U32)P[2] << 8) | P[3];
}

static int StrEq (const char *A, const char *B)
{
  while (*A != 0 && *A == *B) {
    A++;
    B++;
  }

  return *A == *B;
}

const char *WuhParseNode (WUH_CFG *Cfg, const unsigned char *Reg, unsigned RegSize, const char *Names, unsigned NamesSize)
{
  unsigned  NumWin;
  unsigned  Off;
  unsigned  I;
  unsigned  J;
  unsigned  Len;
  const char  *Seen[WUH_MAX_WINDOWS];

  Cfg->HaveDwc3 = Cfg->HaveDart0 = Cfg->HaveDart1 = 0;
  if ((Reg == 0) || (RegSize == 0) || ((RegSize % 16) != 0) || (Names == 0)) {
    return "refused node-bad-reg";
  }

  NumWin = RegSize / 16;
  if (NumWin > WUH_MAX_WINDOWS) {
    return "refused node-bad-reg";
  }

  Off = 0;
  for (I = 0; I < NumWin; I++) {
    /* the name must end with a NUL before NamesSize: no read past the property */
    for (Len = 0; (Off + Len < NamesSize) && (Names[Off + Len] != 0); Len++) {
    }

    if (Off + Len >= NamesSize) {
      return "refused node-bad-names";           /* unterminated, or fewer names than windows */
    }

    for (J = 0; J < I; J++) {
      if (StrEq (Seen[J], Names + Off)) {
        return "refused node-dup-name";
      }
    }

    Seen[I] = Names + Off;
    if (StrEq (Names + Off, "dwc3")) {
      Cfg->HaveDwc3 = 1;
      Cfg->Dwc3Base = ((WUH_U64)Be32 (Reg + 16 * I) << 32) | Be32 (Reg + 16 * I + 4);
      Cfg->Dwc3Len  = ((WUH_U64)Be32 (Reg + 16 * I + 8) << 32) | Be32 (Reg + 16 * I + 12);
    } else if (StrEq (Names + Off, "dart0")) {
      Cfg->HaveDart0 = 1;
    } else if (StrEq (Names + Off, "dart1")) {
      Cfg->HaveDart1 = 1;
    }

    Off += Len + 1;
  }

  if (Off != NamesSize) {
    return "refused node-bad-names";             /* more names than windows */
  }

  return 0;
}

static const char *SpeedName (unsigned S)
{
  switch (S) {
    case 1:  return "fs";
    case 2:  return "ls";
    case 3:  return "hs";
    case 4:  return "ss";
    case 5:  return "ssp";
    case 0:  return "none";
    default: return "?";
  }
}

/* The ID must read the same after a reset (stop rule of the ladder); only profiles other than 0 read it again. */
static int SameId (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  WUH_U32  V = Rd (Cfg, Io, WUH_DWC3_GSNPSID);

  if (V == R->Gsnpsid) {
    return 1;
  }

  Fail (R, "devfault gsnpsid-after-reset", V, 1);
  return 0;
}

static void SetBits (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, unsigned Off, WUH_U32 Set, WUH_U32 ClearMask)
{
  WUH_U32  V = Rd (Cfg, Io, Off);

  Wr (Cfg, Io, R, Off, V, (V | Set) & ~ClearMask);
}

/* The GCTL bits of U-Boot's core init (profiles UBOOT and LINUX): SCALEDOWN and DISSCRAMBLE cleared, DSBLCLKGTNG too if
 * GHWPARAMS1 offers clock gating. 0 = failed (the line is written). */
static int GctlInit (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  WUH_U32  G;
  WUH_U32  Clear;

  Clear = WUH_GCTL_SCALEDOWN_MASK | WUH_GCTL_DISSCRAMBLE;
  if (WUH_HWPARAMS1_PWROPT (Rd (Cfg, Io, WUH_DWC3_GHWPARAMS1)) == WUH_PWROPT_CLOCK_GATING) {
    Clear |= WUH_GCTL_DSBLCLKGTNG;
  }

  SetBits (Cfg, Io, R, WUH_DWC3_GCTL, 0, Clear);
  G = Rd (Cfg, Io, WUH_DWC3_GCTL);
  if (G & Clear) {
    Fail (R, "devfault gctl-init", G, 1);
    return 0;
  }

  return 1;
}

int WuhPrologue (const WUH_CFG *Cfg, const WUH_IO *Io)
{
  static WUH_RESULT  R;                 /* only for Wr's refusal count */
  WUH_CFG            C = *Cfg;
  WUH_U32            V;
  int                Ok = 1;

  C.Profile = WUH_PROFILE_LINUX;
  V   = Rd (&C, Io, WUH_DWC3_GUSB2PHYCFG);
  Ok &= Wr (&C, Io, &R, WUH_DWC3_GUSB2PHYCFG, V, V & ~WUH_SUSPHY_U2);
  V   = Rd (&C, Io, WUH_DWC3_GUSB3PIPECTL);
  Ok &= Wr (&C, Io, &R, WUH_DWC3_GUSB3PIPECTL, V, V & ~WUH_SUSPHY_U3);
  V   = Rd (&C, Io, WUH_DWC3_GCTL);
  Ok &= Wr (&C, Io, &R, WUH_DWC3_GCTL, V, (V & ~WUH_GCTL_PRTCAPDIR_MASK) | (WUH_PRTCAPDIR_DEVICE << WUH_GCTL_PRTCAPDIR_SHIFT));
  Ok &= (Rd (&C, Io, WUH_DWC3_GUSB2PHYCFG) & WUH_SUSPHY_U2) == 0;
  Ok &= (Rd (&C, Io, WUH_DWC3_GUSB3PIPECTL) & WUH_SUSPHY_U3) == 0;
  Ok &= (Rd (&C, Io, WUH_DWC3_GCTL) & WUH_GCTL_PRTCAPDIR_MASK) == (WUH_PRTCAPDIR_DEVICE << WUH_GCTL_PRTCAPDIR_SHIFT);
  return Ok;
}

/* UBOOT profile: core and PHY soft reset in U-Boot's order, then the GCTL bits of its core init. 0 = failed (the line is written). */
static int UBootReset (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  WUH_U32  G;
  WUH_U32  U2;
  WUH_U32  U3;

  SetBits (Cfg, Io, R, WUH_DWC3_GCTL, WUH_GCTL_CORESOFTRESET, 0);
  SetBits (Cfg, Io, R, WUH_DWC3_GUSB3PIPECTL, WUH_PHYSOFTRST, 0);
  SetBits (Cfg, Io, R, WUH_DWC3_GUSB2PHYCFG, WUH_PHYSOFTRST, 0);
  Io->Delay (Io->Ctx, WUH_UBOOT_RESET_US);
  SetBits (Cfg, Io, R, WUH_DWC3_GUSB3PIPECTL, 0, WUH_PHYSOFTRST);
  SetBits (Cfg, Io, R, WUH_DWC3_GUSB2PHYCFG, 0, WUH_PHYSOFTRST);
  Io->Delay (Io->Ctx, WUH_UBOOT_RESET_US);
  SetBits (Cfg, Io, R, WUH_DWC3_GCTL, 0, WUH_GCTL_CORESOFTRESET);
  U3 = Rd (Cfg, Io, WUH_DWC3_GUSB3PIPECTL);
  U2 = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  G  = Rd (Cfg, Io, WUH_DWC3_GCTL);
  if (((U2 | U3) & WUH_PHYSOFTRST) || (G & WUH_GCTL_CORESOFTRESET)) {
    Fail2 (R, "devfault reset-bits gctl", G, 1, 1, U2, U3);
    return 0;
  }

  if (!SameId (Cfg, Io, R)) {
    return 0;
  }

  return GctlInit (Cfg, Io, R);
}

/* CAPLENGTH if it is usable, else 0. */
static WUH_U32 CapLength (const WUH_CFG *Cfg, const WUH_IO *Io)
{
  WUH_U32  Cap = Rd (Cfg, Io, 0) & 0xff;

  return ((Cap >= WUH_XHCI_CAPLENGTH_MIN) && (Cap <= WUH_XHCI_CAPLENGTH_MAX) && ((Cap & 3) == 0)) ? Cap : 0;
}

int WuhResetAllowed (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  /* read as the ladder's OpStatus does, no CAPLENGTH check: in device mode the block may read 0 (model HF-56), and rung A goes on */
  WUH_U32  Cap = Rd (Cfg, Io, 0);
  WUH_U32  Cmd = (Cap != 0xffffffffu) ? Rd (Cfg, Io, (Cap & 0xff) + WUH_OP_USBCMD) : 0xffffffffu;
  WUH_U32  Sts = (Cap != 0xffffffffu) ? Rd (Cfg, Io, (Cap & 0xff) + WUH_OP_USBSTS) : 0xffffffffu;
  int      Host;
  int      Refused;
  LINE     L;

  if ((Cmd != 0xffffffffu) && ((Cmd & WUH_USBCMD_RS) == 0) && ((Sts & WUH_USBSTS_HCH) != 0)) {
    return 1;
  }

  /* the one exception (ladder rung A, RunRung): a core still in device mode with Run/Stop = 0 */
  Host    = ((Rd (Cfg, Io, WUH_DWC3_GCTL) & WUH_GCTL_PRTCAPDIR_MASK) >> WUH_GCTL_PRTCAPDIR_SHIFT) == WUH_PRTCAPDIR_HOST;
  Refused = Host || (Cmd == 0xffffffffu) || ((Cmd & WUH_USBCMD_RS) != 0);
  L       = NewLine (R);
  LStr (&L, Refused ? "dwc3 host FAIL not halted: no reset usbcmd=" : "dwc3 device mode, R/S=0: usbcmd=");
  LHex (&L, Cmd, 8);
  LStr (&L, " usbsts=");
  LHex (&L, Sts, 8);
  return !Refused;
}

unsigned WuhPowerPorts (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  WUH_U32   Op    = CapLength (Cfg, Io);
  unsigned  Ports = (Op != 0) ? Rd (Cfg, Io, WUH_XHCI_HCSPARAMS1) >> 24 : 0;
  WUH_U32   Wrote = 0;
  unsigned  Set   = 0;
  unsigned  Failed = 0;
  unsigned  I;
  LINE      L;

  if ((Ports == 0) || (Ports > WUH_MAX_PORTS_READ)) {
    L = NewLine (R);
    LStr (&L, "port power FAIL: bad capability registers");
    return 1;
  }

  for (I = 0; I < Ports; I++) {
    WUH_U32  V = Rd (Cfg, Io, Op + WUH_OP_PORTSC + 0x10 * I);

    if ((V != 0xffffffffu) && ((V & WUH_PORTSC_PP) == 0)) {
      /* the one xHCI write of this file: PP plus what a write must keep; every RW1C bit and PED are written 0 */
      Io->Write32 (Io->Ctx, Cfg->Dwc3Base + Op + WUH_OP_PORTSC + 0x10 * I, (V & (WUH_PORTSC_RO_MASK | WUH_PORTSC_RWS_MASK)) | WUH_PORTSC_PP);
      Wrote |= 1u << I;
      Set++;
    }
  }

  if (Wrote != 0) {
    Io->Delay (Io->Ctx, WUH_PP_SETTLE_US);
    for (I = 0; I < Ports; I++) {
      if (((Wrote & (1u << I)) != 0) && ((Rd (Cfg, Io, Op + WUH_OP_PORTSC + 0x10 * I) & WUH_PORTSC_PP) == 0)) {
        Failed++;
      }
    }
  }

  L = NewLine (R);
  LStr (&L, (Failed != 0) ? "port power FAIL ports=" : "port power ports=");
  LDec (&L, Ports);
  LStr (&L, " set=");
  LDec (&L, Set);
  LStr (&L, " fail=");
  LDec (&L, Failed);
  return Failed;
}

void WuhRun (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  unsigned  I;
  unsigned  Off;
  WUH_U32   V;
  WUH_U32   Cap;
  WUH_U32   Op;
  LINE      L;
  int       Clear;
  const char  *Fam;

  for (I = 0; I < sizeof (*R); I++) {
    ((unsigned char *)R)[I] = 0;
  }

  /* Preconditions: nothing is read or written unless the layer said host, powered the DWC3 and both DARTs, and the windows are sane. */
  {
    const char  *Why = WuhCheck (Cfg);

    if (Why != 0) {
      Refuse (R, Why);
      return;
    }
  }

  /* 1. identification */
  R->Gsnpsid = Rd (Cfg, Io, WUH_DWC3_GSNPSID);
  switch (R->Gsnpsid >> 16) {
    case WUH_GSNPSID_USB3:  Fam = "usb3"; break;
    case WUH_GSNPSID_USB31: Fam = "usb31"; break;
    case WUH_GSNPSID_USB32: Fam = "usb32"; break;
    default:                Fam = 0; break;
  }

  if (Fam == 0) {
    Fail (R, "unsupported gsnpsid", R->Gsnpsid, 1);
    return;
  }

  L = NewLine (R);
  LStr (&L, "dwc3 gsnpsid=0x");
  LHex (&L, R->Gsnpsid, 8);
  LStr (&L, " ");
  LStr (&L, Fam);

  /* 2. core soft reset through DCTL.CSFTRST [verified: Linux dwc3_core_soft_reset, facts note 2]: one write that clears RUN_STOP and sets
   *    CSFTRST, then poll until CSFTRST reads 0 (10 x 20 ms). Before PRTCAPDIR = host. No GCTL bit 11, no PHYSOFTRST. The UBOOT profile does UBootReset() instead. */
  if (Cfg->Profile == WUH_PROFILE_UBOOT) {
    if (!UBootReset (Cfg, Io, R)) {
      return;
    }
  } else {
    V = Rd (Cfg, Io, WUH_DWC3_DCTL);
    Wr (Cfg, Io, R, WUH_DWC3_DCTL, V, (V | WUH_DCTL_CSFTRST) & ~WUH_DCTL_RUN_STOP);
    Clear = 0;
    for (Off = 0; Off < WUH_RESET_POLLS; Off++) {
      R->Dctl = Rd (Cfg, Io, WUH_DWC3_DCTL);
      if ((R->Dctl & WUH_DCTL_CSFTRST) == 0) {
        Clear = 1;
        break;
      }

      Io->Delay (Io->Ctx, WUH_RESET_STEP_US);
    }

    if (!Clear) {
      Fail (R, "timeout dwc3-reset dctl", R->Dctl, 1);        /* the value read on the last poll */
      return;
    }

    if ((Cfg->Profile != WUH_PROFILE_DEFAULT) && (!SameId (Cfg, Io, R) || !GctlInit (Cfg, Io, R))) {
      return;
    }
  }

  L = NewLine (R);
  LStr (&L, "dwc3 reset ok");

  /* 2x. opt-in [hypothesis, default OFF]: the Apple vendor block, before PRTCAPDIR as in dwc3-apple.c [verified: order, facts note 1.3] */
  if (VendorOn (Cfg)) {
    Wr (Cfg, Io, R, WUH_VND_CD38, WUH_VND_CD38_VAL, WUH_VND_CD38_VAL);
    Wr (Cfg, Io, R, WUH_VND_CD3C, WUH_VND_CD3C_VAL, WUH_VND_CD3C_VAL);
    V = Rd (Cfg, Io, WUH_VND_CD40);
    Wr (Cfg, Io, R, WUH_VND_CD40, V, (V & ~WUH_VND_CD40_MASK) | WUH_VND_CD40_VAL);
  }

  /* LINUX profile (the ladder): read the vendor words back and say so when they differ. Not a stop: they may be write-only
   * [hypothesis]. */
  if (Cfg->Profile == WUH_PROFILE_LINUX) {
    WUH_U32  A = Rd (Cfg, Io, WUH_VND_CD38);
    WUH_U32  B = Rd (Cfg, Io, WUH_VND_CD3C);
    WUH_U32  C = Rd (Cfg, Io, WUH_VND_CD40);

    if ((A != WUH_VND_CD38_VAL) || (B != WUH_VND_CD3C_VAL) || ((C & WUH_VND_CD40_MASK) != WUH_VND_CD40_VAL)) {
      L = NewLine (R);
      LStr (&L, "dwc3 vendor mismatch cd38=");
      LHex (&L, A, 8);
      LStr (&L, " cd3c=");
      LHex (&L, B, 8);
      LStr (&L, " cd40=");
      LHex (&L, C, 8);
    }
  }

  /* 3. PRTCAPDIR = host, read back */
  V = Rd (Cfg, Io, WUH_DWC3_GCTL);
  R->HostWritten = 1;                              /* from here on every FAIL line says the core was left in host mode */
  Wr (Cfg, Io, R, WUH_DWC3_GCTL, V, (V & ~WUH_GCTL_PRTCAPDIR_MASK) | (WUH_PRTCAPDIR_HOST << WUH_GCTL_PRTCAPDIR_SHIFT));
  R->Gctl = Rd (Cfg, Io, WUH_DWC3_GCTL);
  if (((R->Gctl & WUH_GCTL_PRTCAPDIR_MASK) >> WUH_GCTL_PRTCAPDIR_SHIFT) != WUH_PRTCAPDIR_HOST) {
    Fail (R, "devfault gctl", R->Gctl, 1);
    return;
  }

  L = NewLine (R);
  LStr (&L, "dwc3 gctl=");
  LHex (&L, R->Gctl, 8);
  LStr (&L, " prtcapdir=host");

  /* 4. [verified: facts note 1.1/1.2/4] GFLADJ and GSBUSCFG0/1: NO write (the device tree supplies none), read once and reported.
   *    GUSB2PHYCFG.SUSPHY is set AFTER PRTCAPDIR = host (dwc3-apple.c order); GUSB3PIPECTL.SUSPHY only with Cfg->Usb3Susphy [hypothesis]. */
  R->Gfladj    = Rd (Cfg, Io, WUH_DWC3_GFLADJ);
  R->Gsbuscfg0 = Rd (Cfg, Io, WUH_DWC3_GSBUSCFG0);
  R->Gsbuscfg1 = Rd (Cfg, Io, WUH_DWC3_GSBUSCFG1);
  L = NewLine (R);
  LStr (&L, "dwc3 gfladj=");
  LHex (&L, R->Gfladj, 8);
  LStr (&L, " sbus0=");
  LHex (&L, R->Gsbuscfg0, 8);
  LStr (&L, " sbus1=");
  LHex (&L, R->Gsbuscfg1, 8);

  if (Cfg->Profile != WUH_PROFILE_UBOOT) {                 /* UBOOT leaves SUSPHY as found */
    V = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
    Wr (Cfg, Io, R, WUH_DWC3_GUSB2PHYCFG, V, V | WUH_SUSPHY_U2);
    if (Usb3SusphyOn (Cfg)) {
      V = Rd (Cfg, Io, WUH_DWC3_GUSB3PIPECTL);
      Wr (Cfg, Io, R, WUH_DWC3_GUSB3PIPECTL, V, V | WUH_SUSPHY_U3);
    }
  }

  R->Gusb2 = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  R->Gusb3 = Rd (Cfg, Io, WUH_DWC3_GUSB3PIPECTL);
  if ((Cfg->Profile == WUH_PROFILE_LINUX) && (((R->Gusb2 & WUH_SUSPHY_U2) == 0) || ((R->Gusb3 & WUH_SUSPHY_U3) == 0))) {
    Fail2 (R, "susphy read-back", 0, 0, 1, R->Gusb2, R->Gusb3);
    return;
  }
  L = NewLine (R);
  LStr (&L, "dwc3 u2=");
  LHex (&L, R->Gusb2, 8);
  LStr (&L, " u3=");
  LHex (&L, R->Gusb3, 8);

  /* 5. xHCI: capability length, then wait for HCH = 1 and CNR = 0, then require USBCMD R/S = 0 and INTE = 0 (read only). */
  Cap          = Rd (Cfg, Io, 0);
  R->CapLength = Cap & 0xff;
  R->HciVersion = Cap >> 16;
  if ((R->CapLength < WUH_XHCI_CAPLENGTH_MIN) || (R->CapLength > WUH_XHCI_CAPLENGTH_MAX) || ((R->CapLength & 3) != 0)) {
    Fail (R, "devfault caplength", R->CapLength, 1);
    return;
  }

  Op = R->CapLength;
  Clear = 0;
  for (Off = 0; Off < WUH_READY_POLLS; Off++) {
    R->Usbsts = Rd (Cfg, Io, Op + WUH_OP_USBSTS);
    if (((R->Usbsts & WUH_USBSTS_HCH) != 0) && ((R->Usbsts & WUH_USBSTS_CNR) == 0)) {
      Clear = 1;
      break;
    }

    Io->Delay (Io->Ctx, WUH_POLL_STEP_US);
  }

  if (!Clear) {
    Fail (R, "timeout xhci-ready", R->Usbsts, 1);
    return;
  }

  R->Usbcmd = Rd (Cfg, Io, Op + WUH_OP_USBCMD);
  if ((R->Usbcmd & (WUH_USBCMD_RS | WUH_USBCMD_INTE)) != 0) {
    Fail (R, "devfault usbcmd", R->Usbcmd, 1);
    return;
  }

  /* 6. capability and port registers, read only */
  R->Hcsparams1 = Rd (Cfg, Io, WUH_XHCI_HCSPARAMS1);
  R->Hccparams1 = Rd (Cfg, Io, WUH_XHCI_HCCPARAMS1);
  R->MaxPorts   = R->Hcsparams1 >> 24;
  R->PortsRead  = (R->MaxPorts < WUH_MAX_PORTS_READ) ? R->MaxPorts : WUH_MAX_PORTS_READ;
  for (I = 0; I < R->PortsRead; I++) {
    R->PortSc[I] = Rd (Cfg, Io, Op + WUH_OP_PORTSC + 0x10 * I);
  }

  /* 7. the lines */
  L = NewLine (R);
  LStr (&L, "xhci caplength=");
  LHex (&L, R->CapLength, 2);
  LStr (&L, " hciversion=");
  LHex (&L, R->HciVersion, 4);
  LStr (&L, " HCH=1 CNR=0");
  L = NewLine (R);
  LStr (&L, "xhci hcsparams1=");
  LHex (&L, R->Hcsparams1, 8);
  LStr (&L, " hccparams1=");
  LHex (&L, R->Hccparams1, 8);
  LStr (&L, " AC64=");
  LDec (&L, R->Hccparams1 & 1);
  L = NewLine (R);
  LStr (&L, "xhci usbcmd=");
  LHex (&L, R->Usbcmd, 8);
  LStr (&L, " usbsts=");
  LHex (&L, R->Usbsts, 8);
  LStr (&L, " ports=");
  LDec (&L, R->MaxPorts);
  for (I = 0; I < R->PortsRead; I++) {
    V = R->PortSc[I];
    L = NewLine (R);
    LStr (&L, "port");
    LDec (&L, I);
    LStr (&L, " portsc=");
    LHex (&L, V, 8);
    LStr (&L, " CCS=");
    LDec (&L, V & 1);
    LStr (&L, " PED=");
    LDec (&L, (V >> 1) & 1);
    LStr (&L, " speed=");
    LStr (&L, SpeedName ((V >> 10) & 0xf));
  }

  L = NewLine (R);
  LStr (&L, "dwc3 host ok");
  R->Ok = 1;
}

#ifdef WATARI_M1_SUSPHY_TRIAL
/* SUSPHY trial (opt-in test build only, docs/adr/draft-usb2-phy-host-window.md recommendation 1): clear ONLY bit 6 of GUSB2PHYCFG, through
 * the same write guard as every other write, and read it back. -1: the read gave all ones, nothing written; 0: the read-back differs
 * from the value written; 1: done. */
int WuhSusphyClear (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, WUH_U32 *Old, WUH_U32 *New)
{
  *Old = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  *New = *Old;
  if (*Old == 0xffffffffu) {
    return -1;
  }

  Wr (Cfg, Io, R, WUH_DWC3_GUSB2PHYCFG, *Old, *Old & ~WUH_SUSPHY_U2);
  *New = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  return (*New == (*Old & ~WUH_SUSPHY_U2)) ? 1 : 0;
}
#endif
