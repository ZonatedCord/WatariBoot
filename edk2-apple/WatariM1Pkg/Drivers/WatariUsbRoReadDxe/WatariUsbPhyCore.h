/** @file
  Watari Boot, watari-usb G3 ladder rung C: the pure part of the USB2 PHY cycle of controller 1, with the DWC3 held in reset
  through the pipehandler (docs/adr/draft-usb-host-ladder.md, "Rung C, exact writes"; offsets, bits and order are hardware facts
  of AsahiLinux linux atc.c as cited there, no code copied). It touches the two windows below and nothing else: no DWC3, xHCI or
  DART access happens in here. Host-tested (-DWUP2_HOST).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_PHY_CORE_H_
#define WATARI_USB_PHY_CORE_H_

#ifdef WUP2_HOST
#include <stdint.h>
typedef uint32_t  WPY_U32;
typedef uint64_t  WPY_U64;
#else
#include <Base.h>
typedef UINT32  WPY_U32;
typedef UINT64  WPY_U64;
#endif

/* Controller 1 only [verified: t8103.dtsi, as cited by the ADR]. */
#define WPY_PIPE_BASE      0x502a84000ULL
#define WPY_PHY_BASE       0x502a90000ULL
#define WPY_WINDOW_LEN     0x4000u

#define WPY_PIPE_MUX       0x0cu          /* read only */
#define WPY_PIPE_AON_GEN   0x1cu
#define WPY_PIPE_OVERRIDE  0x20u          /* read only */
#define WPY_USBCTL         0x00u
#define WPY_CTL            0x04u
#define WPY_SIG            0x08u
#define WPY_MISCTUNE       0x1cu

#define WPY_STEP_US        10u
#define WPY_SIG_HOST_MASK  (7u << 12)

typedef struct {
  WPY_U32  (*Read32)(void *Ctx, WPY_U64 Address);
  void     (*Write32)(void *Ctx, WPY_U64 Address, WPY_U32 Value);
  void     (*Delay)(void *Ctx, unsigned Us);
  void     *Ctx;
} WPY_IO;

typedef struct {
  WPY_U32   Usbctl, Ctl, Sig, Misctune;     /* PHY words */
  WPY_U32   Mux, AonGen, Override;          /* pipehandler words */
} WPY_WORDS;

/* The write guard: offset on the allow-list of its window (Pipe non-zero = pipehandler) and only the listed bits change; USBCTL is
 * also written whole by the last PHY step. */
int WpyWriteAllowed (int Pipe, unsigned Off, WPY_U32 Old, WPY_U32 New);

/* Reads only. */
void WpyRead (const WPY_IO *Io, WPY_WORDS *Words);

/* Steps 1..5 of the ADR. Returns 0, or -1 when the host field did not read back 7 (the DWC3 is released all the same) or -2 when
 * the guard refused a write (a bug: nothing more is written except the release). *BadWrites counts refusals. */
int WpyCycle (const WPY_IO *Io, unsigned *BadWrites);

#endif
