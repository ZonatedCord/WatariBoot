<!-- SPDX-License-Identifier: MIT -->
# PRD: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft
- Linked documents: [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- ADR drafts: [usb-dma-route](../../adr/draft-usb-dma-route.md) · [usb-bringup-location](../../adr/draft-usb-bringup-location.md) · [usb-acpi-xhci-node](../../adr/draft-usb-acpi-xhci-node.md) · [usb-bypass-isolation](../../adr/draft-usb-bypass-isolation.md)
- Marking: **[verified: source]** or **[hypothesis]**. Short sources: `R:` = a file of this repo. `usb-route` = `re/usb-route.md` (the verified research this design builds on); `m3b-usb` = `re/m3b-usb-display-windows.md`.
- **This document approves nothing.** USB bring-up writes and DMA by DART bypass are NOT approved by Marco (`docs/sessions/2026-11-24-marco-02.md`, plan step 6). Section 8 lists the gates behind which they sit.

## 1. Problem
Windows on the M1 (j293, t8103) reaches Setup's first page (R: `docs/STATUS.md`) but has **no input and no storage**. Setup needs a keyboard, and the 7.5 GB `install.wim` does not fit in the M1's RAM, so it has to come from a USB stick [verified: R: `docs/sessions/2026-11-24-marco-02.md` "Installing: what USB has to give"]. Windows has no driver for the Apple USB glue, but its inbox xHCI driver binds to an ACPI-described, spec-compliant xHCI [verified: Microsoft Learn, as quoted in usb-route section 4]. What is missing is everything before that: power state, DWC3 host mode, the DART (IOMMU) in front of the controller, an ACPI node, an interrupt route.

## 2. Goals and non-goals
Goals
- G-1. A USB 2.0 keyboard works, and a USB stick can be read, from the EDK2 test build on the M1, both plugged **before boot** (the proving ground that answers the open hardware questions without Windows).
- G-2. Windows' inbox USBXHCI driver starts on the same controller and enumerates the keyboard and the stick (Device Manager and Setup).
- G-3. Every unknown that only the M1 can answer (DART lock, bypass width, bus width, coherency, power state) is measured **read-only first**, and the route is chosen from the numbers, not from the research hypothesis.
- G-4. Every write and every DMA step is behind an explicit Marco gate. The mode string is the gate: stage 2 only stops a lower mode from doing more than its mode allows; it does not stop someone who types a higher mode. The tool checks (section 8, FR-13) are a second, weaker line; Marco's approval is the first.
- G-5. The layer stays minimal: no USB driver at EL2.

Non-goals
- USB 3 / SuperSpeed, USB4, Thunderbolt, DisplayPort alt mode (they need the full ATC PHY driver, not in mainline Linux [verified: m3b-usb 2.2]).
- Hot-plug and cable-orientation handling (needs the PD controller, I2C; Apple's own driver tears everything down on every cable event [verified: m3b-usb 2.1]).
- The PD controller (tipd, I2C0), VBUS control, PMGR power management, D3/sleep of the xHCI.
- The internal disk (ANS), the display, installing Windows onto a target disk (a later design).
- Security isolation of the layer against the guest (see ADR bypass-isolation; the project already treats the layer as not a security boundary against the guest [hypothesis stated in m3b-usb section 3]).

## 3. Users and actors
| Actor | Role |
|---|---|
| Marco | owner; approves each gate; present on every hardware day |
| Ciani | second person on hardware days; runs the m1n1 proxy from the host Mac |
| Windows (inbox USBXHCI) | consumer of the ACPI node and the running xHCI |
| EDK2 shell user | test-build user: keyboard and stick in the shell |
| Bench (QEMU M1-like machine) | regression net for the layer and the DXE drivers (never an oracle for the hardware) |

## 4. User stories
- US-1. As Marco, I want a read-only measurement day whose output decides the route, so that no write is made on a guess.
- US-2. As Marco, I want `USB off` to be the default, so that an unchanged command line behaves exactly like today.
- US-3. As Ciani, I want one command per gate step and a screen line per step, so that a photo of the panel is the whole evidence (no RAM post-mortem exists: DRAM is not retained [verified: R: project memory `m1-dram-not-retained`]).
- US-4. As a Windows user, I want the keyboard to work in Setup and the stick to be visible, so that Setup advances past its first pages.
- US-5. As a maintainer, I want to switch from bypass to translation without touching the ACPI node, the windows table or the bring-up driver.

## 5. Functional requirements
| ID | Requirement | Module (ARCHITECTURE section 3) |
|---|---|---|
| FR-1 | A read-only measurement tool reads, from the host over the m1n1 proxy, the power state of **every** block it will read first (gates derived from the ADT clock-gates of `usb-drd<N>`, `dart-usb<N>`, `atc-phy<N>`, each required ACTIVE, one guard per block), then DART (PARAMS, CONFIG lock bit 15, STREAMS_ENABLE, ERROR, TCR, TTBR), DWC3/xHCI capability and operational registers, GSNPSID, GCTL, GHWPARAMS0..8, the pipehandler state, the xHCI extended-capability list, and the ADT properties; it writes nothing. Refusal policy (hybrid): a block that is merely not ACTIVE (or has PARENT_OFF/DEV_DISABLE set) is skipped, the other powered blocks are still read, exit 2 at the end; a gate that cannot be derived, an untrusted PMGR table or an ADT address that disagrees with the table (DART addresses must be among the `dart-usb<N>` reg entries; the pipehandler must be usb-drd<N> reg[3] with size >= 0x24) is a hard stop: no further hardware read (only M0, M7, M8 run), exit 2. It also computes the DART verdict (AlreadyBypass, CanSetBypass, LockedTranslating, ErrorPending, NoBypassSupport, NoEnabledStream) | `ehw3` |
| FR-2 | The layer accepts `wel2.usb=off\|probe\|host\|dma` (default `off`). Each mode maps a fixed list of MMIO windows into guest stage 2 as Device-nGnRnE with the permissions of section 8 and writes the matching node into the guest FDT. `off` changes nothing | `usb-windows` (layer) |
| FR-3 | The guest FDT node `/watari-usb@<base>` names the windows, the controller, the AIC-derived interrupt, the mode and the DMA type; EDK2 reads only that node | `usb-windows`, `WatariUsbPlatformLib` |
| FR-4 | A DXE driver reads the DART state of both streams, decides one verdict (already bypass, can set bypass, locked-and-translating, no bypass support, error pending), and in mode `dma` only writes the bypass bits of the enabled streams; a locked DART is never written | `WatariDartDxe` |
| FR-5 | A DXE driver brings the DWC3 core to xHCI host mode for USB 2.0 (GSNPSID check, core and PHY soft reset, GCTL clean-up, PRTCAPDIR host, FLADJ, GSBUSCFG, SUSPHY), in mode `host` or `dma`, and leaves the xHCI halted with interrupts disabled | `WatariDwc3HostDxe` |
| FR-6 | Before ExitBootServices the controller is halted and reset to a quiet state (interrupts masked, rings unused) so that Windows initialises it itself | `WatariDwc3HostDxe` |
| FR-7 | A test build (`-D WATARI_M1_USB=TRUE`) adds EDK2's `XhciDxe`, `UsbBusDxe`, `UsbKbDxe` and our read-only `WatariUsbRoReadDxe`, and registers the controller as a NonDiscoverable xHCI with the DMA type from the FDT **only in mode `dma`** (in `host` the stock `XhciDxe` never binds, so nothing sets Run/Stop). G3 reads the stick with raw SCSI commands over `UsbIo` from our own read-only driver (`WatariUsbRoReadDxe`): no Block I/O, no `UsbMassStorageDxe`, no write opcode in the G3 build, because EDK2 `PartitionDxe` rewrites a damaged GPT on connect (amended 2026-12-14, G5 review). The production build keeps the "no stock USB module" check | `WatariM1Pkg` DSC, build script |
| FR-8 | An SSDT with the xHCI device (`_HID` vendor, `_CID` PNP0D10, `_UID`, `_CRS`, `_CCA`) is installed **only** if the bring-up driver published its ready protocol with success | `WatariUsbSsdtDxe` |
| FR-9 | AIC 777 is forwarded as level vSPI 809 only while the guest has enabled it; AIC 778-780 and 736 stay in the denied list and the DART line 781 stays denied by default and masked at the AIC; none of them ever reaches the guest | `usb-windows`, existing `intr_map` |
| FR-10 | Every step prints one compact result line through the hypercall console (visible on the panel band and in the held final screen); no step relies on RAM contents after a reset | all DXE modules |
| FR-11 | A DART translation route (fallback (b)) exists as a design with an interface slot (`gWatariDmaRouteProtocolGuid`, `watari,route`), implemented only when a switch criterion of ADR dma-route fires | `WatariDartDxe` (route branch), later `usb-dart-xlat` |
| FR-12 | The bench models the DART (bypass variants, lock states), the xHCI behind it, AIC 777 and DART error 781, and the layer's window modes, and runs the matrix of TEST-STRATEGY | bench part 3 (separate subsystem) |
| FR-13 | The loader scans the **whole** boot-argument string it will send (including raw `--args`, which `watari-load.py` appends verbatim) and refuses `wel2.usb=host` or `dma` unless called with the matching `--gate G2` / `--gate G3`; in addition the layer requires a deliberate token `wel2.usb.gate=G2` (for `host`) or `G3` (for `dma`) and is fatal without it. The token is typed on the same command line, so it guards against accident and against a stale command, not against a determined operator | `tools/m3a/watari-load.py` (extension), `usb-windows` |
| FR-15 | No guest-side read (G1b, G2 and later) happens on an unpowered block: `watari-load.py` runs the same ADT-derived power check as `ehw3` before `kboot_boot` for any `wel2.usb` other than `off` and aborts if a block is unpowered; it passes `wel2.usb.powered=<mask>` to the layer, which writes it into the FDT node; a DXE driver refuses to read a window whose bit is clear (`EFI_NOT_READY`, `unpowered`). The layer itself never touches PMGR | `watari-load.py`, `usb-windows`, `WatariUsbPlatformLib` |
| FR-14 | Windows enumerates the keyboard and the stick on that controller without a vendor driver | `WatariUsbSsdtDxe`, all |

## 6. Non-functional requirements
| ID | Requirement | Where it is met |
|---|---|---|
| NFR-1 Maintainability | One responsibility per module; a pure decision core separated from MMIO; every register offset has one definition and a source tag; errors are `EFI_STATUS` plus a short panel string table | ARCHITECTURE 3, DESIGN-IN-THE-SMALL 1 |
| NFR-2 Reproducibility | Host tests and bench runs deterministic (fixed seeds, fake register files, pinned QEMU 11.1.2 + the bench patches, pinned EDK2 tag `edk2-stable202608`); every hardware step has a written precondition and a photo-able result line; no "works on this Mac" step | TEST-STRATEGY 5 |
| NFR-3 Modularity | Six modules with explicit interfaces and an acyclic dependency graph; the layer knows nothing of xHCI, the DXE drivers know nothing of the layer except the FDT node and the optional release call | ARCHITECTURE 3, 5 |
| NFR-4 Extensibility | New controller (ATC1), new route (translation), USB 3 PHY, PD controller, a second SSDT device: each is a new row or a new module, no edit of an existing module (table in ARCHITECTURE 7) | ARCHITECTURE 7 |
| NFR-5 Safety | No write to the M1 without its gate; read-only before write; stage-2 permissions stop a lower mode from doing more than its mode allows (the mode is the gate, see ADR bringup-location); the dedicated empty stick only, never the "Arthur Fonzarelli" disk | section 8 |
| NFR-6 Footprint | Layer addition under 200 lines (a window table and a mapping loop) [hypothesis]; no EL2 driver | ARCHITECTURE 4 |
| NFR-7 Diagnosability | Each failure has a distinct result line; the DART error register and the xHCI status are printed on any failure; no storm: a denied or failed source is counted and masked | DESIGN-IN-THE-SMALL 5 |
| NFR-8 Licence | Written from specifications and public facts; no code copied from Linux/Asahi (GPL-2.0), m1n1 >= 2.0, KVM or NTASP; EDK2 drivers BSD-2-Clause-Patent, the rest MIT | ADR bringup-location |

## 7. Success metrics
1. Measurement day: all of M0..M8 read, zero writes, no hang; a one-page table with every `ASM` row of the bench ledger regraded (HW or refuted).
2. EDK2 test build on the M1: a typed key appears in the shell; raw reads of block 0 and of a known 64 MB region equal the checksums computed on the Mac that prepared the stick.
3. Read test: the 64 MB region read three runs with equal SHA-256; the read-direction coherency probe passes under the DMA type chosen. Writing moves to gate G5a ([G5-PRD](G5-PRD.md)).
4. Windows: Device Manager shows "USB xHCI Compliant Host Controller" started (no problem code), keyboard and stick listed; Setup reacts to the keyboard.
5. The bench checks (TEST-STRATEGY 3) pass in every DART variant with the declared expectation.
6. Zero unexplained resets or hangs across the hardware steps (a reset is allowed to happen once per step and must be explained, usb-route / m3b-usb 2.1).

## 8. Scope, out of scope, and the gates that Marco decides
**In scope:** the six modules of ARCHITECTURE 3 and the documents of this design; ATC0 first (which port is which: open question Q-1); USB 2.0 only; devices attached before boot; route (a) bypass with route (b) as a documented fallback.
**Out of scope:** section 2 non-goals.

Gates G0, G1, G1b, G2, G3, G4, G5 (nothing below the line of a gate may start before Marco says yes in writing; each hardware day also needs the Time Machine backup and Marco present, per CLAUDE.md):

| Gate | What Marco approves | Evidence he gets first | Mode / tool |
|---|---|---|---|
| G0 | this design and the four ADR drafts as the plan; the layer window table; the build flag | review of these documents | none (documents only) |
| G1 | a **read-only** M1 day: the power state of every block, then the registers of FR-1 over the m1n1 proxy; no write, no I2C, no PHY, no TLB command. Only the DART lock bit and `PARAMS` are state-independent; `TCR`/`TTBR`/`STREAMS_ENABLE`/`ERROR` are valid only before m1n1's USB shutdown (they change after it), so the G1 table tags each value `pre-shutdown` or `state-independent`, and the post-hand-over values come from G1b | the bench part-3 matrix, the ehw3 host tests | `tools/m3a/ehw3.py`, no layer change |
| G1b | **`wel2.usb=probe` on hardware**: layer + EDK2 test build, every USB window read-only, no DWC3 write, no DART write, nothing registered; the DXE prints the DART verdict and the DWC3/xHCI facts **after** m1n1's hand-over, which is the state the later steps meet. Marco sees the verdict before G2 | G1 table; the power check of FR-15 passed for every block | `wel2.usb=probe` (read-only windows) |
| G2 | **register writes, no DMA by design**: DWC3 host init (and, if needed, the two PHY windows) in the EDK2 test build; `WatariDwc3HostInit` leaves Run/Stop = 0 and no NonDiscoverable xHCI is registered, so no ring exists; the DART windows are read-only. **Caveat:** m1n1's USB shutdown is read to leave the used stream in hardware bypass [verified: m3b-usb section 1, line 38], so if the DART verdict is `AlreadyBypass` the controller could already reach all RAM, the layer's carve-out included, as soon as anything runs it; G2 then carries the isolation acceptance of ADR bypass-isolation, not only G3 | G1 and G1b tables (blocks powered, DART verdict known, GSNPSID plausible) | `wel2.usb=host` (+`--gate G2`) |
| G3 | **DMA by DART bypass, disk read-only**: set the two bypass bits (or find them already set), run the xHCI, keyboard first then raw reads of the stick. G3 reads the stick with raw SCSI commands over `UsbIo` from our own read-only driver (`WatariUsbRoReadDxe`): no Block I/O, no `UsbMassStorageDxe`, no write opcode in the G3 build, because EDK2 `PartitionDxe` rewrites a damaged GPT on connect. Marco accepts the isolation consequence of ADR bypass-isolation | G2 result (host mode ready; `CCS=1` no longer required, [ADR usb-host-ladder](../../adr/draft-usb-host-ladder.md)), G1/G1b (not locked, GHWPARAMS0 bus width) | `wel2.usb=dma` (+`--gate G3`) |
| G4 | the SSDT with the xHCI in Windows; boot Windows with the stick attached; no write by Windows to the stick in the first run (read-only media) | G3 PASS | amended by G5: the `--usbboot` firmware (USB stack with the disk guard, then the SSDT: no SSDT without approval, [G5-PRD](G5-PRD.md) FR-5), a tagged disposable stick, and the release call of ADR bringup-location |
| G5 | Windows writing to a USB disk (the install target): designed in [G5-PRD](G5-PRD.md), split into G5a-G5d; not approved | G4 PASS | [G5-PRD](G5-PRD.md) section 8 |

Never, at any gate: the "Arthur Fonzarelli" disk on the M1; I2C writes; PMGR writes; reading an unpowered block. One narrow exception, decided by Marco on 2026-12-22 ([ADR usb-port-reads](../../adr/draft-usb-port-reads.md)): the host tool `tools/m3a/usbport.py` may read a closed list of USB2 PHY, pipehandler and CD3217 status registers; an I2C read writes the I2C controller and sends the register address. CD3217 data and command writes, PHY writes and power changes stay forbidden, and each run needs Marco's yes that day.

## 9. Risks (summary; full table in RISKS.md)
R-1 bypass truncates or faults (route (a) dead) · R-2 DART locked (routes (a) and (b) both dead for that controller) · R-3 the DWC3 bus is 32 bit · R-4 coherency wrong, silent corruption · R-5 USB2 host needs PHY or PD writes that this plan excludes · R-6 a wrong USB-C step resets the SoC · R-7 USBXHCI rejects the DWC3 core · R-8 the layer's 32 MB carve-out is reachable by controller DMA.

## 10. ADR references
- `docs/adr/draft-usb-dma-route.md`: bypass first, fallback (b), switch criteria, the "locked" dead end.
- `docs/adr/draft-usb-bringup-location.md`: EDK2 DXE, stack imposed, windows by stage-2 permissions per mode.
- `docs/adr/draft-usb-acpi-xhci-node.md`: SSDT, IDs, `_CRS`, `_CCA` by measurement.
- `docs/adr/draft-usb-bypass-isolation.md`: what bypass DMA exposes and the mitigations.
- Existing: `draft-m1-bench-dart-model.md`, `draft-m1-bench-independence.md`, `draft-m1-device-interrupts.md`, `draft-edk2-m1-platform.md`, `draft-plan-b-el2-layer.md`.

## 11. Open questions (non-blocking for the design; each is a measurement or a decision)
- Q-1. Which of the two Type-C ports (ATC0 or ATC1) carries the proxy cable on Ciani's setup, and is the other one initialised by m1n1 (PHY in the DUMMY state)? (M7, ADT)
- Q-2. Does the USB 2.0 host path need the `usb2phy` writes (host mode of the PHY while powered off)? Decided by the G2 result; the PHY windows exist as a tier-2 option.
- Q-3. `PNP0D10` or `PNP0D15`: depends on the xHCI debug capability in the extended-capability list (M4).
- Q-4. Is `_CCA 1` or `_CCA 0` right for Windows, and what does USBXHCI do with each? Measured in EDK2 (coherency probe), then confirmed on Windows at G4.
- Q-5. Does Marco accept the small release call (ADR bringup-location, point 6) that narrows the DWC3 window and unmaps the DART windows at ExitBootServices for G4, or is a static list enough?
