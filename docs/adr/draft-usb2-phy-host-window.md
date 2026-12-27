<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): USB2 PHY host mode for the G2 port (Q-2, D-2)

**Status: draft, NOT approved: Marco's decision D-2.** Written 2026-12-22. It approves no write, no code and no hardware run. "Not on this day" in `docs/procedures/m3a-day7.md` stands.

**Question:** may the layer open the USB2 PHY window to the G2 test driver, with writes, so that the port runs in host mode?

**Source tags.** [verified: file] = read in that file on 2026-12-22. Web files were read through a page reader that summarises and gives no line numbers: re-read them at a pinned commit before any hardware write. Files: `atc.c` = `drivers/phy/apple/atc.c`, `dwc3-apple.c`, `t8103.dtsi` (AsahiLinux/linux, branch `asahi`); `usb.c` = m1n1 `src/usb.c` (main); U-Boot `drivers/usb/host/xhci-dwc3.c`, `drivers/phy/phy-apple-atc.c` (master). All are used as hardware facts only; no code is copied.

## Context and evidence
- G2 on the M1: host mode reached, `HCH=1`, `CCS=0` on both ports with a hub and a mouse receiver (F-56).
- Under macOS the same port, hub and connection work without a charger (F-56), so port, hub and 5 V are good when macOS sets them up.
- Still open: we read too early; no 5 V in our hand-over state; the PHY is still set for device use; something in the DWC3 sequence; our driver leaves Run/Stop = 0 [hypothesis that `CCS` is visible like that].
- **Against the PHY theory:** U-Boot's t8103 PHY driver writes no register at all [verified: `phy-apple-atc.c`], so its USB host path runs on the PHY as m1n1 left it. That USB works there on this machine is documented, not tried by us (`re/m3b-usb-display-windows.md` 2.2) [hypothesis for j293 and this port].
- U-Boot differs from our driver inside the DWC3 window: it pulses the core reset (GCTL) and both PHY soft-reset bits for 100 ms, waits 100 ms, does not set SUSPHY, and then runs the controller [verified: `xhci-dwc3.c`; running it: hypothesis, generic xHCI behaviour].

## Facts: what m1n1 leaves
On every boot, per port, with no delays [verified: `usb.c`], in this order:

| Block, offset | Value | Meaning |
|---|---|---|
| PHY +0x08 SIG | 0x01c1000f | VBUS detect and VBUS valid forced (bits 3:0); host field (bits 14:12) = 0; bits 16 and 24:22 unnamed |
| PHY +0x04 CTL | set bits 0 and 1, then clear 0, then clear 1 | reset, port reset |
| PHY +0x1c MISCTUNE | 0x008c0813 | clock gate-off bits 29, 30 clear |
| PHY +0x00 USBCTL | 0x2 | run; mode field and isolation (value 4) clear |
| pipehandler +0x0c / +0x1c / +0x20 | 0x22 / 0x1 / 0x9332 | dummy USB3 pipe (USB2 only), DWC3 out of reset |

`usb.c` writes no PHY register at shutdown. The PHY block is at 0x3_82a9_0000 (port 0) and 0x5_02a9_0000 (port 1), the pipehandler at 0x3_82a8_4000 / 0x5_02a8_4000, each 0x4000 long [verified: `t8103.dtsi`].

## Facts: what Linux does for host mode
1. At probe the PHY driver holds the DWC3 in reset and powers the USB2 PHY off [verified: `atc.c`].
2. Host event: set SIG bits 14:12 to 7 while the PHY is off (device mode clears them; no delay) [verified: `atc.c`, `dwc3-apple.c`].
3. Release the DWC3 reset: pipehandler AON_GEN, clear the clamp bit 4, then set reset-release bit 0 [verified: `atc.c`].
4. Core init, vendor registers, `GCTL` host, SUSPHY, USB3 PHY mode, xHCI init [verified: `dwc3-apple.c`; see `re/dwc3-m1-step4-facts.md`].
5. PHY power-on comes from the Type-C mux path, not from the mode call [verified: `atc.c`; that it happens before step 4 is a hypothesis]. USB2 part, 10 us after each step but the last two: SIG set bits 3:0; CTL clear bit 3 (SIDDQ); clear bit 0; clear bit 1; set bit 2 (APB reset release); MISCTUNE clear bits 29 and 30; USBCTL = 0x2. Then the same path powers the ATC core block (0x3_8300_0000): sleep and clamp release, resets, tunables, lanes [verified: `atc.c`].

So SIG bits 14:12 are **the one difference in mode** between m1n1's state and Linux host mode (comparing the named fields; [hypothesis] that nothing else, unnamed bits included, matters). Whether a change on a powered PHY takes effect is **[hypothesis]**.

## Writes
**Minimum (the only one proposed):** read SIG; require 0x01c1000f; write 0x01c1700f; read back; wait 10 ms (our margin, not a source figure).

**Excluded:** USBCTL, CTL, MISCTUNE (power and reset); the pipehandler (already in the USB2 state); the whole ATC core block, `lpdptx`, `axi2af`; tunables, calibration, fuses; PMGR; the CD3217 and I2C. If the single write does not help, a PHY power cycle is a **new decision**, not an extension of this one.

**Restore:** write the value found back [hypothesis that hardware follows]. After the jump nothing on the host can restore; any reboot does, because m1n1 rewrites SIG [verified: `usb.c`].

**Proxy link:** only the G2 port (port 1) is touched; the m1n1 proxy stays on the other one, whose PHY is a separate block. The write path must refuse `--ctl` equal to the proxy port; how the tool learns that port is to be designed (Q-1). On port 1 m1n1's device-mode controller is still running at the time of a host write [hypothesis: harmless with nothing enumerated there].

## Stage-2 granularity
Both blocks are 16 KB long and 16 KB aligned [verified: `t8103.dtsi`], so each sits alone in one granule: opening `usb2phy` exposes no other block. It does expose **the whole 16 KB of the PHY**, of which we know four words; the rest is unknown and may hold tuning or test registers [hypothesis]. The pipehandler page is not needed. (This narrows risk R-9; the ADT `reg` sizes should still be compared.)

## Where the write could be done
| Option | For | Against |
|---|---|---|
| A. Passthrough RW window (tier 2 in ARCHITECTURE 4) | simple; the driver writes at the Linux point, after its own reset; repeatable | 16 KB of unknown registers writable by the guest; a wrong offset is silent; new layer row, FDT, bench |
| B. Trapped window, allow-list in the layer (offset +0x08, only bits 14:12, 32-bit) | the guest can change one field only | instruction emulation at EL2 for a USB block, against ARCHITECTURE and the minimal-layer rule; most code, most review |
| C. Host tool before the jump | no layer or firmware change; one write, guarded, value logged; easy to drop | PHY is powered and m1n1's controller live, unlike Linux; needs an amendment of `draft-usb-port-reads.md` (PHY writes forbidden); not repeatable after the jump; not a product solution |

Does the G2 DWC3 reset undo C? `DCTL.CSFTRST` resets the DWC3 core; SIG lives in the PHY block, so it should survive [hypothesis]. The result block cannot show it unless the PHY is mapped read-only: judge C by `CCS` only, and `CCS=0` then does **not** clear the PHY.

## When to use it
Day-7 inputs: `CCS` over the whole hold (G2 with repeated reads), the stick light or CD3217 5 V, and SIG / USBCTL from `usbport.py` (state before the jump).

| Day-7 result | Do |
|---|---|
| `CCS=1` at any time | nothing here: no PHY write |
| no 5 V (light off in the hold; CD3217 switch off) | nothing here: power first (CD3217) |
| light and `usbport.py` disagree, or a read is refused | nothing here: repeat the reads another day |
| SIG host field already 7 | nothing here: the PHY mode is not the cause |
| 5 V, `CCS=0`, SIG 0x01c1000f, USBCTL 0x2 | step 1, then step 2 if still `CCS=0` |
| any other SIG or USBCTL value | stop; re-read sources before any write |

## Recommendation
**D-2: do not open the window now.**
1. First, DWC3-only trials in the window the layer already maps for `host`: read `PORTSC` PP; then the U-Boot differences one at a time (no SUSPHY; the core and PHY soft-reset pulse). Each needs its own bench case and Marco's yes. Run/Stop = 1 needs rings and DMA, so it belongs to G3 rules, not here.
2. Then, if still `CCS=0` with 5 V: **option C**, the single SIG write, as a one-day experiment.
3. Only if C shows `CCS=1`: make it part of the firmware with **option A**, one page, port 1, behind its own command-line token, the driver writing only SIG bits 14:12. B is not recommended.
4. If C shows `CCS=0`: the question stays open (see above); decide between option A and a PHY power cycle in a new ADR.

## Risks and abort rules
- A wrong USB-C or PHY step can reset the SoC (`re/m3b-usb-display-windows.md` 2.2). Recovery: reboot.
- Electrical risk of host mode with VBUS-valid forced is not known [hypothesis: low, Linux uses both together].
- Abort, no write: gate not ACTIVE; value found differs; wrong or unknown proxy port; no backup confirmed; no yes that day.
- Abort after the write: exception count not zero, read-back differs, or proxy lost: stop, photograph, power off, **no retry that day**.

## Test plan on the bench (before any hardware)
- Tool (C): fake proxy; the only accepted write is (port 1 SIG, 0x01c1700f) after reading 0x01c1000f, and the restore value; every other address, value, gate state or port refused; `--dry-run` golden file.
- Window (A): `wel2.usb=off` tables byte-equal; without the token a PHY write halts with the dump; with it, only the one granule is added.
- Model: a PHY page with SIG preset, and a variant where the modelled device connects only with bits 14:12 = 7; the existing G2 cases still pass.
- Limit: QEMU has no PHY. It tests our guards, never whether the write works.

## Addendum 2026-12-27: Linux sources read again, line by line
Still a draft: nothing here approves a write. Source: AsahiLinux/linux at commit `8488d50bbc52ada419f972adb8625a20d0d096a5`, read as hardware facts only.

- **The host field is confirmed.** `USB2PHY_SIG_HOST` is `7 << 12`; host mode sets it, device mode clears it [verified: `drivers/phy/apple/atc.c:514`, `2006-2012`]. m1n1's 0x01c1000f has it at 0. We have not read this register on our M1 yet: `usbport.py` does on day 7.
- **What stays off is the DWC3, not the PHY.** The driver's comment says the PHY must be set to host while it is still powered off and before the DWC3 uses it; otherwise the mode sometimes applies only at the next bring-up and the device does not work [verified: `drivers/usb/dwc3/dwc3-apple.c:227-233`]. The code does it in another order: on a plug event the mux call powers the PHY on, then the role switch sets the host field, and only after that is the DWC3 taken out of reset [verified: `drivers/usb/typec/tipd/core.c:795`, `798`; `atc.c:1868`, `2008`; `dwc3-apple.c:235-246`]. Common to both: the PHY has been power-cycled, and the host field is set **while the DWC3 is held in reset**. We do neither. That fits our symptom but does not prove the cause.
- **Linux never looks at `CCS` on a halted controller:** the root hub is registered and polled after Run/Stop = 1 [verified: call order in `drivers/usb/core/hcd.c`, `drivers/usb/host/xhci.c`, same commit]. Our G2 reads it with Run/Stop = 0, and the plan allows G3, which sets Run/Stop, only after `CCS=1`. **If the M1 reports `CCS` only while running, that gate can never open.**
- **A second suspect: the eUSB2 repeater.** The same file says the D+/D- lines go through a stateful repeater, which the USB PD chip resets whenever the CC lines connect or disconnect; the PHY then needs a reset to be back in step [verified: `dwc3-apple.c:46-49`; whether it applies to the t8103 port here is a hypothesis].

**Consequences**
1. Option C (one SIG write on a powered PHY) can give a false negative: with it, `CCS=0` proves nothing. `CCS=1` would still be a clear answer.
2. The sequence to build satisfies both the comment and the code: hold the DWC3 in reset, PHY off, set the host field, PHY on, release the DWC3, core reset, host mode, then run the controller. It is more than one write and is excluded above, so it needs its own ADR, bench case and Marco's yes.
3. Day 7 keeps its order: power first, then reads, G2, SUSPHY trial.
