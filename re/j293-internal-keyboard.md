<!-- SPDX-License-Identifier: MIT -->
# j293 internal keyboard and trackpad: the path, what we have, what Watari needs

Date 2026-12-14. Study note, **notes only, no code**. Sources: our own repo (cited file:line) and public documentation already read by earlier sessions; nothing downloaded, no hardware, no GPL code copied (facts only). Marked **[verified: source]** or **[hypothesis]**. Target is the MacBook's own keyboard and trackpad, not an external USB keyboard (Marco, in conversation, no repo source; external USB stays a test tool for the USB route).

## 1. The hardware path on t8103 / j293

- **Transport is SPI HID on `spi3`, with no coprocessor.** j293 and the other M1 MacBooks use an SPI HID transport on spi3 (0x23510c000, AIC IRQ 617), a dedicated enable GPIO `spien` (pinctrl_ap 195) and a wake line on pinctrl_nub 13. m1n1 reads `/arm-io/spi3/ipd` for the layout code [verified: re/m3b-inherited-state.md:100, citing asahi-dts t8103.dtsi:862-870, t8103-j293.dts:77-96, m1n1 src/kboot.c:898-940].
- **MTP / DockChannel is the later design, not the M1.** The fallback node `/arm-io/dockchannel-mtp/mtp-transport/keyboard` is the M2-and-later path, where a coprocessor (MTP) runs firmware; the vendor firmware list names MTP for M2 machines only [verified: re/m3b-inherited-state.md:100-101, citing the external Asahi docs (docs/platform/open-os-interop.md:139-145 in the Asahi docs repo, not a file of ours)]. So on j293 **there is no firmware to load and no RTKit endpoint** to speak to; the HID reports come straight from SPI [hypothesis: inferred from the absence of an MTP node and firmware on t8103; to be confirmed by the day-1 ADT dump]. Do not mix this up with the DockChannel the m1n1 console uses (UART at 0x23d128000) [verified: re/m3a-ehw0-measurements.md:74]; it is the same family of block, unrelated to the keyboard on t8103 [hypothesis].
- **Power domains:** `sio`, `sio_cpu`, `spi_p`, `spi3` (PMGR offsets 0x1c8, 0x1d0, 0x218, 0x258) [verified: re/m3b-inherited-state.md:102, citing linux t8103-pmgr.dtsi; the Asahi docs it also cites (docs/hw/*, docs/platform/*) are external, not repo files]. The SIO DART at 0x235004000 serves the SPI/I2C DMA masters [verified: re/m3b-inherited-state.md:166, citing linux t8103.dtsi:359-366].
- **Trackpad:** same SPI HID device as the keyboard on the M1 (one `ipd` node carries both) [hypothesis: the Asahi support matrix, as cited in re/m3b-inherited-state.md:101, lists "Keyboard" and "Touchpad" as two separate rows, so one node serving both is not established]. The Touch Bar (`spi0/multi-touch`, DFR pipe) is separate and out of scope [verified: re/m3b-inherited-state.md:103].
- **Keyboard backlight** is a separate PWM (`fpwm1`, 0x235044000) [verified: re/m3b-inherited-state.md:71]; not needed for typing.
- **Protocol:** the SPI controller register map and the HID framing are **downstream-only**: no Apple SPI driver in Linux v6.12, the Asahi support matrix says "linux-asahi" only [verified: re/m3b-inherited-state.md:101, citing external Asahi docs (docs/platform/feature-support/m1.md)]. U-Boot has a keyboard driver [verified: docs/design/watari-edk2-m1/DESIGN.md:38]; its GPL-2.0+ licence is a [hypothesis] (DESIGN.md:38 marks it so), in any case we do not copy it. We would write from an independent description of the protocol, obtained by reading public documentation and by our own measurements on the machine [hypothesis: whether a clean-room description is available without reading GPL code is open, see question 4].

## 2. ADT / device-tree nodes: what we have, what is missing

Have:
- Node names and addresses above, from the Asahi DT as read by an earlier session (re/m3b-inherited-state.md:100-104, 166-168, 5.4 table). Hand-over state of SPI3: **unknown** (iBoot polls keys, so it was initialised once) [re/m3b-inherited-state.md:25, 102].
- Per-device interrupt lines were measured for ANS, USB, PCIe and UART only (re/m3a-ehw0-measurements.md:62-75; the AIC itself is row 1, lines 14-21); **spi3 IRQ 617 was never measured on the real machine**, it comes from the Asahi DT only.
- `tools/m3a/j293-minimal.dts` has **no** spi, keyboard, GPIO or pinctrl node (grep: no matches; it carries cpus, memory, chosen, serial) [verified: grep of the file, 2026-12-14].
- `docs/design/watari-edk2-m1/DESIGN.md:140` and RISKS R-E14 (`docs/design/watari-edk2-m1/RISKS.md:24`) already record "ConIn: none" and call it an M3b blocker for the firmware console.

Missing (all read-only, cheap, from a full ADT dump on the host, `adt-j293.txt` of day 1):
- `/arm-io/spi3` and its `ipd` child: `reg`, `interrupts` (number and trigger), `clock-gates`, `compatible`, GPIO phandles, layout/country properties; whether any `dockchannel-mtp` node exists on t8103 (expected: no).
- pinctrl_ap `spien` 195 and pinctrl_nub 13: pin-control register layout is Linux-driver knowledge, deliberately skipped so far (re/m3b-inherited-state.md:175, last row of the 5.4 table).
- Measured SPI3 / `sio` / `spi_p` PMGR state at hand-over (a `ehw2`-style read: the PMGR reads are allowed, the SPI registers are not documented, reading them is "not justified" by the earlier note, re/m3b-inherited-state.md:174).

## 3. What Watari needs on each side

**EL2 layer.**
- A **stage-2 Device window** for the SPI3 controller page(s), and for the pinctrl/GPIO registers if the guest toggles `spien` itself. The layer already has the mechanism for read-write Device pages and a read-only variant (`el2/vgic/maps.c:376-411`: `wel2_s2_map_dev_ro`, G1b, lines 402-404, and `wel2_s2_map_dev_rw`, G2, lines 407-411). [hypothesis: SPI3 is a 16 KB-page-sized block; exact size from the ADT.]
- **Interrupt:** `el2/vgic/intr_map.c` routes only ANS 590, DWC3 777/857 and PCIe 695/698/701 as allowed (lines 11-24); UARTs 605/607 are denied (53-55). **IRQ 617 is not in either list**, so it is default-denied [verified: el2/vgic/intr_map.c:11-56]. Needed: an `allow` entry `{ 617, trigger, "spi3" }` once the trigger is measured (entries with `INTR_TRIG_UNKNOWN` are not allow-listed, line 29). Vintid would be 32 + 617 = 649: SPI0 base is 32 (`el2/include/wel2_intr_map.h:29`), and 617 is below the MSI pool 704-735 (`intr_map.c:60-62`) and its vINTID hole (`intr_map.c:100-104`), so the plain `32 + hwirq` rule applies.
- **DMA:** if the SPI controller does DMA through SIO, the SIO DART (0x235004000) state decides whether the guest needs a window and an IOMMU decision. **Conflict in our own notes:** re/m3b-inherited-state.md:25 says no DMA masters are involved on SPI, while :104 says the controller uses SIO DMA only if configured; neither is measured. DMA-via-SIO is therefore a [hypothesis]. Suggestion, Marco decides: a PIO-only driver would avoid the whole DART question [hypothesis: PIO-only operation is possible].
- No change to PMGR policy: the layer must not power-gate `sio`/`spi3` (re/m3b-inherited-state.md:197 "do not clean up PMGR").

**EDK2.** A DXE driver for a firmware console: SPI3 init, HID report parsing, `EFI_SIMPLE_TEXT_INPUT_PROTOCOL`. Needed because Microsoft requires Simple Text Input on systems with built-in keyboards [verified: docs/design/watari-edk2-m1/DESIGN.md:140, citing MS-UEFI "Input at boot time"]. Suggestion, Marco decides: whether we actually need it depends on the boot flow (question 2): with an unattended BCD/boot entry and no menu, firmware never reads a key.

**Windows.** No inbox driver for this SPI controller [hypothesis, re/m3b-inherited-state.md:104]. Path of docs/PLAN.md:45: a KMDF HID miniport driver (`drivers/spi-hid/` placeholder, docs/PLAN.md:71) plus an ACPI device node (SPI controller as a resource, interrupt as a GSIV `GpioInt`/`Interrupt` resource, `_CRS`; the enable GPIO as a `GpioIo` resource) [hypothesis: ACPI shape and whether a GPIO driver is also needed]. Needs the same PEP/power handling for `spi3` as other devices (see section 4). Note PLAN.md:45 mentions "apple-mtp" logic: on t8103 that part is irrelevant (section 1).

**Out of scope here:** Touch Bar, keyboard backlight, SMC-handled keys (brightness, volume: those are not SPI reports [hypothesis]), Bluetooth/USB keyboards, M2+ MTP/DockChannel, force-click haptics.

## 4. Dependencies on other work

- **AIC device-interrupt path** (watari-el2-devirq, `pirq_aic.c`): the SPI3 line is a plain wired SPI like ANS/DWC3, so it would ride the existing path [hypothesis: not stated in DESIGN-STATUS.md]. That path is host-tested only: the AIC backend is "host-only, not in the boot path" [verified: docs/design/watari-el2-devirq/DESIGN-STATUS.md:56], so it needs real-hardware validation (M3a/M3b) first.
- **USB / DART route:** only indirectly. If SPI3 uses SIO DMA, the DART question of `re/usb-route.md` and the dedicated-DART-driver decision (ADR, PR 99) applies to `sio_dart` too; a PIO-only driver would avoid it (suggestion, Marco decides) [hypothesis].
- **Power management / PEP:** the controller's domains (`sio`, `spi_p`, `spi3`) are on from iBoot; Windows runtime PM, suspend/resume and re-initialisation after wake depend on the PEP work (PLAN.md power row) [hypothesis].
- **GPIO / pinctrl:** the `spien` and wake lines need the pin-control register layout, not yet researched in this repo (see section 2).
- **A working console for testing:** USB keyboard (T15) stays the test tool until the SPI path exists.

## 5. Open questions for Marco

1. **Scope and order:** keep it in M4 (docs/PLAN.md:16) or pull the EDK2 half into M3b? Suggested order (suggestion, Marco decides) [hypothesis]: (a) read-only ADT dump of spi3/ipd/GPIOs (free, day 1), (b) a read-only look at SPI3/PMGR state on the next hardware day, (c) only then a driver decision.
2. **Does the firmware need the keyboard at all?** If the boot path is unattended (fixed boot entry), EDK2 never reads a key and only Windows needs the driver. A firmware boot menu would need the EDK2 driver too (twice the work).
3. **Windows-first or firmware-first?** The Windows KMDF driver is reusable knowledge for the EDK2 one, not the other way round; but Windows-first needs a working login without any keyboard.
4. **Protocol source:** may we read the Asahi downstream SPI/HID code for facts (framing, init sequence) and write an independent implementation, or must the description come only from public documentation and our own measurements on the machine? Licence line of docs/adr/draft-el2-license.md applies.
5. **Hardware measurements:** allowed to read the SPI3 controller registers and the `spien` pin on a hardware day (read-only), given the earlier note judged unknown reads "not justified"?
