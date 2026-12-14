/** @file
  Watari Boot, watari-usb U-1: the pure part of WatariUsbPlatformLib (node parser, status words, panel line formatter).
  No libc, no EDK2 library, no boot services: built into the EDK2 library and into the host tests (-DWUPL_HOST).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Library/WatariUsbPlatformLib.h>

static WUPL_U32 Be32 (WUPL_CONST unsigned char *P)
{
  return ((WUPL_U32)P[0] << 24) | ((WUPL_U32)P[1] << 16) | ((WUPL_U32)P[2] << 8) | P[3];
}

static WUPL_BOOL StrEq (WUPL_CONST char *A, WUPL_CONST char *B)
{
  while (*A != 0 && *A == *B) {
    A++;
    B++;
  }

  return *A == *B;
}

/* Length of the NUL-terminated string at S inside [S, S + Max); Max if there is no NUL (the caller checks). */
static WUPL_U32 BoundedLen (WUPL_CONST char *S, WUPL_U32 Max)
{
  WUPL_U32  L;

  for (L = 0; L < Max && S[L] != 0; L++) {
  }

  return L;
}

WUPL_STATUS WuplParseMode (WUPL_CONST char *Str, WUPL_U32 Size, WUPL_U32 *Mode)
{
  WUPL_U32  L;

  if ((Str == 0) || (Mode == 0)) {
    return WUPL_INVALID_PARAMETER;
  }

  L = BoundedLen (Str, Size);
  if (L >= Size) {
    return WUPL_UNSUPPORTED;                  /* unterminated (or empty property) */
  }

  if (StrEq (Str, "off")) {
    *Mode = WATARI_USB_MODE_OFF;
  } else if (StrEq (Str, "probe")) {
    *Mode = WATARI_USB_MODE_PROBE;
  } else if (StrEq (Str, "host")) {
    *Mode = WATARI_USB_MODE_HOST;
  } else if (StrEq (Str, "dma")) {
    *Mode = WATARI_USB_MODE_DMA;              /* parsed only: nothing in this library enables anything */
  } else {
    return WUPL_UNSUPPORTED;                  /* never guess */
  }

  return WUPL_SUCCESS;
}

WUPL_STATUS WuplParseNode (WUPL_CONST WUPL_NODE_PROPS *P, WATARI_USB_NODE *Node)
{
  WATARI_USB_NODE  N;
  WUPL_U32         Mode;
  WUPL_U32         NumWin;
  WUPL_U32         Off;
  WUPL_U32         I;
  WUPL_U32         J;
  WUPL_U32         Len;
  WUPL_BOOL        HaveDwc3;
  WUPL_CONST char  *Seen[WUPL_MAX_WINDOWS];
  WUPL_CONST unsigned char  *Reg;
  WUPL_STATUS      Status;

  if ((P == 0) || (Node == 0)) {
    return WUPL_INVALID_PARAMETER;
  }

  if (!P->CompatFound) {
    return WUPL_NOT_FOUND;
  }

  N.Mode = 0; N.Ctl = 0; N.Dwc3Base = 0; N.Dwc3Len = 0; N.DartBase[0] = 0; N.DartBase[1] = 0;
  N.Gsiv = 0; N.PoweredMask = 0; N.DmaCoherent = 0; N.RouteIsLayer = 0;

  /* mode (required) */
  if (P->Mode == 0) {
    return WUPL_UNSUPPORTED;
  }

  Status = WuplParseMode (P->Mode, P->ModeSize, &Mode);
  if (Status != WUPL_SUCCESS) {
    return Status;
  }

  N.Mode = Mode;

  /* ctl (required): exactly one u32, 0 or 1 */
  if ((P->Ctl == 0) || (P->CtlSize != 4)) {
    return WUPL_UNSUPPORTED;
  }

  N.Ctl = Be32 ((WUPL_CONST unsigned char *)P->Ctl);
  if (N.Ctl > 1) {
    return WUPL_UNSUPPORTED;
  }

  /* gsiv, powered (optional; a present property of the wrong size is malformed) */
  if (P->Gsiv != 0) {
    if (P->GsivSize != 4) {
      return WUPL_UNSUPPORTED;
    }

    N.Gsiv = Be32 ((WUPL_CONST unsigned char *)P->Gsiv);
  }

  if (P->Powered != 0) {
    if (P->PoweredSize != 4) {
      return WUPL_UNSUPPORTED;
    }

    N.PoweredMask = Be32 ((WUPL_CONST unsigned char *)P->Powered);
  }

  /* reg + reg-names */
  if ((P->Reg == 0) || (P->RegNames == 0)) {
    return WUPL_NOT_FOUND;
  }

  if ((P->AddressCells != 2) || (P->SizeCells != 2)) {
    return WUPL_UNSUPPORTED;
  }

  if ((P->RegSize == 0) || ((P->RegSize % 16) != 0)) {
    return WUPL_UNSUPPORTED;
  }

  NumWin = P->RegSize / 16;
  if (NumWin > WUPL_MAX_WINDOWS) {
    return WUPL_UNSUPPORTED;
  }

  Reg      = (WUPL_CONST unsigned char *)P->Reg;
  Off      = 0;
  HaveDwc3 = 0;
  for (I = 0; I < NumWin; I++) {
    WUPL_U64  Base;
    WUPL_U64  Size;

    Len = BoundedLen (P->RegNames + Off, P->RegNamesSize - Off);   /* Off <= RegNamesSize: see the break below */
    if (Off + Len >= P->RegNamesSize) {
      return WUPL_UNSUPPORTED;                /* unterminated, or fewer names than windows */
    }

    for (J = 0; J < I; J++) {
      if (StrEq (Seen[J], P->RegNames + Off)) {
        return WUPL_UNSUPPORTED;              /* duplicate name */
      }
    }

    Seen[I] = P->RegNames + Off;

    Base = ((WUPL_U64)Be32 (Reg + 16 * I) << 32) | Be32 (Reg + 16 * I + 4);
    Size = ((WUPL_U64)Be32 (Reg + 16 * I + 8) << 32) | Be32 (Reg + 16 * I + 12);
    if ((Size == 0) || ((Base + Size) < Base)) {
      return WUPL_UNSUPPORTED;
    }

    if (StrEq (P->RegNames + Off, "dwc3")) {
      if (Size > 0xFFFFFFFFu) {
        return WUPL_UNSUPPORTED;
      }

      HaveDwc3     = 1;
      N.Dwc3Base   = Base;
      N.Dwc3Len    = (WUPL_U32)Size;
    } else if (StrEq (P->RegNames + Off, "dart0")) {
      N.DartBase[0] = Base;
    } else if (StrEq (P->RegNames + Off, "dart1")) {
      N.DartBase[1] = Base;
    }                                          /* other names: ignored, like the existing drivers */

    Off += Len + 1;
  }

  if (Off != P->RegNamesSize) {
    return WUPL_UNSUPPORTED;                  /* more names than windows */
  }

  if (!HaveDwc3) {
    return WUPL_NOT_FOUND;                    /* a window missing */
  }

  *Node = N;
  return WUPL_SUCCESS;
}

/* ---- panel strings ---- */

WUPL_BOOL WuplStatusIsKnown (WUPL_STATUS S)
{
  return (S == WUPL_SUCCESS) || (S == WUPL_NOT_FOUND) || (S == WUPL_UNSUPPORTED) || (S == WUPL_ACCESS_DENIED) ||
         (S == WUPL_NOT_READY) || (S == WUPL_TIMEOUT) || (S == WUPL_DEVICE_ERROR) || (S == WUPL_INVALID_PARAMETER);
}

WUPL_CONST char *WuplStatusWord (WUPL_STATUS S)
{
  if (S == WUPL_SUCCESS)           { return "ok"; }
  if (S == WUPL_NOT_FOUND)         { return "no-node"; }
  if (S == WUPL_UNSUPPORTED)       { return "unsupported"; }
  if (S == WUPL_ACCESS_DENIED)     { return "locked"; }
  if (S == WUPL_NOT_READY)         { return "not-ready"; }
  if (S == WUPL_TIMEOUT)           { return "timeout"; }
  if (S == WUPL_DEVICE_ERROR)      { return "devfault"; }
  return "badparam";                          /* INVALID_PARAMETER and everything outside the closed set */
}

typedef struct {
  char       *Buf;
  WUPL_U32   Cap;                             /* characters that may still be written (NUL excluded) */
  WUPL_U32   N;
} LINE;

static void Put (LINE *L, WUPL_CONST char *S)
{
  while ((S != 0) && (*S != 0) && (L->N < L->Cap)) {
    L->Buf[L->N++] = *S++;
  }
}

static void PutField (LINE *L, WUPL_CONST char *S)
{
  Put (L, ((S != 0) && (*S != 0)) ? S : "?");
}

WUPL_U32 WuplFormatLine (char *Buf, WUPL_U32 Size, WUPL_CONST char *Module, WUPL_CONST char *Step, WUPL_STATUS Status,
                         WUPL_CONST char *Detail, WUPL_CONST char *Extra)
{
  LINE  L;

  if ((Buf == 0) || (Size == 0)) {
    return 0;
  }

  L.Buf = Buf;
  L.N   = 0;
  L.Cap = ((Size - 1) < WUPL_LINE_MAX) ? (Size - 1) : WUPL_LINE_MAX;

  Put (&L, "USB: ");
  PutField (&L, Module);
  Put (&L, " ");
  PutField (&L, Step);
  if (Status == WUPL_SUCCESS) {
    Put (&L, " ok");
  } else {
    Put (&L, " FAIL ");
    Put (&L, WuplStatusWord (Status));
    if ((Detail != 0) && (*Detail != 0)) {
      Put (&L, " ");
      Put (&L, Detail);
    }
  }

  if ((Extra != 0) && (*Extra != 0)) {
    Put (&L, " ");
    Put (&L, Extra);
  }

  Buf[L.N] = 0;
  return L.N;
}
