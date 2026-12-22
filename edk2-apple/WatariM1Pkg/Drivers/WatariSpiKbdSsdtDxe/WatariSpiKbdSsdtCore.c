/** @file
  Watari Boot, watari-spi-kbd K-7: the pure AML builder of WatariSpiKbdSsdtDxe (see WatariSpiKbdSsdtCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariSpiKbdSsdtCore.h"

typedef struct {
  WSKP_U8     *Buf;
  WSKP_UINTN  Cap;
  WSKP_UINTN  Pos;
  WSKP_BOOL   Overflow;
} AMLW;

static void PutByte (AMLW *W, WSKP_U8 B)
{
  if (W->Pos >= W->Cap) {
    W->Overflow = 1;
    return;
  }

  W->Buf[W->Pos++] = B;
}

static void PutLe (AMLW *W, WSKP_U64 V, WSKP_U32 Bytes)
{
  WSKP_U32  I;

  for (I = 0; I < Bytes; I++) {
    PutByte (W, (WSKP_U8)(V >> (8 * I)));
  }
}

static void PutSeg (AMLW *W, WSKP_CONST char *Name4)
{
  WSKP_U32  I;

  for (I = 0; I < 4; I++) {
    PutByte (W, (WSKP_U8)Name4[I]);
  }
}

static void PutStr (AMLW *W, WSKP_CONST char *S)
{
  PutByte (W, 0x0D);                              /* StringPrefix */
  while (*S != 0) {
    PutByte (W, (WSKP_U8)*S++);
  }

  PutByte (W, 0x00);
}

/* Integer data: ZeroOp, OneOp, or the smallest of Byte/Word/DWord constants. */
static void PutInt (AMLW *W, WSKP_U32 V)
{
  if (V == 0) {
    PutByte (W, 0x00);
  } else if (V == 1) {
    PutByte (W, 0x01);
  } else if (V <= 0xFF) {
    PutByte (W, 0x0A);
    PutLe (W, V, 1);
  } else if (V <= 0xFFFF) {
    PutByte (W, 0x0B);
    PutLe (W, V, 2);
  } else {
    PutByte (W, 0x0C);
    PutLe (W, V, 4);
  }
}

/* A package (Scope, Device, Method, Buffer, Package): PkgBegin reserves three bytes for the length, PkgEnd measures the content, writes the
 * shortest PkgLength encoding (1..3 bytes; ACPI 20.2.4: the value counts its own length bytes) and moves the content left over the unused
 * reserve. Content must be below 0xFFFFF bytes: guaranteed by the table cap. */
static WSKP_UINTN PkgBegin (AMLW *W)
{
  WSKP_UINTN  Mark = W->Pos;

  PutByte (W, 0);
  PutByte (W, 0);
  PutByte (W, 0);
  return Mark;
}

WSKP_UINTN WsskPkgLength (WSKP_UINTN Content, WSKP_U8 Out[3])
{
  WSKP_U32  L;
  WSKP_U32  V;

  if (Content + 3 > 0xFFFFF) {
    return 0;
  }

  if (Content + 1 <= 0x3F) {
    L = 1;
  } else if (Content + 2 <= 0xFFF) {
    L = 2;
  } else {
    L = 3;
  }

  V = (WSKP_U32)(Content + L);
  if (L == 1) {
    Out[0] = (WSKP_U8)V;
  } else if (L == 2) {
    Out[0] = (WSKP_U8)(0x40 | (V & 0xF));
    Out[1] = (WSKP_U8)(V >> 4);
  } else {
    Out[0] = (WSKP_U8)(0x80 | (V & 0xF));
    Out[1] = (WSKP_U8)(V >> 4);
    Out[2] = (WSKP_U8)(V >> 12);
  }

  return L;
}

static void PkgEnd (AMLW *W, WSKP_UINTN Mark)
{
  WSKP_UINTN  Content;
  WSKP_UINTN  I;
  WSKP_UINTN  L;
  WSKP_U8     Enc[3];

  if (W->Overflow) {
    return;
  }

  Content = W->Pos - Mark - 3;
  L       = WsskPkgLength (Content, Enc);
  for (I = 0; I < Content; I++) {                 /* forward copy: the destination is below the source */
    W->Buf[Mark + L + I] = W->Buf[Mark + 3 + I];
  }

  for (I = 0; I < L; I++) {
    W->Buf[Mark + I] = Enc[I];
  }

  W->Pos = Mark + L + Content;
}

/* Name (<seg>, ... : the caller writes the object after this. */
static void NameOp (AMLW *W, WSKP_CONST char *Seg)
{
  PutByte (W, 0x08);
  PutSeg (W, Seg);
}

/* QWordMemory (ResourceConsumer, PosDecode, MinFixed, MaxFixed, NonCacheable, ReadWrite, 0, Base, Base+Size-1, 0, Size, , , , ): 46 bytes. */
static void PutQWordMemory (AMLW *W, WSKP_U64 Base, WSKP_U64 Size)
{
  PutByte (W, 0x8A);          /* large item: QWord Address Space */
  PutLe (W, 43, 2);           /* length after this field: 3 flag bytes + 5 qwords */
  PutByte (W, 0x00);          /* resource type: memory */
  PutByte (W, 0x0D);          /* general flags: consumer, positive decode, min fixed, max fixed */
  PutByte (W, 0x01);          /* type flags: read/write, non-cacheable, address range memory, static */
  PutLe (W, 0, 8);            /* granularity */
  PutLe (W, Base, 8);         /* minimum */
  PutLe (W, Base + Size - 1, 8);   /* maximum */
  PutLe (W, 0, 8);            /* translation offset */
  PutLe (W, Size, 8);         /* length */
}

/* Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive, , , ) { Gsiv }: 9 bytes. */
static void PutInterrupt (AMLW *W, WSKP_U32 Gsiv)
{
  PutByte (W, 0x89);          /* large item: Extended Interrupt */
  PutLe (W, 6, 2);            /* flags + count + one 32-bit number */
  PutByte (W, 0x01);          /* consumer, level, active high, exclusive, not wake capable */
  PutByte (W, 0x01);          /* one interrupt number */
  PutLe (W, Gsiv, 4);
}

/* Package (2) { "name", <string | integer> } */
static void PutProp (AMLW *W, WSKP_CONST char *Name, WSKP_CONST char *StrValue, WSKP_U32 IntValue)
{
  WSKP_UINTN  M;

  PutByte (W, 0x12);          /* PackageOp */
  M = PkgBegin (W);
  PutByte (W, 0x02);          /* two elements */
  PutStr (W, Name);
  if (StrValue != 0) {
    PutStr (W, StrValue);
  } else {
    PutInt (W, IntValue);
  }

  PkgEnd (W, M);
}

static WSKP_BOOL RegmapOk (WSKP_CONST char *S)
{
  WSKP_U32  I;

  for (I = 0; I < WSKP_REGMAP_MAX; I++) {
    if (S[I] == 0) {
      return I != 0;
    }

    if (((unsigned char)S[I] < 0x20) || ((unsigned char)S[I] > 0x7E) || (S[I] == '"') || (S[I] == '\\')) {
      return 0;
    }
  }

  return 0;                                       /* no NUL inside the field */
}

WSKP_STATUS WsskBuildSsdt (WSKP_CONST WATARI_SPIKBD_NODE *Node, WSKP_CONST WSSK_CLOCKS *Clocks, WSKP_U8 *Buf, WSKP_UINTN Cap, WSKP_UINTN *Len)
{
  AMLW        W;
  WSKP_UINTN  Scope;
  WSKP_UINTN  Dev;
  WSKP_UINTN  Meth;
  WSKP_UINTN  Crs;
  WSKP_UINTN  Dsd;
  WSKP_UINTN  Uuid;
  WSKP_UINTN  Props;
  WSKP_U32    I;
  WSKP_U32    Sum;
  WSKP_U32    Total;
  WSKP_U32    NProps;
  WSKP_CONST WATARI_SPIKBD_WINDOW  *Win[WATARI_SPIKBD_ROLES];
  static WSKP_CONST WSKP_U8  DsdUuid[16] = {
    0x14, 0xD8, 0xFF, 0xDA, 0xBA, 0x6E, 0x8C, 0x4D, 0x8A, 0x91, 0xBC, 0x9B, 0xBF, 0x4A, 0xA3, 0x01
  };

  if ((Node == 0) || (Clocks == 0) || (Buf == 0) || (Len == 0)) {
    return WSKP_INVALID_PARAMETER;
  }

  /* policy first: the OS may use the windows of this node at all */
  if (!WskpNodeOsUsable (Node) || (Node->NumGsiv > WSKP_MAX_GSIV) || (Node->EnablePin >= WSKP_PIN_LIMIT) ||
      (Node->ReadyPin >= WSKP_PIN_LIMIT) || !RegmapOk (Node->Regmap))
  {
    return WSKP_UNSUPPORTED;
  }

  /* what the Windows driver accepts (wshdrv_check_props): poll only, non-zero clocks, the two pins on memory resources 1 and 2 */
  if ((Node->Mode != WATARI_SPIKBD_MODE_POLL) || (Clocks->RefClkHz == 0) || (Clocks->BusHz == 0) ||
      (Node->EnableRole == WATARI_SPIKBD_ROLE_SPI3) || (Node->EnableRole >= WATARI_SPIKBD_ROLES) ||
      (Node->ReadyRole == WATARI_SPIKBD_ROLE_SPI3) || (Node->ReadyRole >= WATARI_SPIKBD_ROLES) ||
      (Node->EnableRole == Node->ReadyRole))
  {
    return WSKP_UNSUPPORTED;
  }

  for (I = 0; I < WATARI_SPIKBD_ROLES; I++) {
    Win[I] = WskpFindWindow (Node, I);
    if ((Win[I] == 0) || (Win[I]->Size == 0) || ((Win[I]->Base + Win[I]->Size) < Win[I]->Base)) {
      return WSKP_UNSUPPORTED;
    }
  }

  W.Buf      = Buf;
  W.Cap      = (Cap < WSSK_SSDT_MAX) ? Cap : WSSK_SSDT_MAX;
  W.Pos      = 0;
  W.Overflow = 0;

  /* header (ACPI 5.2.3 + 5.2.11.2): the length and checksum are patched at the end */
  PutByte (&W, 'S'); PutByte (&W, 'S'); PutByte (&W, 'D'); PutByte (&W, 'T');
  PutLe (&W, 0, 4);
  PutByte (&W, 2);                                /* revision: 64-bit integers */
  PutByte (&W, 0);                                /* checksum */
  PutSeg (&W, "WATA"); PutByte (&W, 'R'); PutByte (&W, 'I');   /* OEM ID, 6 bytes */
  PutSeg (&W, "WTRI"); PutSeg (&W, "SKBD");       /* OEM table ID, 8 bytes */
  PutLe (&W, 1, 4);                               /* OEM revision */
  PutSeg (&W, "WTRI");                            /* creator ID */
  PutLe (&W, 1, 4);                               /* creator revision */

  /* Scope (\_SB) { Device (SKBD) { ... } } */
  PutByte (&W, 0x10);
  Scope = PkgBegin (&W);
  PutByte (&W, 0x5C); PutSeg (&W, "_SB_");
  PutByte (&W, 0x5B); PutByte (&W, 0x82);
  Dev = PkgBegin (&W);
  PutSeg (&W, "SKBD");

  NameOp (&W, "_HID"); PutStr (&W, WSSK_HID);
  NameOp (&W, "_UID"); PutInt (&W, 0);

  /* Method (_STA, 0, NotSerialized) { Return (0x0F) } */
  PutByte (&W, 0x14);
  Meth = PkgBegin (&W);
  PutSeg (&W, "_STA");
  PutByte (&W, 0x00);
  PutByte (&W, 0xA4); PutByte (&W, 0x0A); PutByte (&W, 0x0F);
  PkgEnd (&W, Meth);

  /* Name (_CRS, ResourceTemplate () { 3 x QWordMemory, 0..2 x Interrupt }): a Buffer whose size is the resource data length + end tag */
  NameOp (&W, "_CRS");
  PutByte (&W, 0x11);
  Crs = PkgBegin (&W);
  Total = 3 * 46 + 9 * Node->NumGsiv + 2;
  PutByte (&W, 0x0A); PutByte (&W, (WSKP_U8)Total);   /* BufferSize: at most 3*46+2*9+2 = 158, a byte constant */
  for (I = 0; I < WATARI_SPIKBD_ROLES; I++) {
    PutQWordMemory (&W, Win[I]->Base, Win[I]->Size);
  }

  for (I = 0; I < Node->NumGsiv; I++) {
    PutInterrupt (&W, Node->Gsiv[I]);
  }

  PutByte (&W, 0x79); PutByte (&W, 0x00);         /* end tag, checksum byte 0 = not computed */
  PkgEnd (&W, Crs);

  /* Name (_DSD, Package (2) { ToUUID (...), Package (n) { Package (2) { "name", value } ... } }) */
  NameOp (&W, "_DSD");
  PutByte (&W, 0x12);
  Dsd = PkgBegin (&W);
  PutByte (&W, 0x02);
  PutByte (&W, 0x11);                             /* ToUUID: a 16-byte Buffer */
  Uuid = PkgBegin (&W);
  PutByte (&W, 0x0A); PutByte (&W, 0x10);
  for (I = 0; I < 16; I++) {
    PutByte (&W, DsdUuid[I]);
  }

  PkgEnd (&W, Uuid);
  PutByte (&W, 0x12);
  Props  = PkgBegin (&W);
  NProps = Node->HasLayout ? 9 : 8;
  PutByte (&W, (WSKP_U8)NProps);
  PutProp (&W, "wsh,regmap", Node->Regmap, 0);
  PutProp (&W, "wsh,enable-pin", 0, Node->EnablePin);
  PutProp (&W, "wsh,ready-pin", 0, Node->ReadyPin);
  PutProp (&W, "wsh,mode", "poll", 0);
  PutProp (&W, "wsh,ref-clk-hz", 0, Clocks->RefClkHz);
  PutProp (&W, "wsh,bus-hz", 0, Clocks->BusHz);
  PutProp (&W, "wsh,enable-res", 0, Node->EnableRole);
  PutProp (&W, "wsh,ready-res", 0, Node->ReadyRole);
  if (Node->HasLayout) {
    PutProp (&W, "wsh,layout", 0, Node->Layout);
  }

  PkgEnd (&W, Props);
  PkgEnd (&W, Dsd);

  PkgEnd (&W, Dev);
  PkgEnd (&W, Scope);

  if (W.Overflow) {
    return WSKP_BUFFER_TOO_SMALL;
  }

  /* header fixups: length, then the checksum that makes the byte sum zero */
  Buf[4] = (WSKP_U8)W.Pos;
  Buf[5] = (WSKP_U8)(W.Pos >> 8);
  Buf[6] = (WSKP_U8)(W.Pos >> 16);
  Buf[7] = (WSKP_U8)(W.Pos >> 24);
  Sum = 0;
  for (I = 0; I < W.Pos; I++) {
    Sum += Buf[I];
  }

  Buf[9] = (WSKP_U8)(0 - Sum);
  *Len   = W.Pos;
  return WSKP_SUCCESS;
}
