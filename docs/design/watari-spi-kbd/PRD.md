<!-- SPDX-License-Identifier: MIT -->
# PRD: internal keyboard (and later trackpad) of the M1 MacBook Pro in Windows Setup (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- ADR drafts: [spi-kbd-driver-model](../../adr/draft-spi-kbd-driver-model.md) · [spi-kbd-pio-no-dma](../../adr/draft-spi-kbd-pio-no-dma.md) · [spi-kbd-setup-injection](../../adr/draft-spi-kbd-setup-injection.md) · [spi-kbd-edk2-conin](../../adr/draft-spi-kbd-edk2-conin.md)
- Marking: **[verified: source]** or **[hypothesis]**. Short sources: `R:` = file of this repo; `kbd-note` = `re/j293-internal-keyboard.md`; `inh` = `re/m3b-inherited-state.md`; `MS-VHF` = Microsoft Learn "Write a HID source driver by using Virtual HID Framework (VHF)" (https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/virtual-hid-framework--vhf-); `MS-DISM` = Microsoft Learn "Add and Remove Driver packages to an Offline Windows Image" (https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/add-and-remove-drivers-to-an-offline-windows-image); `ASAHI-FS` = Asahi "M1 Series Feature Support" (https://asahilinux.org/docs/platform/feature-support/m1/).
- **Hypotheses H-1..H-12** are collected in [DESIGN-STATUS](DESIGN-STATUS.md) section "Hypotheses to be measured". They come from a secondary description of another team's working driver, which may not be cited (project rule of 2026-12-14); each one is only a thing to measure, never a fact. Where a section says `[hypothesis H-n]` the design works whatever the measurement says (the value goes into a table, not into code).
- **This document approves nothing.** Writes to SPI3 or to the enable pin, a new interrupt route and any hardware day need Marco's yes (section 8 and TASKS).

## 1. Problem
Windows on the M1 (j293, t8103) reaches Setup's first page on the real machine but has no input [verified: R: `docs/STATUS.md`; `docs/design/watari-usb/PRD.md` section 1]. The USB route (watari-usb) gives an external keyboard only after G2-G4 and only through a cable and a free port. Marco's goal (2026-12-14) is the machine's **own keyboard, already usable during Windows Setup**, so that an install needs nothing plugged in. No Windows or EDK2 driver exists for it: the keyboard is behind an SPI HID transport on `spi3` with no coprocessor on the M1, and no public driver or protocol document exists outside the Asahi downstream tree [verified: kbd-note 1; inh 4.1; ASAHI-FS rows "Keyboard", "Touchpad": linux-asahi only]. The ADT, the SPI3 registers and the enable pin were never read on the real machine [verified: kbd-note 2].

## 2. Goals and non-goals
Goals
- G-1. Typing on the MacBook's own keyboard works in **Windows Setup (WinPE)** on the M1: Setup's pages can be advanced by keyboard alone (letters, digits, Tab, Return, Esc, arrows, Shift/Ctrl/Alt, Backspace).
- G-2. The same driver keeps working in the installed Windows (test-signed, same code, no Setup-only path).
- G-3. Everything that only the M1 can answer (SPI3 power state at hand-over, interrupt trigger, register map, CRC variant, pin numbers, whether a reset of the keyboard controller is needed) is measured read-only first (G1, G1b), then written down in tables, so no value in code is a guess.
- G-4. Every write to hardware (SPI3 registers, the enable pin) and every new interrupt route is behind a Marco gate: the mode string is the gate, as in watari-usb.
- G-5. The layer stays minimal: **no keyboard code at EL2**, only windows, an interrupt allow entry and a guest FDT node.
- G-6. No DMA, no DART: the whole path is programmed I/O (ADR spi-kbd-pio-no-dma).
- G-7. (Stage 2 of the subsystem, after G-1..G-6) the trackpad moves the pointer in Setup.

Non-goals
- Touch Bar (`spi0`, DFR display pipe), keyboard backlight (`fpwm1`), SMC keys (brightness, volume), Bluetooth/USB keyboards, M2+ MTP/DockChannel [verified: kbd-note section 3 "Out of scope"].
- Precision Touchpad semantics (gestures, palm rejection, haptics), the Fn/Globe layer, sleep/resume, runtime power management (a later design; see TASKS section 4).
- Firmware console input (`ConIn`): optional, ADR spi-kbd-edk2-conin proposes to defer it; Setup does not need it.
- Installing Windows onto a disk (watari-usb G5 and `docs/design/install-target/OPTIONS.md` own that).
- Security isolation of the layer against the guest (project position, see watari-usb PRD section 2).

## 3. Users and actors
| Actor | Role |
|---|---|
| Marco | owner; approves each gate; types on the keyboard during the hardware days |
| Ciani | second person on hardware days; runs the m1n1 proxy on the host Mac |
| Windows Setup (WinPE) | consumer: needs a keyboard through the inbox HID stack |
| EDK2 test-build user | G2/G3 proving ground: key echo on the panel |
| Bench (QEMU M1-like machine) | regression net, with a modelled SPI3 controller and a fake keyboard device (never an oracle) |

## 4. User stories
- US-1. As Marco, I want a read-only first day that dumps the ADT nodes and the power state of SPI3, so that no write is made on a guess.
- US-2. As Marco, I want `wel2.spi=off` as default, so that an unchanged command line behaves exactly as today.
- US-3. As Ciani, I want one line per step on the panel (there is no RAM post-mortem: DRAM is not retained [verified: R: project memory `m1-dram-not-retained`]), so that a photo is the evidence.
- US-4. As Marco installing Windows, I want to press keys on the laptop and see Setup react, so that no cable or stick is needed for input.
- US-5. As a maintainer, I want the protocol, the controller and the pin code in one portable library with host tests, so that the Windows driver and a later EDK2 driver share it.
- US-6. As a maintainer, I want a different register map or board profile to be a data table, so that another M1 MacBook (j313, j293 variants) or M1 Pro is a table row.

## 5. Functional requirements
| ID | Requirement | Module (ARCHITECTURE section 3) |
|---|---|---|
| FR-1 | A host tool reads, over the m1n1 proxy and without writing, the ADT nodes `/arm-io/spi3` (+ `ipd` child), the pin-controller nodes (`reg`, `interrupts`, `compatible`, GPIO phandles, layout/country properties), whether any `dockchannel-mtp` node exists, and the PMGR power state of `sio`, `sio_cpu`, `spi_p`, `spi3`; one table of values with a `[HW]` tag; exit code 2 on an unpowered block | `ehw4` |
| FR-2 | The layer accepts `wel2.spi=off\|probe\|poll\|irq` (default `off`). Each mode maps a fixed window list into guest stage 2 as Device-nGnRnE with the permission of the mode and writes the matching node into the guest FDT; `off` changes nothing (byte-equal stage-2 tables and FDT) | `spi-windows` (layer) |
| FR-3 | The guest FDT node `/watari-spi-kbd@<base>` names the windows, the interrupts, the mode, the pin numbers and the ADT-derived layout code; EDK2 reads only that node | `spi-windows`, `WatariSpiKbdPlatformLib` |
| FR-4 | A portable library frames and checks the SPI HID packets, reassembles messages, and runs the discovery handshake as a sans-I/O state machine (it returns actions, the caller performs I/O) | `spihid-core` |
| FR-5 | A portable library drives the SPI controller by programmed I/O through a register-map table and an I/O callback table: init, chip select, transfer with timeout, error flags | `spihid-ctrl` |
| FR-6 | A portable library configures and reads the enable pin and the ready pin through a pin-register-map table; no other pin is ever addressed | `spihid-pin` |
| FR-7 | The keyboard device's own HID report descriptor (obtained in discovery) is checked for well-formedness and handed to Windows unchanged; keyboard input reports are forwarded without interpretation | `spihid-core`, `WatariSpiHid.sys` |
| FR-8 | A KMDF driver `WatariSpiHid.sys`, bound to our own ACPI `_HID`, maps the node's resources, resets and discovers the device at D0 entry, receives input by timer polling (mode `poll`) or by interrupt (mode `irq`), and submits the reports through VHF | `WatariSpiHid.sys` |
| FR-9 | An SSDT with the device (`_HID`, `_CRS` with the windows and interrupts) is installed **only** if the FDT node exists and says a mode other than `off` | `WatariSpiKbdSsdtDxe` |
| FR-10 | The driver reaches Windows Setup without modifying Microsoft's `boot.wim`: the driver package and an answer-file fragment travel on our own RAM-disk image (ADR spi-kbd-setup-injection); editing `boot.wim` with DISM is the documented fallback | `setup-media` (tooling) |
| FR-11 | An EDK2 test-build driver (`WatariSpiKbdProbeDxe`) resets the device, runs discovery, prints the descriptors and echoes key events on the panel; it quiesces at ExitBootServices | `WatariSpiKbdProbeDxe` |
| FR-12 | The AIC interrupts of the mode `irq` (the SPI3 line and the pin-controller group line of the ready pin) are forwarded only while allowed in `intr_map`; every other line stays denied | existing `intr_map` (data rows) |
| FR-13 | Every step prints one compact result line through the hypercall console (panel); a failure names the step; nothing relies on RAM after a reset | all modules |
| FR-14 | The bench models the SPI3 controller (at its real address), a fake SPI HID keyboard device, the pin lines and AIC 617, and runs the matrix of TEST-STRATEGY, including a Windows PE run in which a typed key reaches a program | bench part (separate subsystem) |
| FR-15 | The loader scans the whole boot-argument string and refuses `wel2.spi=probe\|poll\|irq` without the matching `--gate G1b\|G2\|G5`; it runs the ADT-derived power check before `kboot_boot` and passes `wel2.spi.powered=<mask>`; the layer is fatal without the matching `wel2.spi.gate=` token | `watari-load.py` (extension), `spi-windows` |
| FR-16 | (stage 2) A second VHF child carries the trackpad as a relative pointer; the multitouch-enable step and the record format are measured, not assumed | `WatariSpiHid.sys`, `spihid-core` |

## 6. Non-functional requirements
| ID | Requirement | Where |
|---|---|---|
| NFR-1 Maintainability | Every module has one stated responsibility (ARCHITECTURE section 3); closed error enums with one panel string each; one naming scheme (`wsh_` for the portable libraries, `Watari*` for EDK2/Windows, `spi_` for the layer) | all |
| NFR-2 Reproducibility | Pinned toolchains; fixed fuzz seed `0x57415241` (same as watari-usb); fake register files with virtual time; trace fixtures with a source header; no test depends on a machine; hardware steps have a precondition and a photo-able result line | TEST-STRATEGY |
| NFR-3 Modularity | The three portable libraries have no OS or firmware dependency (callbacks only) and are understandable alone; the dependency graph is acyclic (ARCHITECTURE 2.3); contracts are an FDT node, an ACPI device and one C header per library | ARCHITECTURE |
| NFR-4 Extensibility | A new register map, board profile, interrupt mode, device class (trackpad) or SoC is a table row or a new child module; no existing module is edited (ARCHITECTURE section 7) | ARCHITECTURE 7 |
| NFR-5 Safety of the hardware | Default `off`; the mode is the gate; stage 2 stops a lower mode from writing; the layer never touches PMGR; the guest never gets the SIO DART, the SIO DMA engine or a pin other than ours by design (a 16 KB granule may still expose neighbours: R-6) | `spi-windows` |
| NFR-6 Licensing | MIT for our code, BSD-2-Clause-Patent for EDK2 modules; written from specifications and our own measurements; nothing copied from Linux, KVM, m1n1 >= 2.0, Asahi or NTASP; no Microsoft binaries in the repo (ADR-0005) | all |
| NFR-7 Recoverability | Every failure leaves macOS and recovery untouched; a failed step ends the step, not the day; nothing is written to persistent storage (the device state is lost at power cycle [hypothesis]) | procedures |
| NFR-8 Latency | A key press appears within 50 ms in `poll` mode (polling period at most 10 ms) [hypothesis: acceptable for typing; measured at G4] | driver |

## 7. Success metrics
- M-1 (G1) The G1 table is complete (every ADT field and PMGR state of FR-1) with zero writes, and the window table, the pin numbers, the controller roles and the interrupt **line numbers** are filled with `[HW]` values. The ADT gives numbers only, not the trigger [verified: R: `el2/vgic/intr_map.c` comment on `INTR_TRIG_UNKNOWN`]: the trigger is measured at G5, or Marco accepts level as for ANS/DWC3 (Q-12).
- M-2 (G3) A key typed on the laptop appears as a character on the panel in the EDK2 test build, 100 of 100 presses of a fixed phrase.
- M-3 (G4) In Windows Setup on the real M1, the language page is advanced and a typed text field shows the typed characters, with the driver loaded from our own image and no cable attached.
- M-4 (bench) Host tests all pass; the bench Windows PE run types a phrase through the fake device with zero lost or duplicated characters over 1 000 presses.
- M-5 (G7) A 30-minute soak with continuous typing and one forced device reset shows zero hangs, and the panel counters show no CRC errors beyond the number injected.

## 8. Scope, gates, out-of-scope
Scope: read-only measurement; layer windows and FDT; three portable libraries; KMDF/VHF driver; SSDT; EDK2 test driver; Setup injection; bench model; trackpad as relative pointer (stage 2).
Gates (details in TASKS section 1): **G0** design accepted; **G1** read-only host day (ADT, PMGR); **G1b** `wel2.spi=probe` (guest reads of the windows, no write); **G2** `poll`: first writes (enable pin, SPI3), EDK2 test driver does reset and discovery; **G3** key echo in EDK2; **G4** Windows Setup keyboard (polling); **G5** interrupt mode; **G6** trackpad as pointer; **G7** soak and re-init. **G8** (optional) EDK2 ConIn. None is approved by this document.
Out of scope: section 2 non-goals; M1 Pro/Max (AIC v2) and M2+ (MTP) are different hardware and designs [verified: kbd-note section 1; R: `docs/PLAN.md` M4 row #47].

## 9. Risks
See [RISKS](RISKS.md). The three that shape the design: the register map and protocol are downstream-only and unmeasured (R-1, R-2), the AIC device-interrupt path has never run on hardware (R-4, answered by starting in polling mode), and a Windows driver needs a build environment that does not exist yet (R-8).

## 10. References
ADR drafts above; `re/j293-internal-keyboard.md`; `re/m3b-inherited-state.md` 4.1, 5.4, 6; `re/m3a-ehw0-measurements.md`; `el2/vgic/intr_map.c`; `el2/boot/usb_windows.c`; `docs/design/watari-usb/` (pattern); `docs/design/watari-edk2-m1/DESIGN.md` section 7 (ConIn: none); `docs/design/watari-winram/DESIGN.md` (the RAM-disk image); `tools/autounattend/README.md`.
