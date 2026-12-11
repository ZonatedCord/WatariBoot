/** @file
  Watari Boot, watari-usb gate G1b: the on-screen RESULT BLOCK of the USB probe (pure, host-testable).

  Why it exists (F-46, hardware day 2026-12-11): every text path the firmware has ends on the layer's one-row ticker in band mode
  (DEBUG and Print both reach it through the hypercall console), and each new console line wipes it, so a result line lasted one
  frame. The block is instead painted straight into the GOP framebuffer, in the guest's own rows (never the layer's band), as a
  fixed rectangle of text rows, and the caller repaints the same pixels for the whole hold. Nothing else is a writer of those
  rows except the GOP text console (which scrolls), so a repaint restores them.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_PROBE_BLOCK_H_
#define WATARI_USB_PROBE_BLOCK_H_

#include "WatariUsbProbeCore.h"

#define WUP_BLOCK_FG   0x00FFFFFFu   /* white; 0x00RRGGBB = the EFI_GRAPHICS_OUTPUT_BLT_PIXEL byte order B,G,R,0 on little endian */
#define WUP_BLOCK_BG   0x00000000u
#define WUP_BLOCK_MARGIN  4u         /* pixels, left */

/* One text row is (7 + 2) * Scale pixels tall, one column (5 + 1) * Scale wide. Rows = NumLines + 2 (title and footer). */
unsigned WupBlockRows (unsigned NumLines);
unsigned WupBlockHeight (unsigned NumLines, unsigned Scale);

/* The largest scale in 1..MaxScale at which Width columns of Cols characters and the block's height fit a Width x Height screen;
 * 0 when not even scale 1 fits. */
unsigned WupBlockScale (unsigned Width, unsigned Height, unsigned NumLines, unsigned Cols, unsigned MaxScale);

/* Paint the block into Pixels (a packed Width x WupBlockHeight(NumLines,Scale) array of 0x00RRGGBB, row stride Width pixels): the
 * title row, the result Lines (NumLines lines of LineSize bytes, as WupFormat made them) and the Footer row. Everything not text is
 * background. Idempotent: the same input gives the same pixels. */
void WupBlockRender (
  WUP_U32     *Pixels,
  unsigned    Width,
  unsigned    Scale,
  const char  *Title,
  const char  *Lines,
  unsigned    LineSize,
  unsigned    NumLines,
  const char  *Footer
  );

#endif
