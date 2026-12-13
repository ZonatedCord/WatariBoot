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

static void Fail (WUH_RESULT *R, const char *Why, WUH_U32 Value, int WithValue)
{
  LINE  L = NewLine (R);

  LStr (&L, "dwc3 host FAIL ");
  LStr (&L, Why);
  if (WithValue) {
    LStr (&L, "=");
    LHex (&L, Value, 8);
  }

  R->Ok = 0;
}

static void Refuse (WUH_RESULT *R, const char *Why)
{
  Fail (R, Why, 0, 0);
  R->Refused = 1;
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

  for (I = 0; I < sizeof (*R); I++) {
    ((unsigned char *)R)[I] = 0;
  }

  /* Preconditions: nothing is read or written unless the layer said host and powered the DWC3 and both DARTs. */
  if (!Cfg->ModeIsHost) {
    Refuse (R, "refused mode-not-host");
    return;
  }

  if ((Cfg->Powered & WUH_POWERED_ALL) != WUH_POWERED_ALL) {
    Refuse (R, "refused powered-incomplete");
    return;
  }

  if (!Cfg->HaveDwc3 || !Cfg->HaveDart0 || !Cfg->HaveDart1) {
    Refuse (R, "refused window-missing");
    return;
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

  /* 2. soft reset: assert core and the two PHY interface resets, settle, release, read back that all three are clear. */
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
    Clear = 1;
    for (I = 0; I < 3; I++) {
      if ((Rd (Cfg, Io, ResetOffs[I]) & ResetBits[I]) != 0) {
        Clear = 0;
      }
    }

    if (Clear) {
      break;
    }

    Io->Delay (Io->Ctx, WUH_POLL_STEP_US);
  }

  if (!Clear) {
    Fail (R, "timeout dwc3-reset", 0, 0);
    return;
  }

  L = NewLine (R);
  LStr (&L, "dwc3 reset ok");

  /* 3. PRTCAPDIR = host, read back */
  V = Rd (Cfg, Io, WUH_DWC3_GCTL);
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
