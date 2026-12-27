<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): bring the USB port up with a running controller, in one boot (F-56)

**Status: draft, 2026-12-27.** It approves code and bench tests only. Every run on the M1 needs Marco's yes that day; rung C writes the USB2 PHY and needs its own explicit yes.

**Sources**, read as hardware facts, no code copied: Linux = AsahiLinux/linux `8488d50bbc52`; U-Boot = AsahiLinux/u-boot `b33034a515a0`; EDK2 = our `edk2-stable202608` tree.

## Context
G2 leaves the xHCI halted and reads `PORTSC`: `CCS=0` (F-56). The plan allowed G3, the first step that runs the controller, only after `CCS=1`.
- Neither working stack looks at a halted controller. U-Boot resets the xHCI, sets Run/Stop, then uses the root hub [verified: `xhci.c:156-220`, `xhci_register`]; Linux polls the root hub after Run/Stop = 1 [verified: `hcd.c`, `xhci.c`].
- U-Boot's t8103 PHY driver has no operations: it writes no ATC PHY register [verified: `phy-apple-atc.c:11-12`]. That USB host works there on a j293 is documented by others, not tried by us [hypothesis for this port].
- So the first suspect is our own gate: **`CCS` may be visible only while the controller runs** [hypothesis, not yet tested on the M1]. With it, G2 can never pass.

| Step | U-Boot | Linux | our G2 | our G3 today |
|---|---|---|---|---|
| USB2 PHY power cycle, host field | no | yes | no | no |
| `GCTL.CORESOFTRESET` around both `PHYSOFTRST`, 100 ms | yes | no | no | no |
| `DCTL.CSFTRST` | no | yes | yes | yes |
| vendor registers | no | yes | opt-in | no |
| SUSPHY | as found | set | USB2 set | USB2 set |
| xHCI reset, Run/Stop = 1 | yes | yes | **no** | yes (`XhciDxe`) |
| `PORTSC.PP` | on hub request | on hub request | no | **no**: `UsbBusDxe` never asks for it [verified: grep] |

## Decision
1. **`CCS=1` at G2 is no longer a condition for G3.** G2 stays useful as a register check. The other G3 conditions stay: DART verdict, provisional bypass, Marco's yes.
2. **One test firmware tries the sequences in order, in one boot, and stops at the first one that shows a device** ("ladder"), built on the G3 test build.

| Rung | Before the controller runs | New kind of write |
|---|---|---|
| A, U-Boot order | set `GCTL.CORESOFTRESET`; set `GUSB3PIPECTL` and `GUSB2PHYCFG` `PHYSOFTRST`; 100 ms; clear both; 100 ms; clear the core reset; clear `SCALEDOWN` and `DISSCRAMBLE`; clear `DSBLCLKGTNG` if `GHWPARAMS1` offers clock gating; `PRTCAPDIR` = host. SUSPHY as found | inside the DWC3 window only |
| B, Linux order | today's sequence plus the vendor registers and both SUSPHY bits | inside the DWC3 window only |
| C, Linux order with the PHY | hold the DWC3 in reset (pipehandler AON_GEN), USB2 PHY off, host field = 7, PHY on, release the DWC3, then as B | **USB2 PHY and pipehandler** |

3. **On every rung:** register the controller, let `XhciDxe` reset and run it, set `PP` where it reads 0, watch `PORTSC` for 3 s. A device seen (`CCS=1` on any port): go on with the G3 enumeration and read-only stick test, no further rung. None: stop the controller, check `Run/Stop=0` and `HCH=1`, next rung.
4. **Rung C is off unless the layer opens its two windows.** That needs the test build and the extra token `wel2.usb.phy=host` (loader option with its own confirmation). Without them the ladder ends after B and says so.
5. A connected device that does not enumerate **stops** the ladder: that is a different problem and must not be hidden by the next rung.

## Rung C, exact writes (controller 1; no others)
Pipehandler 0x5_02a8_4000, USB2 PHY 0x5_02a9_0000 [verified: `t8103.dtsi`; offsets, bits and order: `atc.c:1778-1861, 2008, 2191-2233`]. All read-modify-write except the last PHY write; 10 us between steps.
1. AON_GEN +0x1c: clear bit 0, set bit 4.
2. PHY off: USBCTL +0x00 bits 2:0 = 4; CTL +0x04 set bit 3, set bit 1, set bit 0, clear bit 2; MISCTUNE +0x1c set bits 29 and 30.
3. SIG +0x08: bits 14:12 = 7. (Linux sets it after step 4, still with the DWC3 in reset; its comment asks for PHY off. This order satisfies both.)
4. PHY on: SIG set bits 3:0; CTL clear bit 3, clear bit 0, clear bit 1, set bit 2; MISCTUNE clear bits 29 and 30; USBCTL = 2.
5. AON_GEN: clear bit 4, set bit 0.

**No DWC3 or xHCI access between 1 and 5**: a register read of a block in reset may hang the bus [hypothesis]. Not touched: the ATC core block, tunables, the pipehandler mux, PMGR, the CD3217. Port 0 (the m1n1 proxy port) is never selected.

## Stop rules in the firmware
Read-back differs, a poll times out, the controller does not halt, a DART error appears, or the DWC3 ID is wrong after a reset: print the reason, no further rung, no retry.

## Consequences
- One filmed jump answers what would have taken three or more, and the screen names the rung that worked.
- The winning rung becomes the init profile of the G5 (Windows) build.
- DMA by bypass runs earlier than planned, on the already accepted provisional terms (`draft-usb-bypass-isolation.md`).
- If all rungs show `CCS=0`, the cause is outside DWC3, xHCI and USB2 PHY: port power or role in the CD3217 (`usbport.py --cd3217`, before the jump).

## Bench limits
QEMU models no PHY, no reset hang and no real attach time. It proves order, guards, stop rules and the enumeration path, never that the M1 port works.
