<!-- SPDX-License-Identifier: MIT -->
# DESIGN-STATUS: internal keyboard in Windows Setup on the M1 (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft; **G0 not yet taken** (waiting for Marco)
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md)
- ADR drafts: [spi-kbd-driver-model](../../adr/draft-spi-kbd-driver-model.md) (plays the role of ADR-0001 for this subsystem: stack and driver model) · [spi-kbd-pio-no-dma](../../adr/draft-spi-kbd-pio-no-dma.md) · [spi-kbd-setup-injection](../../adr/draft-spi-kbd-setup-injection.md) · [spi-kbd-edk2-conin](../../adr/draft-spi-kbd-edk2-conin.md). The stack is imposed by the project (C11 freestanding, EDK2 `edk2-stable202608`, Python 3) plus the Windows driver toolchain, which is a new choice (Q-3).
- Documents deliberately not separate: ANALYSIS (its content is `re/j293-internal-keyboard.md`, RISKS.md and the assessment below); DESIGN-PATTERNS (patterns are the ones of watari-usb: read-only-by-construction tool, declarative window table, permission by mode, sans-I/O core, table-driven register maps, conditional SSDT, fail-quiet print-once).

## Fasi
- [x] 1. Discovery: done (brownfield: repo notes, layer, USB design read; greenfield for the Windows driver, no driver exists in `drivers/`)
- [x] 2. Analysis: done (RISKS.md, PRD, the hypotheses table below)
- [x] 3. Stack recommendation: done (ADR driver-model)
- [x] 4. Architecture: done
- [x] 5. Design patterns: done (folded into this file, see above)
- [x] 6. Design-in-the-small: done
- [x] 7. Test strategy: done
- [x] 8. PRD assembly: done
- [x] 9. Self-review: done (below)
- [x] 10. Report: done (in the session reply)

## Quality gate
- Mantenibilita: pass. Each module has one stated responsibility; a closed error enum with panel strings; one naming scheme (`wsh_`, `Watari*`, `spi_`); every register/wire value in a table with provenance.
- Riproducibilita: pass for what can be fixed now; the Windows driver toolchain version is pinned only when Q-3 is answered (noted, not a failure of the design: TASKS K-12). Fixed seed, virtual time, fixtures with source headers.
- Modularita: pass. Dependency graph acyclic (ARCHITECTURE 2.3); three libraries with no dependency on each other or on an OS; contracts are an FDT node, an ACPI device and one header per library.
- Estensibilita: pass. ARCHITECTURE 7 lists eight extension points; other boards, other register maps, trackpad, ConIn, MTP are rows or new modules.

## Mechanical checks (run in self-review)
- No open-placeholder markers; no empty section; every document opens with the header block and the SPDX line.
- FR/NFR traceability: FR-1 `ehw4` · FR-2/3/12/15 `spi-windows` (+`intr_map` rows, loader) · FR-4/7 `spihid-core` · FR-5 `spihid-ctrl` · FR-6 `spihid-pin` · FR-8/16 `WatariSpiHid.sys` · FR-9 `WatariSpiKbdSsdtDxe` · FR-10 `setup-media` · FR-11 `WatariSpiKbdProbeDxe` · FR-13 all modules · FR-14 the bench part (a separate subsystem, named in ARCHITECTURE 1, not a seventh module). NFR-1..4 map to the whole module set, NFR-5 to `spi-windows` and the libraries, NFR-6/7 to process and procedures, NFR-8 to the driver.
- Consistency: mode names (`off|probe|poll|irq`), gate names (G0-G8), module names and the window table agree across documents; the three ADR draft names match the PRD header.
- Not run: no build, no test, no QEMU (this session writes documents only).

## Questions that gate the start of work
- **Q-3** (Windows driver build environment) gates the start of K-12 and the whole Windows side. Q-4 gates the outcome of G1 only if the domains are off. No question blocks the design itself (no blocking question in the Morasca sense).

## Non-blocking questions for Marco (decisions stay his)
- **Q-1 Order: Windows-first or firmware-first?** Proposed: Windows-first (Setup needs only the Windows driver); the EDK2 test driver exists anyway as the proving ground. (Answers kbd-note question 3.)
- **Q-2 Does the firmware need the keyboard (ConIn)?** Proposed: defer (G8, optional); an unattended boot entry never reads a key. Microsoft requires Simple Text Input on systems with a built-in keyboard [verified: R: `docs/design/watari-edk2-m1/DESIGN.md:140`], so it stays an M3b item in RISKS R-E14 of that design. (kbd-note question 2.)
- **Q-3 Windows driver build environment.** Options: (a) WDK inside a Windows ARM64 VM with a persistent build disk (the test VM is `snapshot=on`, so a separate persistent image is needed); (b) cross-compiling on the Mac against WDK headers (needs the WDK package downloaded onto the Mac); (c) a Windows machine of Ciani's. Each needs the **backup rule** and Marco's explicit consent before any download. Trade-offs: (a) is the project's stated tool-VM approach [verified: R: `docs/adr/draft-phase0-experimental.md`]; (b) is faster to iterate but unproven here; (c) leaves the Mac clean. This is the longest-lead item (RISKS R-8). **Marco, 2026-12-14:** asks whether it can live on the external disk "Arthur": a variant of (a) with the persistent Windows ARM64 build VM image on Arthur (`WatariBoot-data`), like the bench VM disk; to be decided with the backup rule before any download (Visual Studio Build Tools + WDK).
- **Q-4 If the SPI3 power domains are off at hand-over** (G1 A1): may the host proxy power them before the hand-over (a PMGR write, a new gate)? Or does the keyboard stay external-only? Not needed if they are on. **Answer (Marco, 2026-12-14): yes**, powering the SPI3 domains from the host is allowed as its own gate (with a procedure and his yes on the day); Marco wants the internal keyboard working as soon as possible.
- **Q-5 G1b reads.** The read-only claim rests on assumed offsets (H-1, H-11): a wrong offset could be a FIFO pop or a read-to-clear. Proposed: the first run reads pin levels plus only words G1 confirms. Does Marco accept the residual risk for the remaining whitelist words? The earlier note judged unknown reads "not justified" [verified: R: `re/m3b-inherited-state.md:174`]; this design makes them safe by a whitelist, but the call is Marco's. (kbd-note question 5.) **Answer (Marco, 2026-12-14): residual risk accepted.**
- **Q-6 ACPI `_HID`.** A vendor-prefix ID is needed; ACPI IDs are assigned through a registry. Proposed: a private placeholder (`WBHI0001`) for development, a registered one only if the project is distributed. Marco decides the name.
- **Q-7 Protocol source.** May we read **public documentation** and **permissively licensed** descriptions (if they exist) for facts about the SPI HID transport, or only our own measurements? Nothing from GPL code. Proposed: public docs yes; anything found only in another project's code stays a hypothesis until we measure it. (kbd-note question 4.)
- **Q-8 Setup injection route.** Proposed: answer-file driver path on our own RAM-disk image (no change to Microsoft's `boot.wim`); DISM into `boot.wim` only as a fallback. See ADR setup-injection. Note the primary route needs a **modified BCD copy** (`testsigning`), which deviates from the winram design's unchanged BCD (`docs/design/watari-winram/DESIGN.md:59`): Marco accepts or rejects that deviation here.
- **Q-9 Scope of keys in the first release.** Proposed: letters, digits, modifiers, Tab, Return, Esc, Backspace, arrows; **no** Fn/Globe layer, function-row media keys or backlight in G4.
- **Q-10 Trackpad in Setup.** Proposed: relative pointer with click (G6) is enough; no Precision Touchpad now.
- **Q-11 Priority against watari-usb G2/G3.** The two share hardware days and the proxy cable; the keyboard needs no USB. Does Marco want the SPI G1 read-only day merged into the next planned hardware day (it is free: reads of the host's own ADT copy)?
- **Q-12 Interrupt trigger.** The ADT gives only line numbers. Measure the trigger at G5, or accept level as for ANS/DWC3 for 617 and the pin-group line?

## Hypotheses to be measured (H-1..H-12)
Each came from a secondary description of another team's working driver on a related board (j313 / M1 Air and a T6000 machine, not j293). That source may not be cited here (project rule of 2026-12-14); nothing below is a fact until measured on our machine or read in a primary source. The design treats each as a **table row or an option**, never as a literal.

| ID | Hypothesis | Where it enters the design | How it is measured |
|---|---|---|---|
| H-1 | The SPI3 controller has a small register block of 32-bit registers (control, config, pin/chip-select, TX data, RX data, clock divider, RX/TX counts, FIFO status, transfer and FIFO interrupt enable/flag words, shift config, pin config, pre/post delays) with a 16-entry byte FIFO, programmed-I/O only, no DMA in our use, interrupt-mode bit in config. Offsets and bits now come from Linux `drivers/spi/spi-apple.c` (facts only, 2026-12-14) and are in `v1`, still `ASM`, `usable = false`; that driver uses mode field 1 also when polling | `wsh_regmap v1` (all rows `ASM`) | G1b guest reads of the whitelist (config, divider, FIFO status make sense against the measured clock); G2 effect of each write |
| H-2 | The reference clock of the t8103 SPI block is a round number (120 MHz class) and the bus target is about 8 MHz | divider computed from the measured clock, rounded up | G1 A5 (clock gate of the ADT node), G1b divider word |
| H-3 | The transport uses 256-byte packets with a 246-byte data area, an 8-byte message header, a 16-bit CRC with a variant not yet known, read/write flag values, device codes (management, keyboard, trackpad, info), and multi-packet messages with offset/remaining fields | `wsh_wire` profile (all rows `ASM`, three CRC variants in the bench) | G2 raw packet capture; offline fit of the CRC variant |
| H-4 | Discovery is a six-step exchange (boot indication, chip-select timing, write status, device info, interface info, report descriptors), the device **supplies its own HID report descriptors** (up to three interfaces, at most 512 bytes each) | `wsh_disc_script` table; descriptor-driven keyboard forwarding | G2 |
| H-5 | The enable pin and the ready pin are on different pin controllers and the numbers may differ from our note (our note: enable pin 195 on the AP controller, wake line 13 on the nub controller; the secondary description gives the ready role to 195 and the enable role to 13; Marco, 2026-12-14, leans to the secondary description since it works there, still to be verified at G1). The pin register layout now has a source (Linux `pinctrl-apple-gpio.c`, facts only; rows `ASM` in `wsh_pinmap_v1`), which does not say which controller owns a pin; the IRQ group is b18:16 for the driver's ack but the parent interrupt index for its handler, to be checked at G5 | FDT `watari,pins`, `allowed_pins` | G1 A3 (`ipd` node GPIO phandle properties name controller and pin), G1b pin levels |
| H-6 | The device needs the enable pin pulsed low then high at start; the ready line is level-low active; clocking the bus without ready may return an idle packet; a reset returns the device to its boot state | driver D0 entry; `poll-always` option | G2 |
| H-7 | Chip select is driven by software through the pin register, not by hardware timing | `wsh_ctrl_cs` | G1b/G2 |
| H-8 | A virtual-HID source driver with two children (keyboard, trackpad) works in WinPE; the trackpad needs a multitouch-enable feature report; a keyboard Fn layer needs extra descriptor collections | ADR driver-model, FR-16 | bench S11 (a dummy device), G4, G6 |
| H-9 | The ACPI shape is three memory windows (SPI3, AP pin controller, nub pin controller) and two interrupts (the ready line's group interrupt, the controller completion interrupt) | SSDT template, FDT node | G1 A2/A3 (ADT `reg` and `interrupts`) |
| H-10 | The driver needs no power-domain calls: firmware leaves the domains on | ARCHITECTURE 1 power row, R-5 | G1 A1 |
| H-11 | A read of the RX data register consumes a FIFO byte (reads are not free) | probe whitelist, `pop_regs` | G1b is designed not to read it; G2 shows it by effect |
| H-12 | One code base serves several boards with different base addresses, clocks, pins and interrupt groups | regmap/board profile rows, FDT node | G1 on j293 only; other boards are later rows |

## Revision log
- 2026-12-14 v0.1: first draft by a design session (documents only). No review feedback yet; the section "Decisions made during review" starts when Marco answers.

**Update 2026-12-14 (N-2 review):** the `pinctrl_nub` window is no longer unknown: base 0x23d1f0000, length 0x4000, interrupts AIC 330..336 [verified: Linux arch/arm64/boot/dts/apple/t8103.dtsi, facts only]. The layer table (`el2/boot/spi_windows.c`) carries it; the interrupts are not routed. G1 still compares it with the ADT `reg`.
