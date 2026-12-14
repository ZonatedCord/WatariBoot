<!-- SPDX-License-Identifier: MIT -->
# TEST-STRATEGY: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Marking: **[verified: source]** / **[hypothesis]**. Bench vocabulary follows `docs/adr/draft-m1-bench-independence.md`: a bench PASS is "bench-consistent", never "works on the M1". No QEMU is started by this design session; every bench run below is planned, one QEMU at a time (the bench Mac has 8 GB [verified: R: `docs/sessions/2026-11-24-marco-02.md`]).

## 1. Principle: what each level can and cannot say
| Level | Can show | Cannot show |
|---|---|---|
| Host unit tests (fake register file) | decision rules (DART verdict), step-table order, the window table, FDT node bytes, `ehw3` read-only property | anything about real hardware |
| Bench (QEMU M1-like machine, part 3) | layer window modes, stage-2 permissions, interrupt routing 777 -> 809, DXE drivers against a modelled DART/xHCI, quiesce at ExitBootServices, Windows' enumeration of an ACPI xHCI at the real address | bypass width, lock state, bus width, coherency (QEMU has no caches: print this limit in every report), the real PHY and VBUS behaviour |
| M1, read-only (G1) | every `ASM` row of the DART/DWC3 ledger turned into `HW` or refuted | what happens after a write |
| M1, EDK2 test build (G2, G3) | host init, bypass, DMA, coherency, keyboard, stick | Windows' behaviour |
| M1, Windows (G4) | USBXHCI on this controller | long-term stability (a soak run follows, like the 55-minute bench soak [verified: R: `docs/STATUS.md`]) |

## 2. Pyramid (counts are targets [hypothesis])
- **About 40 host unit tests**, milliseconds each, in three places: `edk2-apple/WatariM1Pkg/tests/usb/` (EDK2 drivers' pure code on a fake MMIO), `el2/tests/test_usb_windows.c` (window table, modes, FDT), `tools/m3a/tests/test_ehw3.py` (tool).
- **About 12 bench checks** (section 3), each a script with a declared expectation.
- **One bench Windows run** (binding check) and **one EDK2-on-bench USB run** (keyboard + stick image).
- **Hardware steps** per gate (section 5), each with a written precondition and a photo-able result line.

## 3. Bench checks (what part 3 must model, and what each check expects)
The bench subsystem owns `watari-dart` and the xHCI; this design **adds requirements** to them (they are also listed in `re/usb-route.md` section 7). Added rows go to the bench ledger as `ASM` until the G1 day grades them (see section 6).

| # | Check | Model requirement | Declared expectation |
|---|---|---|---|
| U1 | `wel2.usb=off` | none | stage-2 tables **byte-equal** to a run without the option; no `/watari-usb` node; layer log has no `USB win` line |
| U2 | window modes | none | `probe`: a guest write to a DART window is a stage-2 permission fault and the **layer halts with a panel dump** (the bench expects the halt and the dump text), DWC3 reads work; `host`: DWC3 writes work, a DART write halts the same way; `dma`: all allowed; the log lists each window with its permission; `host`/`dma` without its `wel2.usb.gate=` token is fatal at boot |
| U3 | FDT node | none | `/watari-usb@382280000` has `reg` list, `watari,mode`, `watari,gsiv = <809>`, `watari,powered`, `watari,dma-type`, `watari,route = "bypass"`; a dtc dump matches a golden text; with the option off the whole guest FDT blob is byte-identical to today's |
| U4 | DART verdict matrix | `watari-dart` initial states: unlocked-bypass, unlocked-translate-empty, locked-translate-empty, locked-bypass, error-pending, no-bypass-support (PARAMS2 bit 0 = 0), each on both instances | verdict equals the table: AlreadyBypass, CanSetBypass, LockedTranslating, AlreadyBypass, ErrorPending, NoBypassSupport; the model's **write log is empty** for every non-writable verdict |
| U5 | DWC3 host init variants | xHCI/DWC3 model with a fault option: wrong GSNPSID, core reset never clears, `HCH` never set, `CNR` stuck | each prints its panel string (`unsupported`, `timeout dwc3-reset`, `timeout xhci-ready`), the ready protocol carries the error, **no SSDT** is installed, no hang |
| U6 | bypass width matrix (existing B10/B11 of part 3) | `full36`, `trunc32`, `fault`, translate; buffer below and above 4 GiB | as `draft-m1-bench-dart-model.md`: `full36` both arrive; `trunc32` below arrives, above fails with a report; `fault` sets ERROR and a counted guard line; translate arrives through guest-built tables |
| U7 | `HCCPARAMS1.AC64` | patchable 0/1 | AC64 = 0 with RAM above 4 GB: the driver reports `ac64=0` and the test prints "fail early"; AC64 = 1 proceeds |
| U8 | interrupt route | xHCI interrupt line wired to AIC hwirq 777, DART error to 781 | with the guest SPI 809 enabled: delivered as a level vSPI, masked from ack to EOI; with it disabled: not delivered and the AIC line stays masked; a 781 fire: the DART line is in no table (denied by default and masked at the AIC at init [verified: per the review, `pirq_aic.c:116`]), so it **stays masked at the AIC and never reaches the guest**, no storm over 10 000 injected fires; 778-780 and 736 are in `t8103_denied[]` [verified: per the review, `intr_map.c:39-42`] and behave the same |
| U9 | window hides globals (existing B12 of part 3) | xHCI visible part 0x8000, globals at +0xc110 | B12 (a 0x8000-byte mapping): an access at +0xc110 faults to the layer. Without the release call (four granules mapped: the G2/G3 configuration) the access succeeds and only the SSDT `_CRS` keeps Windows away; with the release call (G4 configuration) it faults after ExitBootServices. The check states which configuration it ran |
| U10 | EDK2 test build | QEMU `usb-kbd` and `usb-storage` on the modelled xHCI behind the DART | a key sent through the monitor appears in the shell; raw reads by `WatariUsbRoReadDxe` of block 0 and the test region equal the image's checksums; the device's write log is empty and an image with a damaged primary GPT stays byte-identical; repeated with `watari,dma-type` coherent and noncoherent |
| U11 | quiesce at ExitBootServices | xHCI state visible | after `ExitBootServices` `USBSTS.HCH = 1`, interrupts disabled, the model has no outstanding transfer; a second quiesce is a no-op |
| U12 | SSDT binding (N2 of `m3b-usb` section 8.1 made real) | a Windows VM run (not started in this design session) with the xHCI at 0x3_8228_0000 behind the model | Device Manager (read through `autounattend` output, not a screenshot of a doctored state) lists a "USB xHCI Compliant Host Controller", started; a `_CID` PNP0D15 variant behaves the same; the bench states what it cannot say: it proves enumeration, not the DWC3 |

Cut line of part 3 (R: `docs/design/m1-like-bench/TASKS.md` item 8): if the DART translate mode (cut 3) or the whole DART/xHCI part (cut 4) is dropped, U4, U5, U6, U7 and U8 need the model and move to after the G1 day (then run with measured values); U1, U2, U3, U9 (layer and FDT, no DART model) and all host unit tests survive. The G1 day does not depend on the bench model at all. Rule kept: the model is written from ledger rows by a different agent than the one writing `WatariDartDxe`, and its author does not read `WatariDartDxe`, `WatariDwc3HostDxe` or `usb_windows.c`.

Variants and mutation: the bench independence rules apply (`draft-m1-bench-independence.md`): the model author does not read the consumers (`usb_windows.c`, the DXE drivers); each `ASM` row below has at least one alternative selectable by a machine option; a row is "live" only if switching it changes a check.

## 4. Per-module tests

### 4.1 `WatariDartDxe` (host)
- `WatariDartDecide`: the full truth table over (locked, bypass-supported, error-pending, already-bypass, route-is-layer) = 32 rows, one test function with the table as data. **First test (TDD):** locked + translating -> `LockedTranslating`. Then every other row.
- `WatariDartApplyBypass` against a fake register file with a write log: writes only `TCR` of enabled streams; read-back mismatch (a "stuck" register option) -> `EFI_DEVICE_ERROR`; `BUSY` never clearing -> `EFI_TIMEOUT` counted in virtual time; mode below `dma` -> `EFI_ACCESS_DENIED` with an **empty write log**.
- Edge cases: a stream disabled in `STREAMS_ENABLE`; both instances disagree (one locked, one not) -> the verdict is the worse one; `ERROR` set only on the second instance.

### 4.2 `WatariDwc3HostDxe` (host)
- Step table replay against the fake file: steps in order, each wait reads back, each failure path returns its status and its panel string.
- `WatariDwc3Quiesce` idempotent: twice gives the same register state and no extra write the second time.
- Edge cases: `HCCPARAMS1` AC64 = 0; an extended-capability list that loops (bounded walk: stop after 32 entries); `PORTSC` read when the port count is 0.
- **First test (TDD):** wrong `GSNPSID` returns `EFI_UNSUPPORTED` with an empty write log.

### 4.3 `usb-windows` (layer, host)
- Table test: every window 16 KB aligned and non-overlapping; mode `off` produces no mapping call (a counting fake `s2`); permission per mode equals ARCHITECTURE 4.
- FDT test: output equals a golden byte string; the node is absent in `off`.
- Parse test: `wel2.usb=bogus` is fatal; `wel2.usb.ctl=2` is fatal; a missing option is `off`.
- **First test (TDD):** `usb_windows_parse("")` returns `WEL2_USB_OFF`.

### 4.4 `ehw3` (host, Python)
- The write-method-raises wrapper test; `--dry-run` row list equals a golden file; the power guards: a fake proxy returning "unpowered" for the `dart-usb0` gate makes the DART steps exit with code 2 **before any read of that block**, likewise per block for usb-drd and atc-phy (the fake records reads and the test checks it); the hybrid refusal policy (a not-ACTIVE or PARENT_OFF/DEV_DISABLE block is skipped and the others are still read; an underivable gate, an untrusted PMGR table or an ADT address disagreement is a hard stop with only M0, M7, M8 running; both end with exit 2); the M5-before-M4 order and the `not valid in device mode` record when PRTCAPDIR reads device.
- Edge: `--ctl 1` selects the absolute twin addresses of the table (0x5_0228_0000, 0x5_02f0_0000, 0x5_02f8_0000, i.e. +0x1_8000_0000).

### 4.5 `WatariUsbSsdtDxe` (bench)
- No protocol -> no table; protocol with an error -> no table; protocol OK -> one table whose `iasl -d` text has the `_CRS` of 0x8000 bytes at the DWC3 base, the `_CID`, the `_CCA` from the node. A build check (`tools/check-dsdt-usb.py`, new) fails if the vSPI number in the SSDT template differs from the layer's table row (the same discipline as `tools/check-dsdt-uids.py` [verified: R: `edk2-apple/WatariM1Pkg/README.md` check 1]).

### 4.6 Build checks
- The production build must still contain no **stock** USB module (check 2, re-anchored on `XhciDxe`, `UsbBusDxe`, `UsbKbDxe`, `UsbMassStorageDxe` so that `WatariUsb*` modules pass); the test build (`-D WATARI_M1_USB=TRUE`) has a **different** check list that requires them. The build script prints which check set applied. A negative test builds production with the flag by mistake and expects the check to fail.

## 5. Reproducibility (NFR-2)
- **Pins:** QEMU 11.1.2 with the bench patches at fixed patch numbers; EDK2 `edk2-stable202608` with CLANGDWARF; host tests built with the repo's pinned clang; Python 3 run with `-I`; `SOURCE_DATE_EPOCH` = the commit time for firmware builds [verified: R: `edk2-apple/WatariM1Pkg/README.md`].
- **Seeds and data:** the copy-test pattern is generated from a fixed 32-bit seed (constant `0x57415241`) with a stated generator, so any machine reproduces the same 64 MB and the same SHA-256; the bench stick image is built from a folder of fixed files by the existing `hdiutil` recipe (R: T16a) with a fixed volume serial.
- **Time:** fake MMIO `DelayUs` advances a virtual clock; no test reads wall time.
- **Isolation:** one QEMU at a time; bench disks `snapshot=on`; never two QEMUs on the same image [verified: R: `CLAUDE.md` QEMU tests].
- **Fixtures** live in `edk2-apple/WatariM1Pkg/tests/usb/fixtures/` as text register dumps with a `# source: ...` header; a dump from the G1 day, once it exists, becomes the golden vector of the model alone (independence mechanism 5).
- **Outputs** go to the data disk (never into the repo), with a manifest of commit, QEMU patch list and EDK2 tag.

## 6. Ledger rows this design adds (ASM until the G1 day grades them)
| Proposed id | Statement | Variants | Measured by |
|---|---|---|---|
| USB-A | the DART `CONFIG` lock bit (15) of dart-usb<N> is clear at hand-over | clear / set | M1 |
| USB-B | the used stream is left in bypass; the other untouched (HF-33) | bypass / translate-empty / locked | M2, M3 |
| USB-C | bypass passes 36 bits (HF-32) | full36 / trunc32 / fault | G3 (and M5 for the bus width) |
| USB-D | the DWC3 AXI master drives more than 32 address bits (`GHWPARAMS0`) | 32 / 36 | M5 |
| USB-E | `HCCPARAMS1.AC64 = 1` | 0 / 1 | M4 |
| USB-F | the xHCI extended capability list has the debug capability | yes / no | M4 |
| USB-G | the ATC0 pipehandler is in the DUMMY state at hand-over (`MUX_CTRL = 0x22`) | dummy / other | M6 |
| USB-H | the USB 2.0 host path needs no `usb2phy` or pipehandler write | no write / writes needed | G2 |
| USB-I | the DWC3 is coherent for DMA (`_CCA 1`) | coherent / noncoherent | G3 coherency probe |
| USB-J | `PORTSC` shows a connected device after host init with a device plugged before boot (VBUS present without tipd) | connected / empty | G2 |
These are merged into `docs/design/m1-like-bench/HARDWARE-FACTS.md` by that subsystem's owner (this design does not edit it).

## 7. Hardware steps per gate (each: precondition, action, expected line, abort)
Every hardware day needs the Time Machine backup and Marco's go of the day [verified: R: `CLAUDE.md`]; the "Arthur Fonzarelli" disk is never attached to the M1 [verified: R: session 2026-11-24 marco-02]. No RAM post-mortem is planned: results are the panel and, if the serial kit is used, the UART [verified: R: project memory `m1-dram-not-retained`].

| Gate | Step | Precondition | Expected | Abort and next action |
|---|---|---|---|---|
| G1 | M0 power gates | m1n1 proxy up, the controller's port not the proxy port if known | every block's ADT-derived gate ACTIVE (usb-drd, dart-usb, atc-phy/common) | block not ACTIVE: that block is skipped, the other powered blocks are still read, exit 2; gate not derivable, PMGR table untrusted or ADT address mismatch: hard stop (only M0, M7, M8 run), exit 2; either way report, and try the other controller |
| G1 | M1-M3 DART read | M0 passes for dart-usb | lock bit and PARAMS (`state-independent`); TCR, TTBR, STREAMS_ENABLE, ERROR (`pre-shutdown` only) on both instances | a hang or SError: stop the day; reboot; record the register read last |
| G1 | M5 then M4 | M0 passes for usb-drd | M5 first: GCTL, GSNPSID, GHWPARAMS0; M4 (HCIVERSION, AC64, extended capabilities) only if PRTCAPDIR says host, else `not valid in device mode` | as above |
| G1 | M6-M8 | M0 passes for atc-phy/common (M6) | pipehandler, ADT, memory map | |
| G1b | `wel2.usb=probe`, EDK2 test build | `watari-load.py` ran the power check; `wel2.usb.powered` mask set | `USB: dart verdict ...` and the DWC3/xHCI facts as seen **after** the hand-over; no write reached hardware | an unpowered block or a hang: stop; Marco sees the verdict before G2 is considered |
| G2 | host init, mode `host`, EDK2 test build, keyboard plugged | G1 table shows powered, DART verdict known, GSNPSID plausible | `USB: dwc3 host ok ...`, `HCH=1`, a `PORTSC` with connect bit visible with R/S=0 [hypothesis] | a SoC reset: record the last printed line; **stop**; Marco decides; no repeat the same day; before the next write step the G1 reads of that controller are **repeated** (a reset may change PMGR, PHY or DART state) |
| G3a | mode `dma`, keyboard | G2 PASS, DART verdict `CanSetBypass` | a key typed shows in the shell | DART `ERROR` set -> record code and address; do not retry; evaluate route (b) per ADR dma-route; after any unexplained reset repeat that controller's G1 reads before the next step |
| G3b | stick, raw read of block 0 (no Block I/O, no write opcode in the build) | G3a PASS | known checksum | mismatch -> coherency variants (section 8) |
| G3c | raw read of the known 64 MB region | G3b PASS, stick is the dedicated one | SHA-256 equal to the Mac's, 3 runs | any difference: stop, test the other DMA type; after any unexplained reset repeat that controller's G1 reads before the next step |
| G4 | Windows, stick attached, SSDT installed | G3c PASS | xHCI started, devices listed | problem code or hang: capture the band + photo; revert to firmware without the SSDT; after any unexplained reset repeat that controller's G1 reads before the next step |

## 8. Coherency probe (decides `_CCA`, Q-4)
In the EDK2 test build with `watari,dma-type = coherent`: fill a RAM buffer with `0xAA` through the CPU (lines stay dirty in cache), then read a stick block of known `0x55` pattern into it with a raw SCSI READ over `UsbIo`, then compare the buffer with cached loads and again after a cache invalidate. Coherent hardware: both reads show `0x55`. Non-coherent hardware: stale `0xAA` is seen, or a later eviction of the dirty line overwrites DMA data (silent corruption) [hypothesis: the discriminating power of this probe is reasoned, not shown; the bench cannot test it]. Repeat with `noncoherent` (EDK2 does the cache maintenance). This covers disk reads only; the write direction is measured at G5a. The result selects `watari,dma-type` for the EDK2 stage and `_CCA` for the SSDT. Windows is then re-checked at G4 by the same stick content read.

## 9. Edge cases list (all stages)
Controller of the proxy port (the host's own link) selected by mistake; a stick plugged after boot (ignored, documented); a hub (not supported in the first run); a stick with a partition table that EDK2 cannot read (FAT32 only); both controllers locked; a DART error flag left by m1n1 (`ErrorPending`); xHCI with a port count of 0; `PORTSC` showing over-current; the layer's guard counting a denied line before Windows starts; the stage-2 table pool nearly full (21 of 24 used on QEMU [verified: R: session 2026-11-24 marco-02]) — the extra windows are mapped as 16 KB level-3 entries in new tables and the pool size must be checked by U1/U2 [hypothesis: four DWC3 granules + two DART granules fit in at most two new tables].
