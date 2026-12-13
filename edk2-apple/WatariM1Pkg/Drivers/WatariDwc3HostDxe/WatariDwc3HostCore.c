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
    R->NumLines = WUH_MAX_LINES - 1;           /* never happens (the budget is 24), and a full table overwrites the last line */
  }

  L.P    = R->Lines[R->NumLines++];
  L.N    = 0;
  L.P[0] = 0;
  LStr (&L, "USB: ");
  return L;
}

/* The one place a register is written. Only the three DWC3 offsets below are allowed; anything else is refused and counted
 * (a bug, the tests assert BadWrites == 0), so no code path of this file can reach USBCMD or any other xHCI register. */
static int Wr (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, unsigned Off, WUH_U32 V)
{
  if ((Off != WUH_DWC3_GCTL) && (Off != WUH_DWC3_GUSB2PHYCFG) && (Off != WUH_DWC3_GUSB3PIPECTL)) {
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

void WuhRun (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  unsigned  I;
  unsigned  Off;
  WUH_U32   V;
  WUH_U32   Cap;
  WUH_U32   Op;
  const WUH_U32  ResetOffs[3] = { WUH_DWC3_GCTL, WUH_DWC3_GUSB2PHYCFG, WUH_DWC3_GUSB3PIPECTL };
  const WUH_U32  ResetBits[3] = { WUH_GCTL_CORESOFTRESET, WUH_PHYSOFTRST, WUH_PHYSOFTRST };
  LINE      L;
  int       Clear;
  const char  *Fam;
  WUH_U32   Last[3];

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

  /* 2. soft reset [hypothesis: the bits and the order, see the header; newer cores use DCTL.CSFTRST]: assert core and the two PHY interface resets, settle, release, read back that all three are clear. */
  for (I = 0; I < 3; I++) {
    V = Rd (Cfg, Io, ResetOffs[I]);
    Wr (Cfg, Io, R, ResetOffs[I], V | ResetBits[I]);
  }

  Io->Delay (Io->Ctx, WUH_RESET_SETTLE_US);
  for (I = 0; I < 3; I++) {
    V = Rd (Cfg, Io, ResetOffs[I]);
    Wr (Cfg, Io, R, ResetOffs[I], V & ~ResetBits[I]);
  }

  Clear = 0;
  for (Off = 0; Off < WUH_RESET_POLLS; Off++) {
    Last[0] = Rd (Cfg, Io, ResetOffs[0]);
    Last[1] = Rd (Cfg, Io, ResetOffs[1]);
    Last[2] = Rd (Cfg, Io, ResetOffs[2]);
    Clear   = 1;
    for (I = 0; I < 3; I++) {
      if ((Last[I] & ResetBits[I]) != 0) {
        Clear = 0;
      }
    }

    if (Clear) {
      break;
    }

    Io->Delay (Io->Ctx, WUH_POLL_STEP_US);
  }

  if (!Clear) {
    Fail2 (R, "timeout dwc3-reset gctl", Last[0], 1, 1, Last[1], Last[2]);   /* the values read on the last poll */
    return;
  }

  L = NewLine (R);
  LStr (&L, "dwc3 reset ok");

  /* 3. PRTCAPDIR = host, read back */
  V = Rd (Cfg, Io, WUH_DWC3_GCTL);
  R->HostWritten = 1;                              /* from here on every FAIL line says the core was left in host mode */
  Wr (Cfg, Io, R, WUH_DWC3_GCTL, (V & ~WUH_GCTL_PRTCAPDIR_MASK) | (WUH_PRTCAPDIR_HOST << WUH_GCTL_PRTCAPDIR_SHIFT));
  R->Gctl = Rd (Cfg, Io, WUH_DWC3_GCTL);
  if (((R->Gctl & WUH_GCTL_PRTCAPDIR_MASK) >> WUH_GCTL_PRTCAPDIR_SHIFT) != WUH_PRTCAPDIR_HOST) {
    Fail (R, "devfault gctl", R->Gctl, 1);
    return;
  }

  L = NewLine (R);
  LStr (&L, "dwc3 gctl=");
  LHex (&L, R->Gctl, 8);
  LStr (&L, " prtcapdir=host");

  /* 4. FLADJ / GSBUSCFG / early SUSPHY: skipped in G2. The design gives no values and there is no source for them; step 5 shows
   *    whether the controller comes up without. A later gate adds them with values from a verified source. */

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
