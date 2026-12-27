<!-- SPDX-License-Identifier: MIT -->
# TASKS: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft (a design task list; the implementation plan proper is written by `writing-plans` after Marco approves the design, gate G0)
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Efforts are **[hypothesis]**, in agent-hours of Sonnet work without Opus review. Rules for every task: no download or install without a confirmed backup; no QEMU while another agent uses it (one at a time); nothing here approves a hardware step; code is written from facts and specifications, never copied from Linux/Asahi, m1n1 >= 2.0, KVM or NTASP; no Microsoft binaries.

## 1. Staged plan (the order is fixed; each stage starts only from a PASS of the previous one)

| Stage | Name | Needs | Exit criterion |
|---|---|---|---|
| S0 | Design review | G0 | Marco accepts PRD, ARCHITECTURE and the four ADR drafts |
| S1 | Bench part 3 model first | S0; bench parts 1-2 | matrix of TEST-STRATEGY U4-U9 prints and matches the declared expectations |
| S2 | Host code and host tests (no hardware) | S0 | all host unit tests pass; `ehw3` has no write path |
| S3 | **G1 read-only measurement day** | S1, S2, backup, Marco + Ciani | M0..M8 table complete (each value tagged `pre-shutdown` or `state-independent`), zero writes, ledger rows graded |
| S3b | **G1b `wel2.usb=probe` on hardware** | S3, Marco's go | DART verdict and DWC3/xHCI facts after the hand-over, shown to Marco; no write |
| S4 | Route decision (documents only) | S3 | ADR dma-route updated with the numbers: (a) confirmed or switch criterion fired |
| S5 | **G2** register writes without DMA, EDK2 test build | S4, Marco's go | host mode ready, xHCI halted (`PORTSC` connect is recorded, not required: ADR usb-host-ladder) |
| S6 | **G3** DMA by bypass: keyboard, then read-only stick | S5, Marco's go | typed key, read checksums, read-direction coherency probe |
| S7 | **G4** Windows with the SSDT | S6 | xHCI started, devices listed, Setup reacts |
| S8 | Soak and cleanup | S7 | 20-30 minute run, docs and STATUS updated |

Parallel work (no hardware): S1 and S2 run side by side; the docs (ADR updates, bench ledger rows) follow each stage.

Gate G5 (install target on a USB disk) has its own list, U-30 onward: [G5-TASKS](G5-TASKS.md).

## 2. Task list

| ID | Task | Stage | Effort | Needs gate | Output |
|---|---|---|---|---|---|
| U-0 | Read the public sources the implementer needs (xHCI spec capability/operational registers, DWC3 register map facts, the DART PTE only if route (b) fires); record each register offset with its source in `WatariUsbRegs.h` comments; the DWC3 init **order** comes from the public DWC3 documentation and the xHCI specification only (facts and ordering, ADR-0007 `docs/adr/0007-independent-from-ntasp.md`; no code or sequence is copied from NTASP, Linux, Asahi, m1n1 >= 2.0 or KVM) | S2 | 3 h | no | register header with source tags |
| U-1 | `WatariUsbPlatformLib`: node parser, `WATARI_MMIO_OPS`, panel strings; host tests with a fake register file and write log | S2 | 4 h | no | library, tests |
| U-2 | `WatariDartDxe`: probe, pure `Decide`, `ApplyBypass`, route protocol; table test of 32 rows (TDD: locked row first) | S2 | 5 h | no | driver, tests |
| U-3 | `WatariDwc3HostDxe`: step table, `Quiesce`, ready protocol; tests (TDD: wrong GSNPSID first) | S2 | 6 h | no | driver, tests |
| U-4 | `WatariUsbSsdtDxe` + ASL template + `tools/check-dsdt-usb.py` | S2 | 4 h | no | driver, template, check |
| U-5 | Layer `usb_windows.c`: parse (incl. the `wel2.usb.gate=` and `wel2.usb.powered=` tokens), window table, map, `usb` member of `struct wel2_gfdt_in` and its fill function, stage-2 pool check; `el2/tests/test_usb_windows.c` (TDD: empty cmdline = off). Pool numbers: stage 2 uses 19 of 24 tables on the M1 map [verified: R: `el2/boot/README.md` Pools]; four DWC3 granules plus two DART granules per controller need up to 2 new level-3 tables per controller, so the pool is checked and grown in the same change if short | S2 | 5 h | no | layer module, tests |
| U-6 | `tools/m3a/ehw3.py` + tests (no write path, power guard, dry run) | S2 | 4 h | no | tool, tests |
| U-7 | Build integration: `-D WATARI_M1_USB`; re-anchor check 2 on the stock USB module names (or exclude `Watari*`) so production keeps `WatariUsbPlatformLib`/`WatariUsbSsdtDxe`; test-build check set; negative tests (production + flag by mistake fails; a stock `XhciDxe` in production fails; `WatariUsb*` in production passes) | S2 | 3 h | no | script and DSC change |
| U-8 | Loader: `--gate G2/G3` flags that scan the **full** boot-argument string incl. raw `--args`; the ADT-derived power check before `kboot_boot` for any `wel2.usb` other than `off`, passing `wel2.usb.powered=<mask>`; runbook text | S2 | 3 h | no | loader change |
| U-9 | Bench part 3 extensions: DART initial states, lock/error/no-bypass variants, AC64 option, xHCI behind DART at the real address, AIC 777/781 wiring (the bench owner's tasks P3-1..P3-3 plus the additions of TEST-STRATEGY 3) | S1 | 8 h | no (bench only) | model patches |
| U-10 | Bench checks U1-U11 as scripts with declared expectations; the matrix run | S1 | 6 h | no | checks, report |
| U-11 | Bench Windows binding run (U12): xHCI node behind the model, device listing through `autounattend` output | S1 | 4 h | no | report (needs the single QEMU slot) |
| U-12 | Procedure `docs/procedures/m3a-usb-g1-readonly.md` for the G1 day, with the backup and abort rules | S2 | 3 h | no | procedure |
| U-13b | **G1b day**: `wel2.usb=probe`, EDK2 test build, loader power check; verdict photo | S3b | day | **G1b** | addendum to `re/m3a-usb-measurements.md` |
| U-13 | **G1 day**: run `ehw3` M0..M8, photo/log, grade ledger rows | S3 | day | **G1** | `re/m3a-usb-measurements.md` |
| U-14 | Update ADR dma-route with the measurements; Marco decides route and the G2 scope (host only? PHY windows?) | S4 | 2 h | no | ADR update |
| U-15 | **G2 day**: EDK2 test build in mode `host`, keyboard plugged before boot; one step per power cycle | S5 | day | **G2** | log, photo |
| U-16 | **G3 day**: mode `dma`; keyboard, then raw SCSI reads of block 0 and the 64 MB region by `WatariUsbRoReadDxe` (no Block I/O, no `UsbMassStorageDxe`, no write opcode), read-direction coherency probe | S6 | day | **G3** | log, photo, checksums |
| U-17 | Decide `_CCA`, `_CID`, DMA type; fill the SSDT facts | S6 | 2 h | no | ADR update |
| U-18 | **G4 day**: production-plus-SSDT firmware, Windows with the stick attached | S7 | day | **G4** | log, photo |
| U-19 | Window release hypercall `WEL2_USB_RELEASE` (next free vendor id after `0xC6000005` at implementation): the layer only narrows (DWC3 to 0x8000, DART windows unmapped); the DXE calls it at ExitBootServices in the G4 configuration | S6 | 3 h | no (Marco's approval of the layer addition, Q-5) | layer + driver |
| U-20 | Route (b) only if a switch criterion fired: DART PTE format read, `usb-dart-xlat` layer module, the guest memory view below 4 GB | S4+ | 20+ h | **new gate** | separate design |
| U-22 | Optional layer canary: CRC of the layer's text, rodata and stage-2 root tables once per second, `LAYER CRC BAD` in the catch band (ADR bypass-isolation); only if Marco asks | S7 | 3 h | no (Marco's request) | layer + tests |
| U-21 | End of session documentation: diary, `docs/STATUS.md`, ADR numbering at merge, `docs/INSTALLED.md` untouched (nothing installed) | each | 1 h | no | docs |

Cut lines if time runs short: U-22, U-11 (the Windows binding run can be replaced by the real G4), the 32-row exhaustive table in U-2 (keep the six named verdicts).

## 3. What an agent may and may not do on this subsystem
- May: write host code and tests, bench models, documents.
- May not: start or request a hardware write step; run `wel2.usb=host|dma` on a real M1; connect any disk other than the dedicated empty stick; plan a RAM post-mortem; download anything.
- Every finding is checked by an independent verifier (CLAUDE.md); the bench model author does not read the consumers (`draft-m1-bench-independence.md`).
