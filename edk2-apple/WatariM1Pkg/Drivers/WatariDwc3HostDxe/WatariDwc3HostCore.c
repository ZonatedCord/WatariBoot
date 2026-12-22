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

static LINE LineAt (WUH_RESULT *R, unsigned Index)
{
  LINE  L;

  L.P    = R->Lines[Index];
  L.N    = 0;
  L.P[0] = 0;
  LStr (&L, "USB: ");
  return L;
}

static LINE NewLine (WUH_RESULT *R)
{

  if (R->NumLines >= WUH_MAX_LINES) {
    R->NumLines = WUH_MAX_LINES - 1;           /* never happens (the budget is 42, the longest run uses 41), and a full table overwrites the last line */
  }

  return LineAt (R, R->NumLines++);
}

/* The one place a register is written. DCTL, GCTL and GUSB2PHYCFG are allowed; GUSB3PIPECTL only with Cfg->Usb3Susphy and the three vendor
 * offsets only with Cfg->VendorCio (both default off). Anything else is refused and counted (a bug, the tests assert BadWrites == 0),
 * so no code path of this file can reach USBCMD or any other xHCI register. */
static int Wr (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, unsigned Off, WUH_U32 V)
{
  int  Allowed;

  Allowed = (Off == WUH_DWC3_DCTL) || (Off == WUH_DWC3_GCTL) || (Off == WUH_DWC3_GUSB2PHYCFG) ||
            ((Off == WUH_DWC3_GUSB3PIPECTL) && Cfg->Usb3Susphy) ||
            (((Off == WUH_VND_CD38) || (Off == WUH_VND_CD3C) || (Off == WUH_VND_CD40)) && Cfg->VendorCio);
  if (!Allowed) {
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

  /* Defence in depth: with the 16 KB alignment rule below, any length >= WUH_DWC3_MIN_LEN (0xcd00) is already >= 0x10000, so this check
   * cannot fire today; it documents the requirement should the alignment or the minimum ever change. */
  if (Cfg->VendorCio && (Cfg->Dwc3Len < WUH_VND_MIN_LEN)) {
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

static void PortName (LINE *L, unsigned I)
{
  LStr (L, "port");
  LDec (L, I + 1);                                 /* 1-based, as macOS and the xHCI specification count root ports */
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

/* The two lines of port I, rewritten in place (the block stays still: the same number of lines for the whole hold). */
static void PortLines (WUH_RESULT *R, unsigned I)
{
  WUH_U32  V = R->PortSc[I];
  LINE     L;

  L = LineAt (R, R->PortLine + 2 * I);
  PortName (&L, I);
  LStr (&L, R->PortProto[I] == 2 ? " usb2" : (R->PortProto[I] == 3 ? " usb3" : " usb?"));
  LStr (&L, " first=");
  LHex (&L, R->PortFirst[I], 8);
  LStr (&L, " latest=");
  LHex (&L, V, 8);
  if (R->PortChangeMs[I] == WUH_NO_CHANGE) {
    LStr (&L, " no change");
  } else {
    LStr (&L, " change@");
    LDec (&L, R->PortChangeMs[I]);
    LStr (&L, "ms");
  }

  L = LineAt (R, R->PortLine + 2 * I + 1);
  PortName (&L, I);
  if (V == WUH_ALL_ONES) {
    LStr (&L, " reads all-ones (no data)");
  } else {
    LStr (&L, " CCS=");
    LDec (&L, V & 1);
    LStr (&L, " PED=");
    LDec (&L, (V >> 1) & 1);
    LStr (&L, " speed=");
    LStr (&L, SpeedName ((V >> 10) & 0xf));
    LStr (&L, " PLS=");
    LDec (&L, (V >> 5) & 0xf);
  }

  LStr (&L, " ccs-seen=");
  LDec (&L, R->PortCcsSeen[I]);
}

/* xHCI extended capabilities, Supported Protocol (ID 2) [verified: xHCI 1.2 sections 7 and 7.2]: which root ports are USB2 and which
 * USB3. Reads only. Every dword read lies in [0x20, limit), limit = the start of the DWC3 global block (or the window's end if lower);
 * at most WUH_XECP_MAX capabilities are followed; the pointer only moves forward. */
static void ReadProtocols (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R)
{
  unsigned  Limit;
  unsigned  Off;
  unsigned  N;
  unsigned  P;

  Limit = (Cfg->Dwc3Len < WUH_DWC3_GSBUSCFG0) ? (unsigned)Cfg->Dwc3Len : WUH_DWC3_GSBUSCFG0;
  Off   = (R->Hccparams1 >> 16) * 4;
  for (N = 0; N < WUH_XECP_MAX; N++) {
    WUH_U32   Head;
    unsigned  Next;

    if ((Off < WUH_XHCI_CAPLENGTH_MIN) || (Off + 4 > Limit)) {
      return;
    }

    Head = Rd (Cfg, Io, Off);
    if (Head == WUH_ALL_ONES) {
      return;
    }

    if (((Head & 0xff) == WUH_XECP_PROTOCOL) && (Off + 12 <= Limit) && (Rd (Cfg, Io, Off + 4) == WUH_XECP_NAME_USB)) {
      WUH_U32   Range = Rd (Cfg, Io, Off + 8);
      unsigned  First = Range & 0xff;                      /* 1-based */
      unsigned  Count = (Range >> 8) & 0xff;

      for (P = First; (First != 0) && (P < First + Count) && (P <= R->PortsRead); P++) {
        R->PortProto[P - 1] = (unsigned char)(Head >> 24);
      }
    }

    Next = (Head >> 8) & 0xff;
    if (Next == 0) {
      return;
    }

    Off += Next * 4;
  }
}

unsigned WuhPortsWatch (const WUH_CFG *Cfg, const WUH_IO *Io, WUH_RESULT *R, WUH_U32 ElapsedMs)
{
  unsigned  I;
  unsigned  Changed = 0;

  if (!R->Ok) {
    return 0;
  }

  for (I = 0; I < R->PortsRead; I++) {
    WUH_U32  V = Rd (Cfg, Io, R->CapLength + WUH_OP_PORTSC + 0x10 * I);

    if (V != R->PortSc[I]) {
      Changed |= 1u << I;
    }

    R->PortSc[I] = V;
    if (V != WUH_ALL_ONES) {
      R->PortCcsSeen[I] |= (unsigned char)(V & 1);
      if ((V != R->PortFirst[I]) && (R->PortChangeMs[I] == WUH_NO_CHANGE)) {
        R->PortChangeMs[I] = ElapsedMs;
      }
    }

    PortLines (R, I);
  }

  return Changed;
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
   *    CSFTRST, then poll until CSFTRST reads 0 (10 x 20 ms). Before PRTCAPDIR = host. No GCTL bit 11, no PHYSOFTRST. */
  V = Rd (Cfg, Io, WUH_DWC3_DCTL);
  Wr (Cfg, Io, R, WUH_DWC3_DCTL, (V | WUH_DCTL_CSFTRST) & ~WUH_DCTL_RUN_STOP);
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

  L = NewLine (R);
  LStr (&L, "dwc3 reset ok");

  /* 2x. opt-in [hypothesis, default OFF]: the Apple vendor block, before PRTCAPDIR as in dwc3-apple.c [verified: order, facts note 1.3] */
  if (Cfg->VendorCio) {
    Wr (Cfg, Io, R, WUH_VND_CD38, WUH_VND_CD38_VAL);
    Wr (Cfg, Io, R, WUH_VND_CD3C, WUH_VND_CD3C_VAL);
    V = Rd (Cfg, Io, WUH_VND_CD40);
    Wr (Cfg, Io, R, WUH_VND_CD40, (V & ~WUH_VND_CD40_MASK) | WUH_VND_CD40_VAL);
  }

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

  V = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  Wr (Cfg, Io, R, WUH_DWC3_GUSB2PHYCFG, V | WUH_SUSPHY_U2);
  if (Cfg->Usb3Susphy) {
    V = Rd (Cfg, Io, WUH_DWC3_GUSB3PIPECTL);
    Wr (Cfg, Io, R, WUH_DWC3_GUSB3PIPECTL, V | WUH_SUSPHY_U3);
  }

  R->Gusb2 = Rd (Cfg, Io, WUH_DWC3_GUSB2PHYCFG);
  R->Gusb3 = Rd (Cfg, Io, WUH_DWC3_GUSB3PIPECTL);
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
    V                  = Rd (Cfg, Io, Op + WUH_OP_PORTSC + 0x10 * I);
    R->PortSc[I]       = V;
    R->PortFirst[I]    = V;
    R->PortChangeMs[I] = WUH_NO_CHANGE;
    R->PortCcsSeen[I]  = (V != WUH_ALL_ONES) ? (unsigned char)(V & 1) : 0;
  }

  ReadProtocols (Cfg, Io, R);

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
  R->PortLine = R->NumLines;
  for (I = 0; I < R->PortsRead; I++) {
    (void)NewLine (R);
    (void)NewLine (R);
    PortLines (R, I);
  }

  L = NewLine (R);
  LStr (&L, "dwc3 host ok");
  R->Ok = 1;
}
