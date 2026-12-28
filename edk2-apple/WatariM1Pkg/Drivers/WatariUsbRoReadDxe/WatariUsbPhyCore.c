/** @file
  Watari Boot, watari-usb G3 ladder rung C: the USB2 PHY cycle (see WatariUsbPhyCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#if defined (WATARI_USB_LADDER) || defined (WUP2_HOST)

#include "WatariUsbPhyCore.h"

int WpyWriteAllowed (int Pipe, unsigned Off, WPY_U32 Old, WPY_U32 New)
{
  WPY_U32  Mask;

  if (Pipe) {
    if (Off != WPY_PIPE_AON_GEN) {
      return 0;
    }

    Mask = (1u << 0) | (1u << 4);
  } else {
    switch (Off) {
      case WPY_USBCTL:
        if (New == 2u) {
          return 1;                             /* the plain last write of step 3 */
        }

        Mask = 7u;
        break;
      case WPY_CTL:      Mask = 0xfu; break;
      case WPY_SIG:      Mask = 0xfu | WPY_SIG_HOST_MASK; break;
      case WPY_MISCTUNE: Mask = (1u << 29) | (1u << 30); break;
      default:           return 0;
    }
  }

  return ((Old ^ New) & ~Mask) == 0;
}

typedef struct {
  const WPY_IO  *Io;
  unsigned      Bad;
} CYCLE;

static WPY_U32 Rd (const CYCLE *C, int Pipe, unsigned Off)
{
  return C->Io->Read32 (C->Io->Ctx, (Pipe ? WPY_PIPE_BASE : WPY_PHY_BASE) + Off);
}

/* One step: write New over Old, then wait 10 us. */
static void Put (CYCLE *C, int Pipe, unsigned Off, WPY_U32 Old, WPY_U32 New)
{
  if (!WpyWriteAllowed (Pipe, Off, Old, New)) {
    C->Bad++;
    return;
  }

  C->Io->Write32 (C->Io->Ctx, (Pipe ? WPY_PIPE_BASE : WPY_PHY_BASE) + Off, New);
  C->Io->Delay (C->Io->Ctx, WPY_STEP_US);
}

static void Rmw (CYCLE *C, int Pipe, unsigned Off, WPY_U32 Clear, WPY_U32 Set)
{
  WPY_U32  V = Rd (C, Pipe, Off);

  Put (C, Pipe, Off, V, (V & ~Clear) | Set);
}

void WpyRead (const WPY_IO *Io, WPY_WORDS *W)
{
  CYCLE  C;

  C.Io        = Io;
  C.Bad       = 0;
  W->Usbctl   = Rd (&C, 0, WPY_USBCTL);
  W->Ctl      = Rd (&C, 0, WPY_CTL);
  W->Sig      = Rd (&C, 0, WPY_SIG);
  W->Misctune = Rd (&C, 0, WPY_MISCTUNE);
  W->Mux      = Rd (&C, 1, WPY_PIPE_MUX);
  W->AonGen   = Rd (&C, 1, WPY_PIPE_AON_GEN);
  W->Override = Rd (&C, 1, WPY_PIPE_OVERRIDE);
}

int WpyCycle (const WPY_IO *Io, unsigned *BadWrites)
{
  CYCLE  C;
  int    Rc;

  C.Io  = Io;
  C.Bad = 0;
  Rc    = 0;

  /* 1. hold the DWC3 in reset */
  Rmw (&C, 1, WPY_PIPE_AON_GEN, 1u << 0, 0);
  Rmw (&C, 1, WPY_PIPE_AON_GEN, 0, 1u << 4);
  /* 2. PHY off */
  Rmw (&C, 0, WPY_USBCTL, 7u, 4u);
  Rmw (&C, 0, WPY_CTL, 0, 1u << 3);
  Rmw (&C, 0, WPY_CTL, 0, 1u << 1);
  Rmw (&C, 0, WPY_CTL, 0, 1u << 0);
  Rmw (&C, 0, WPY_CTL, 1u << 2, 0);
  Rmw (&C, 0, WPY_MISCTUNE, 0, (1u << 29) | (1u << 30));
  /* 3. PHY on */
  Rmw (&C, 0, WPY_SIG, 0, 0xfu);
  Rmw (&C, 0, WPY_CTL, 1u << 3, 0);
  Rmw (&C, 0, WPY_CTL, 1u << 0, 0);
  Rmw (&C, 0, WPY_CTL, 1u << 1, 0);
  Rmw (&C, 0, WPY_CTL, 0, 1u << 2);
  Rmw (&C, 0, WPY_MISCTUNE, (1u << 29) | (1u << 30), 0);
  Put (&C, 0, WPY_USBCTL, Rd (&C, 0, WPY_USBCTL), 2u);
  /* 4. host field, read back */
  Rmw (&C, 0, WPY_SIG, WPY_SIG_HOST_MASK, WPY_SIG_HOST_MASK);
  if ((Rd (&C, 0, WPY_SIG) & WPY_SIG_HOST_MASK) != WPY_SIG_HOST_MASK) {
    Rc = -1;
  }

  /* 5. release the DWC3, also after a failed read-back */
  Rmw (&C, 1, WPY_PIPE_AON_GEN, 1u << 4, 0);
  Rmw (&C, 1, WPY_PIPE_AON_GEN, 0, 1u << 0);
  *BadWrites = C.Bad;
  return (C.Bad != 0) ? -2 : Rc;
}

#endif
