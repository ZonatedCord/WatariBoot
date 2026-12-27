<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): bring the USB port up with a running controller, in one boot (F-56)

**Status: draft, 2026-12-27.** It approves code and bench tests only. Every run on the M1 needs Marco's yes that day; rung C writes the USB2 PHY and needs its own explicit yes.

**Sources**, read as hardware facts, no code copied: Linux = AsahiLinux/linux `8488d50bbc52`; U-Boot = AsahiLinux/u-boot `b33034a515a0`; EDK2 = our `edk2-stable202608` tree.

## Context
G2 leaves the xHCI halted and reads `PORTSC`: `CCS=0` (F-56). The plan allowed G3, the first step that runs the controller, only after `CCS=1`.
- Neither working stack looks at a halted controller. U-Boot resets the xHCI, sets Run/Stop, then uses the root hub [verified: `xhci.c`, `xhci_reset`, `xhci_start`]; Linux polls the root hub after Run/Stop = 1 [verified: `hcd.c`, `xhci.c`].
- U-Boot's t8103 PHY driver has no operations: it writes no ATC PHY register [verified: `phy-apple-atc.c:11-12`]. That USB host works there on a j293 is documented by others, not tried by us [hypothesis for this port].
- So the first suspect is our own gate: **`CCS` may be visible only while the controller runs** [hypothesis, not yet tested on the M1]. With it, G2 can never pass. **Against it:** at G2 both ports already read `PP=1`, and port 0 was in RxDetect (`PORTSC` 0x2A0 and 0x280, `docs/sessions/2026-12-22-marco-01.md`), so the port logic was at least partly awake while halted. It stays the first thing to test because it writes the least; rung C is not a formality.

| Step | U-Boot | Linux | our G2 | our G3 today |
|---|---|---|---|---|
| USB2 PHY power cycle, host field | no | yes | no | no |
| `GCTL.CORESOFTRESET` around both `PHYSOFTRST`, 100 ms | yes | no | no | no |
| `DCTL.CSFTRST` | no | yes | yes | yes |
| vendor registers | no | yes | opt-in | no |
| SUSPHY | as found | set | USB2 set | USB2 set |
| xHCI reset, Run/Stop = 1 | yes | yes | **no** | yes (`XhciDxe`) |
| `PORTSC.PP` | on hub request | on hub request | already 1 on the M1 | `UsbBusDxe` never asks for it [verified: grep]; not a suspect, checked anyway |

## Decision
1. **`CCS=1` at G2 is no longer a condition for G3.** G2 stays useful as a register check. The other G3 conditions stay: DART verdict, provisional bypass, Marco's yes.
2. **One test firmware tries the sequences in order, in one boot, and stops at the first one that shows a device** ("ladder"), built on the G3 test build.

| Rung | Before the controller runs | New kind of write |
|---|---|---|
| A, U-Boot order | set `GCTL.CORESOFTRESET`; set `GUSB3PIPECTL` and `GUSB2PHYCFG` `PHYSOFTRST`; 100 ms; clear both; 100 ms; clear the core reset; clear `SCALEDOWN` and `DISSCRAMBLE`; clear `DSBLCLKGTNG` if `GHWPARAMS1` offers clock gating; `PRTCAPDIR` = host. SUSPHY as found | inside the DWC3 window only |
| B, G2 order plus Linux extras | today's sequence plus `SCALEDOWN`/`DISSCRAMBLE`/clock gating as in A, the vendor registers and both SUSPHY bits. Not the whole Linux init: `GUCTL1` and the `ENBLSLPM` handling are left out | inside the DWC3 window only |
| C, B with the PHY | hold the DWC3 in reset (pipehandler AON_GEN), USB2 PHY off, PHY on, host field = 7, release the DWC3, then as B | **USB2 PHY and pipehandler** |

3. **On every rung:** connect `XhciDxe`, which resets and runs the controller; check Run/Stop = 1 and `HCH=0`; set `PP` where it reads 0, with a neutral write (PED and the change bits written as 0); watch `PORTSC` for 10 s and log every change (`CCS`, `PLS`, speed) with its time. `CCS=1` on any port: go on with the enumeration, no further rung. None: disconnect the driver, check `Run/Stop=0` and `HCH=1`, next rung. **The halt check is what guarantees that no DMA is running**: no reset of any kind before it passes.
   - The controller is registered **once**; each rung uses `DisconnectController` and `ConnectController`. A second registration fails on the duplicate device path.
   - Exception for the very first rung: the core is still in device mode as m1n1 left it, so `HCH` may mean nothing. There Run/Stop = 0 is enough, because the reset that follows also stops device-side DMA. The DART bypass is set only **after** that reset, also when rung C runs alone.
   - **If the halt cannot be proven, the firmware clears Run/Stop itself, frees nothing, shows `NOT HALTED: POWER OFF` and stays there.** It never goes on to a boot option or a reset with DMA possibly live.
   - In B and C a prologue, just before the DWC3 init (in C after the PHY cycle, which resets the registers), restores a known state: both SUSPHY bits clear, `PRTCAPDIR` = device (the only state from which we have run `DCTL.CSFTRST`). `GCTL`, `GUSB2PHYCFG` and `GUSB3PIPECTL` are printed at the entry of every rung.
   - "Enumerated" means that a `UsbIo` handle appears: its VID:PID is printed. The stick test runs only if there is a mass-storage interface.
   - One rung can be asked for alone. **A win on B or C counts only after the same rung wins alone on a fresh boot.**
4. **Rung C is off unless the layer opens its two windows.** That needs the test build and the extra token `wel2.usb.phy=host` (loader option with its own confirmation). Without them the ladder ends after B and says so.
5. **Controller 1 only.** The loader wants an explicit `--usb-ctl 1`, the layer refuses the ladder and PHY tokens for controller 0, and the firmware checks the controller number and the 0x5_0228_0000 base. Today's default is 0, the usual proxy port.
6. A connected device that does not enumerate **stops** the ladder: that is a different problem and must not be hidden by the next rung.

## Rung C, exact writes (controller 1; no others)
Pipehandler 0x5_02a8_4000, USB2 PHY 0x5_02a9_0000 [verified: `t8103.dtsi`; offsets, bits and order: `atc.c:1778-1861, 2008, 2191-2233`]. All read-modify-write except the last PHY write; 10 us between steps.
1. AON_GEN +0x1c: clear bit 0, set bit 4.
2. PHY off: USBCTL +0x00 bits 2:0 = 4; CTL +0x04 set bit 3, set bit 1, set bit 0, clear bit 2; MISCTUNE +0x1c set bits 29 and 30.
3. PHY on: SIG +0x08 set bits 3:0; CTL clear bit 3, clear bit 0, clear bit 1, set bit 2; MISCTUNE clear bits 29 and 30; USBCTL = 2.
4. SIG: bits 14:12 = 7, read back. This is where the Linux code does it; its comment asks for it while the PHY is off, but step 2 holds the PHY's register side in reset and the write could be lost [hypothesis].
5. AON_GEN: clear bit 4, set bit 0.

After 5: wait 10 ms (our margin), check the DWC3 ID, and check that both DARTs still read bypass with no error. Expect the whole DWC3 and xHCI register file at its reset values.

**No DWC3 or xHCI access between 1 and 5**: a register read of a block in reset may hang the bus [hypothesis]. Not touched: the ATC core block, tunables, the pipehandler mux, PMGR, the CD3217. The firmware guards writes by an offset list (+0x1c in the pipehandler; +0x00, 0x04, 0x08, 0x1c in the PHY), because a stage-2 window opens the whole 16 KB.

## Stop rules in the firmware
Read-back differs, a poll times out, the controller does not halt, a DART error appears, or the DWC3 ID is wrong after a reset: print the reason, no further rung, no retry.

## Consequences
- One filmed jump answers what would have taken three or more, and the screen names the rung that worked.
- The winning rung becomes the init profile of the G5 (Windows) build.
- DMA by bypass runs earlier than planned, on the already accepted provisional terms (`draft-usb-bypass-isolation.md`).
- If all rungs show `CCS=0`, these three sequences do not fix it. Still open then: port power and role in the CD3217 (`usbport.py --cd3217`, before the jump), the eUSB2 repeater, the ATC core block that Linux also powers, PMGR.
- The device must be attached before power-on and not touched: a replug can put the repeater out of step [verified as a Linux comment: `dwc3-apple.c:41-49`], so it proves nothing.

## Bench limits
QEMU models no PHY, no reset hang and no real attach time. It proves order, guards, stop rules and the enumeration path, never that the M1 port works.
