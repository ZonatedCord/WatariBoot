/** @file
  Watari Boot, watari-usb gate G1b: the on-screen result block (see WatariUsbProbeBlock.h). Pure: no UEFI call, no I/O.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariUsbProbeBlock.h"
#include "WatariUsbProbeFont.h"

#define ROW_PX(S)  ((WUP_FONT_H + 2u) * (S))
#define COL_PX(S)  ((WUP_FONT_W + 1u) * (S))

unsigned
WupBlockRows (
  unsigned  NumLines
  )
{
  return NumLines + 2u;
}

unsigned
WupBlockHeight (
  unsigned  NumLines,
  unsigned  Scale
  )
{
  return WupBlockRows (NumLines) * ROW_PX (Scale);
}

unsigned
WupBlockScale (
  unsigned  Width,
  unsigned  Height,
  unsigned  NumLines,
  unsigned  Cols,
  unsigned  MaxScale
  )
{
  unsigned  S;

  for (S = MaxScale; S >= 1; S--) {
    if ((WUP_BLOCK_MARGIN + Cols * COL_PX (S) <= Width) && (WupBlockHeight (NumLines, S) <= Height)) {
      return S;
    }
  }

  return 0;
}

static const unsigned char *
Glyph (
  char  C
  )
{
  static const unsigned char  Blank[WUP_FONT_H];
  unsigned                    I;

  if ((C >= 'a') && (C <= 'z')) {
    C = (char)(C - 'a' + 'A');
  }

  for (I = 0; I < sizeof (mWupFont) / sizeof (mWupFont[0]); I++) {
    if (mWupFont[I].C == C) {
      return mWupFont[I].Row;
    }
  }

  return Blank;
}

static void
DrawRow (
  WUP_U32     *Pixels,
  unsigned    Width,
  unsigned    Scale,
  unsigned    Row,
  const char  *Text
  )
{
  unsigned  Y0;
  unsigned  X;
  unsigned  Y;
  unsigned  Col;
  unsigned  R;
  unsigned  K;
  unsigned  Sx;
  unsigned  Sy;

  Y0 = Row * ROW_PX (Scale);
  for (Y = 0; Y < ROW_PX (Scale); Y++) {
    for (X = 0; X < Width; X++) {
      Pixels[(Y0 + Y) * Width + X] = WUP_BLOCK_BG;
    }
  }

  for (Col = 0; Text[Col] != 0; Col++) {
    const unsigned char  *G = Glyph (Text[Col]);

    for (R = 0; R < WUP_FONT_H; R++) {
      for (K = 0; K < WUP_FONT_W; K++) {
        if ((G[R] & (1u << (WUP_FONT_W - 1u - K))) == 0) {
          continue;
        }

        for (Sy = 0; Sy < Scale; Sy++) {
          for (Sx = 0; Sx < Scale; Sx++) {
            X = WUP_BLOCK_MARGIN + Col * COL_PX (Scale) + K * Scale + Sx;
            if (X < Width) {
              Pixels[(Y0 + R * Scale + Sy) * Width + X] = WUP_BLOCK_FG;
            }
          }
        }
      }
    }
  }
}

void
WupBlockRender (
  WUP_U32     *Pixels,
  unsigned    Width,
  unsigned    Scale,
  const char  *Title,
  const char  *Lines,
  unsigned    LineSize,
  unsigned    NumLines,
  const char  *Footer
  )
{
  unsigned  I;

  DrawRow (Pixels, Width, Scale, 0, Title);
  for (I = 0; I < NumLines; I++) {
    DrawRow (Pixels, Width, Scale, 1 + I, Lines + I * LineSize);
  }

  DrawRow (Pixels, Width, Scale, 1 + NumLines, Footer);
}
