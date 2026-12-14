<!-- SPDX-License-Identifier: MIT -->
# DWC3 step 4 on the M1 (t8103): facts from public sources (P-1b prep)

Scope: design step 4 of `docs/design/watari-usb/DESIGN-IN-THE-SMALL.md` (frame-length adjust, bus config, early SUSPHY), skipped in G2 for "no value source", plus the core reset question of G2-4 (`ralph/PROGRESS-g2.md`). Facts only, written in our own words; no code was copied. NTASP was not read.

Checked by: independent fact check 2026-12-14 against `torvalds/linux` master and `AsahiLinux/linux` branch `asahi` (raw files, no line numbers). Corrections from it are applied below.

Sources (read-only, 2026-12-14): `AsahiLinux/linux` branch `asahi`: `drivers/usb/dwc3/dwc3-apple.c`, `arch/arm64/boot/dts/apple/t8103.dtsi`; `torvalds/linux` master: `drivers/usb/dwc3/core.c`, `core.h`. **Citation caveat:** the web reader returned the files without line numbers, so each fact cites file plus function/node name instead of a line. Before the driver lands, re-check against a pinned commit [hypothesis: master and the asahi branch agree on the core functions cited].

## 1. What Asahi does on t8103, in order

### 1.1 Device tree (node `dwc3_0` = `usb@382280000`, `dwc3_1` = `usb@502280000`)
[verified: asahi `t8103.dtsi`, nodes `dwc3_0`/`dwc3_1`]
- compatible `apple,t8103-dwc3`; regs: core window 0x3_8228_0000 len 0xcd00 (`dwc3-core`) and Apple block 0x3_8228_cd00 len 0x3200 (`dwc3-apple`); controller 1: 0x5_0228_0000 / 0x5_0228_cd00.
- `dr_mode = "otg"`, `usb-role-switch`, `role-switch-default-mode = "host"`.
- `iommus` two DART streams (0 and 1), `power-domains = ps_atcN_usb`, `resets = atcphyN`, phys `usb2-phy` + `usb3-phy` (both from the ATC PHY).
- **No `snps,*` property at all, and no `clocks`.** So no `snps,incr-burst-type-adjustment`, no `snps,quirk-frame-length-adjustment`, no `snps,dis_*_susphy_quirk`, no `snps,ref-clock-period-ns`, no REQINFO value.

Consequence [verified by absence in the node; the consumer logic is in 1.2]: on the M1 Asahi writes **no GSBUSCFG0/1 value and no frame-length-adjust (GFLADJ) value**. The hardware reset defaults are what Linux runs with. That is the "value source" for steps 4a and 4b: there is none because none is needed.

### 1.2 Core behaviour with those absent properties (`torvalds/linux` `core.c`)
- `dwc3_set_incr_burst_type`: reads GSBUSCFG0, looks for `snps,incr-burst-type-adjustment`; if the property is absent it returns **without writing** [verified: core.c, function]. GSBUSCFG1 is not referenced in this file [verified: core.c].
- `dwc3_config_soc_bus` writes only the REQINFO field of GSBUSCFG0 when a value was configured (none on t8103) [verified: core.c; hypothesis that no value is configured, since the DT has none].
- `dwc3_frame_length_adjustment`: returns early for cores older than 2.50a or when the fladj value is 0; otherwise updates GFLADJ bits 5:0 and sets bit 7 (30MHZ_SDBND_SEL) [verified: core.c]. The fladj value only comes from the DT property, absent here, so no write [hypothesis: version numbering for DWC_usb31 differs from the "2.50a" DWC3 test; either way no value is supplied].
- `dwc3_ref_clk_period` writes GUCTL.REFCLKPER (bits 31:22) from a reference clock; Asahi probes with `ignore_clocks_and_resets = true` and there is no `clocks` property, so it is not written [hypothesis: inferred from those two facts].
- `dwc3_core_init` order [verified: core.c]: PHY setup (clear SUSPHY in GUSB3PIPECTL and GUSB2PHYCFG) -> PHY init (generic PHY framework; may re-set SUSPHY afterwards) -> `dwc3_core_soft_reset` -> GUID -> global control (clears GCTL.SCALEDOWN bits 5:4) -> power-down clock scale, frame length adjustment, ref clock period -> incr burst type, SoC bus config -> PHY power on, event buffers -> version specific GUCTL* tweaks.

### 1.3 The Apple glue sequence (`dwc3-apple.c`)
Probe writes no register: it takes the reset line (asserts it), maps the two windows and defers the core probe until the first cable event [verified: dwc3-apple.c, `dwc3_apple_probe`]. On the first host event (`dwc3_apple_init`):
1. USB2 PHY set to host mode (PHY framework call), while the PHY is still powered off [verified: dwc3-apple.c, `dwc3_apple_init`].
2. Reset line (the ATC PHY is the reset controller) deasserted [verified: same].
3. Core init through the shared core (`dwc3_apple_core_probe` / `dwc3_core_init`); the soft reset of 1.2 is part of core init [verified: dwc3-apple.c flow]. Whether the glue passes a flag that skips the core's own mode selection is **[hypothesis]**: the name was not confirmed by the fact check.
4. Vendor registers: 0xcd38 = 0x0f800f80, 0xcd3c = 0x0fc00fc0, then read-modify-write of three fields of 0xcd40 (bits 23:16 = 0x14, bits 15:8 = 0x0a, bits 7:0 = 0x10) [verified: `dwc3_apple_setup_cio`; agrees with `re/m3b-usb-display-windows.md` 2.1].
5. **GCTL.PRTCAPDIR = host** (wrapper `dwc3_apple_set_ptrcap`, under the core lock) [verified: `dwc3_apple_init`, HOST branch].
6. **SUSPHY enabled** on the USB2 and USB3 ports (GUSB2PHYCFG bit 6, GUSB3PIPECTL bit 17) via the core helper `dwc3_enable_susphy`, **after** PRTCAPDIR=host [verified: `dwc3_apple_init`; bit positions from `core.h`].
7. USB3 PHY set to host mode, then xHCI host init [verified: same].

Order relative to our design: soft reset first, then vendor block, then PRTCAPDIR=host, then SUSPHY. Our step 3 (PRTCAPDIR) before step 4 (SUSPHY) matches; frame length and bus config have no Asahi write at all.

## 2. Core soft reset on the M1 (DWC_usb31, GSNPSID 0x33313130)
- `dwc3_core_soft_reset` uses **DCTL.CSFTRST (DCTL offset 0xc704, bit 30)**, setting it together with a clear of DCTL.RUN_STOP (bit 31), then polls until the bit clears. For DWC_usb31 1.90a and later, or DWC_usb32, the wait is up to 10 tries of `msleep(20)`; otherwise up to 1000 tries of `udelay(1)`. A `msleep(50)` follows only for DWC_usb31 up to 1.80a [verified: core.c, `dwc3_core_soft_reset`; offsets/bits: core.h].
- It returns immediately (no reset) when the current role is **host**, because the xHCI block resets itself [verified: core.c, same function].
- **GCTL.CORESOFTRESET (bit 11)** is used in `__dwc3_set_mode` (DRD role switch): set, `msleep(100)`, clear [verified: core.c]. The version gate around it was **not checked**; it is not in the soft-reset path.
- **No PHY reset bit is written** by `dwc3_core_soft_reset`. The `PHYSOFTRST` bits (bit 31 of GUSB2PHYCFG at 0xc200 and of GUSB3PIPECTL at 0xc2c0) exist in `core.h` but the current core does not toggle them in the reset path [verified: core.c/core.h]. Asahi's PHY reset is the external reset line owned by the ATC PHY (section 1.3 step 2) [verified: dwc3-apple.c, dt `resets`].
- Linux compares the full 32-bit `dwc->revision` against constants such as `DWC31_REVISION_190A` (0x3139302a) through `DWC3_VER_IS_WITHIN` [verified: fact check of core.c/core.h]. 0x33313130 is numerically greater than 0x3139302a, but whether the M1's revision register reads that value is **[hypothesis]** until measured on hardware. Both branches are cheap to support (see 4).

Effect on G2-4: the hypothesis "GCTL bit 11 + PHYSOFTRST assert/settle/release" is **not supported** for this core. Better supported: DCTL.CSFTRST (bit 30) with RUN_STOP cleared, polled to clear, no GCTL.CORESOFTRESET, no PHYSOFTRST toggling. A `timeout dwc3-reset` or no-op on the old path is consistent with that. Caveat: DCTL is a device-mode register; Linux issues the reset while the role is not host (M1 core is left in device mode, halted, soft-reset by m1n1 [verified: `re/m3b-usb-display-windows.md` section 1]), so do the reset before PRTCAPDIR=host, never after.

## 3. What Asahi does before host mode that our G2 path lacks
All of these are outside the DWC3 window unless noted.
| Item | Source | Our G2 | Status |
|---|---|---|---|
| Power domain `ps_atcN_usb` (and its aon/common parents) | t8103.dtsi `power-domains`; usb-route 1.1 | iBoot/m1n1 leaves it on | already covered by gate checks |
| USB2 PHY host mode while powered off | dwc3-apple.c `dwc3_apple_init` step 1 | not done | needs PHY windows (Q-2) |
| ATC PHY reset line deassert | dwc3-apple.c step 2 | only DWC3-internal bits | needs PHY windows (Q-2) |
| ATC PHY tunables, lane/crossbar/orientation setup | `re/m3b-usb-display-windows.md` 2.2 (atc.c) | not done | needs PHY windows (Q-2); USB2 only is plausible without them [hypothesis] |
| Vendor block 0xcd38/0xcd3c/0xcd40 | dwc3-apple.c `dwc3_apple_setup_cio` | not done | inside the DWC3 window (0x3_8228_cd00); wanted for USB3, probably not for USB2 [hypothesis] |
| USB3 PHY host mode / PIPE switch to USB3 PHY | dwc3-apple.c step 7 | not done | needs PHY windows (Q-2) |
| DART streams 0 and 1 | t8103.dtsi `iommus` | bypass bridge, see G2-9 | separate DART task |

## 4. Proposed step-4 sequence for `WatariDwc3HostDxe`
Offsets are from the DWC3 window base. USBCMD (xHCI operational, CAPLENGTH-relative) is never written by any row.

| # | Register, offset | Value / mask | Source | Status |
|---|---|---|---|---|
| 2a | GSNPSID 0xc120, read | family 0x3331 | core.h; G2 session | verified |
| 2b | DCTL 0xc704, write | clear bit 31 (RUN_STOP), set bit 30 (CSFTRST) | core.c `dwc3_core_soft_reset` | verified as the Linux method; applicable to this core is hypothesis |
| 2c | DCTL 0xc704, poll | bit 30 reads 0; timeout 10 x 20 ms | core.c same | verified for usb31 >= 1.90a; revision value on the M1 [hypothesis] until measured (else allow 1000 x 1 us, still within our 100 ms settle) |
| 2d | wait | 50 ms, only if revision <= 1.80a | core.c same | hypothesis (cheap, harmless to always do) |
| 2e | GCTL 0xc110 bit 11; GUSB2PHYCFG 0xc200 / GUSB3PIPECTL 0xc2c0 bit 31 | **do not toggle** | core.c (not in the reset path) | verified (absence); drops the G2-4 assumption |
| 3a | GCTL 0xc110 | clear bits 5:4 (SCALEDOWN), then PRTCAPDIR (bits 13:12) = 1 host, read back | core.c global control; core.h; dwc3-apple.c step 5 | verified |
| 4a | GFLADJ 0xc630 | **no write** (DT supplies none) | t8103.dtsi no `snps,*`; core.c | verified (absence) |
| 4b | GSBUSCFG0 0xc100, GSBUSCFG1 0xc104 | **no write**; may log the reset values read | t8103.dtsi; core.c | verified (absence) |
| 4c | GUSB2PHYCFG 0xc200 | set bit 6 SUSPHY, after step 3a | dwc3-apple.c step 6; core.h | verified |
| 4d | GUSB3PIPECTL 0xc2c0 | set bit 17 SUSPHY, after step 3a | dwc3-apple.c step 6; core.h | verified for the order; "needed for USB2-only" hypothesis, and with no USB3 PHY set up (Q-2) it is **hypothesis** that it is harmless |
| 4e | 0xcd38 / 0xcd3c / 0xcd40 | 0x0f800f80 / 0x0fc00fc0 / fields 23:16=0x14, 15:8=0x0a, 7:0=0x10 | dwc3-apple.c `dwc3_apple_setup_cio` | verified values; USB2 need is hypothesis; place **before** 3a if used |
| 5 | USBSTS (xHCI) | wait HCH=1, CNR=0 | design | unchanged |

Proposal: first implement 2b-2d, 2e as no-ops, 3a, 4c; make 4d and 4e opt-in flags (USB3 related). 4a and 4b are documented as intentional no-writes with the register values logged once for evidence.

## 5. Open points for Marco
1. Pin the exact Asahi and mainline commits and re-read with line numbers (the reader gave none); do this before the facts leave the "verified" tier in review.
2. Is a read-only dump of GFLADJ (0xc630), GSBUSCFG0/1 (0xc100/0xc104), GUCTL (0xc12c) and the GUSB*PHYCFG values on the real M1 acceptable at day-6? It would confirm that the reset defaults match what Linux relies on.
3. Does the real core's reset revision count as at least 1.90a? GSNPSID reads 0x33313130 per G2, and Linux compares the full 32-bit value (threshold 0x3139302a), so the answer is probably yes, but the register contents that Linux sees on the M1 are [hypothesis] until measured.
4. Do we want 4d/4e (USB3-oriented) in the first M1 run, or strictly USB2? The USB2 PHY host-mode and reset-line steps (section 3) need the PHY windows (Q-2) and are not DWC3-only.
5. The G2-4 PHYSOFTRST assumption came from NTASP-derived precedent via earlier notes; this note does not support it from Linux. Decide whether the design table row 2 and the tests (which model GCTL bit 11) should be rewritten to DCTL.CSFTRST.
