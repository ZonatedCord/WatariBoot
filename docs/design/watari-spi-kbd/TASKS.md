<!-- SPDX-License-Identifier: MIT -->
# TASKS: internal keyboard (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft (a design task list; the implementation plan proper is written by `writing-plans` after Marco approves the design, gate G0)
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Efforts are **[hypothesis]**, in agent-hours of Sonnet work without Opus review. Rules for every task: no download or install without a confirmed backup (this includes a WDK: Q-3); one QEMU at a time; nothing here approves a hardware step; code is written from facts, specifications and our own measurements, never copied from Linux/Asahi, m1n1 >= 2.0, KVM or NTASP; no Microsoft binaries in the repo; nothing about Windows internals beyond public documentation.

## 1. Gate ladder (the order is fixed; each gate starts only from a PASS of the previous one and a yes from Marco where marked)

| Gate | Name | Needs | Writes to hardware? | Exit criterion |
|---|---|---|---|---|
| **G0** | Design review | this design | no | Marco answers Q-1..Q-12 (at least Q-1..Q-4) and accepts PRD, ARCHITECTURE and the four ADR drafts |
| **G1** | Read-only host day: ADT + PMGR | G0, backup, Marco + Ciani, m1n1 proxy | **no** (reads of the host's ADT copy and PMGR registers) | `ehw4` A0..A5 table complete; window table, pin numbers, interrupt numbers, reference clock and layout code filled with `[HW]`; the four power states known |
| **G1b** | `wel2.spi=probe`: guest reads | G1 shows all domains on; Marco's yes (Q-5) | **no write, but the read-only claim rests on assumed offsets**: a wrong offset (H-1, H-11) could be a FIFO pop or a read-to-clear. First run: **pin levels plus only the words G1 confirms**; the remaining whitelist words need Marco's explicit acceptance of the residual risk (Q-5) | values printed and graded against H-1; shown to Marco |
| **G2** | `wel2.spi=poll`: first writes, EDK2 test driver | G1b graded; Marco's yes | **yes**: the enable pin, SPI3 registers | reset pulse, handshake, accepted descriptors printed; raw packets captured; CRC variant and request order graded |
| **G3** | Key echo in EDK2 | G2 PASS | yes (same as G2) | a typed fixed phrase appears on the panel, 100 of 100; ready-line behaviour recorded |
| **G4** | **Windows Setup keyboard (polling)** | G3 PASS; bench S10-S12 PASS; driver built and test-signed; image with driver folder; Marco's yes | yes | Setup's language page advanced and a text field filled **from the laptop keyboard, nothing plugged in** (the goal of 2026-12-14) |
| **G5** | Interrupt mode `wel2.spi=irq` | G4 PASS; AIC device-IRQ path validated on hardware; Marco's yes | yes + a new interrupt route | interrupts taken = reports submitted; no storm over a 10 minute run |
| **G6** | Trackpad as relative pointer | G4 PASS; raw record capture; Marco's yes | yes | the pointer moves and a click is registered in Setup |
| **G7** | Soak and re-init | G4 (and G6 if done) | yes | 30 minutes of typing and one forced device reset: zero hangs, no stuck key |
| **G8** | (optional) EDK2 ConIn | G3 PASS, Q-2 answer | yes | `EFI_SIMPLE_TEXT_INPUT_PROTOCOL` provider reads a key at a firmware prompt |
| later | Precision Touchpad, Fn/Globe layer, sleep/resume, runtime power | separate designs | | outside this design |

## 2. Staged plan

| Stage | Name | Needs | Exit criterion |
|---|---|---|---|
| S0 | Design review | G0 | Marco accepts the design |
| S1 | Host libraries and tests (no hardware) | S0 | `make -C drivers/spi-hid test` passes: core, ctrl, pin, hid-desc, fuzz with the fixed seed |
| S2 | Layer module, tools, SSDT (no hardware) | S0 | `el2/tests/test_spi_windows.c`, `test_ehw4.py`, `check-dsdt-spikbd.py` pass; `wel2.spi=off` byte-equal on the bench |
| S3 | Bench part 4 (SPI3 model, fake device, AIC 617) | S1, S2 | TEST-STRATEGY S1-S9 pass as "bench-consistent" |
| S4 | **G1 day** | S2, backup, Marco's yes | M-1 |
| S5 | **G1b day** | S3, S4, Marco's yes | graded table |
| S6 | Windows build environment and driver | S1, Q-3 decided | `WatariSpiHid.sys` builds and a test-signed package exists |
| S7 | Bench Windows PE run (S10-S12) | S3, S6 | the fake keyboard types into PE |
| S8 | **G2, G3 days** | S5, Marco's yes | key echo |
| S9 | **G4 day** | S7, S8, Marco's yes | M-3 |
| S10 | G5, G6, G7, G8 as decided | G4 | per gate |

S1, S2 and S6 run side by side; S3 follows S1 and S2; the documents (ADR updates, bench ledger rows) follow each stage.

## 3. Task list

| ID | Task | Stage | Effort | Needs gate | Output |
|---|---|---|---|---|---|
| K-0 | Read the public sources the implementer needs: the HID report descriptor/usage tables (USB-IF HID specification and HID Usage Tables), the ACPI specification sections on resource descriptors and `_DSD`, the VHF and KMDF pages; record each fact with its source in the headers. The SPI controller and the transport come only from our measurements (and from public documentation if it appears: Q-7) | S1 | 3 h | no | source-tagged headers |
| K-1 | `spihid-core`: wire profile table, packet encode/decode, reassembly, discovery state machine and script, descriptor check; host tests (TDD: flipped-bit CRC first) | S1 | 8 h | no | library, tests, fixtures |
| K-2 | `spihid-ctrl`: regmap table (all `ASM`), PIO engine, FIFO model tests (TDD: `usable=false` writes nothing first) | S1 | 5 h | no | library, tests |
| K-3 | `spihid-pin`: allowed-pin set, pin map table, tests (TDD: foreign pin first) | S1 | 3 h | no | library, tests |
| K-4 | `tools/m3a/ehw4.py` + tests (no write path, power guard, dry run, fixture ADT) | S2 | 4 h | no | tool, tests |
| K-5 | Layer `spi_windows.c`: parse, window table, map, gfdt member and fill, pool check; `el2/tests/test_spi_windows.c` (TDD: empty cmdline = off) | S2 | 5 h | no | layer module, tests |
| K-6 | Loader: `--gate G2/G5` flags scanning the full boot-argument string; ADT-derived power check; `wel2.spi.powered=`/`wel2.spi.layout=` tokens; runbook text | S2 | 3 h | no | loader change |
| K-7 | `WatariSpiKbdPlatformLib`, `WatariSpiKbdSsdtDxe`, ASL template, `tools/check-dsdt-spikbd.py` | S2 | 5 h | no | EDK2 modules, checker |
| K-8 | `WatariSpiKbdProbeDxe` (test build, `-D WATARI_M1_SPIKBD`): the G1b whitelist reader, then the G2 reset/discovery/echo; build-script check that production does not contain it | S2 | 6 h | no | driver, build check |
| K-9 | Bench part 4 model: `watari-spi3`, fake HID device with options of TEST-STRATEGY 3, pin lines, AIC 617 wiring; bench checks S1-S9 as scripts. Authored by an agent that does not read K-1..K-3 | S3 | 12 h | no (bench only) | model patches, checks, report |
| K-10 | Procedure `docs/procedures/m3a-spikbd-g1-readonly.md` (G1) and `m3a-spikbd-g1b.md` (G1b): backup rule, abort rules, photo lines | S2 | 3 h | no | procedures |
| K-11 | **G1 day:** run `ehw4`, record `re/m3a-spikbd-measurements.md`, fill the window table and the pin/interrupt rows; G1 gives line numbers only; update `intr_map` data rows only when the trigger is measured at G5 or Marco accepts level (Q-12) | S4 | day | **G1** | measurement note, table updates |
| K-12 | Decide and set up the Windows driver build environment (WDK, signing, build VM) per Q-3; the persistent WDK build disk is a **separate image** (the test VM is `snapshot=on`), recorded in `docs/INSTALLED.md` and removable by `tools/uninstall-watari.sh` | S6 | 4 h + install | **backup + Marco's consent** | environment note |
| K-13 | `WatariSpiHid.sys` (KMDF + VHF): glue over the libraries, INF with `vhf` lower filter, test-signed package; static analysis and Driver Verifier on the bench VM | S6 | 12 h | no | driver package |
| K-14 | `tools/spi-kbd/make-setup-media.sh`: driver folder and answer-file fragment (`windowsPE` pass driver path) onto the winram image; the DISM-into-`boot.wim` fallback as a second option, run in the bench VM; BCD `testsigning` helper | S6 | 6 h | no | tool, README |
| K-15 | Bench Windows PE run S10-S12 (single QEMU slot) | S7 | 4 h | no | report |
| K-16 | **G1b day:** `wel2.spi=probe`, EDK2 test build, loader power check; photo | S5 | day | **G1b** | addendum to the measurement note |
| K-17 | Update the three `ASM` tables with the G1b/G2 results; Marco decides the G2 scope | S5 | 2 h | no | tables, ADR update |
| K-18 | **G2/G3 day(s):** EDK2 test build in mode `poll`; one step per power cycle; raw packets printed | S8 | day | **G2, G3** | log, photo |
| K-19 | **G4 day:** production firmware with the SSDT, RAM-disk image with the driver, Setup on the real M1 | S9 | day | **G4** | log, photo |
| K-20 | Interrupt mode: `irq` rows in the layer, driver interrupt path, bench S8 | S10 | 8 h | **G5** | code, tests |
| K-21 | (stage 2a, the trackpad as a relative mouse, written 2026-12-30, not run on the M1) Trackpad: `spihid-touch` (decode, enable report), second VHF child, relative pointer | S10 | 10 h | **G6** | module, tests |
| K-22 | EDK2 ConIn driver over the libraries (only if Q-2 says yes) | S10 | 8 h | **G8** | driver |
| K-23 | End of session documentation: diary, `docs/STATUS.md`, ADR numbering at merge, `docs/INSTALLED.md` updated if anything was installed | each | 1 h | no | docs |

Cut lines if time runs short: K-22, K-21 (trackpad), S12 (re-init check), the `poll-always` option.
Critical path to the goal: K-1..K-3, K-5, K-7, K-8 -> G1 -> G1b -> G2/G3 -> K-12/K-13/K-14 -> G4. The Windows side (K-12..K-14) can proceed in parallel with G1..G3 once Q-3 is answered, which is why Q-3 is asked first.

## 4. What an agent may and may not do on this subsystem
- May: write host code and tests, bench models, documents; read public documentation and public specifications.
- May not: start or request a hardware write step; run `wel2.spi=poll|irq` on a real M1; download or install anything (including a WDK) without the backup confirmation; copy code from GPL-licensed projects (reading them as hardware facts, cited, is allowed: Marco, 2026-12-14; Glass is a map only, never cited, see `ralph/PROMPT-kbd.md`); read NT-for-ASi / NTASP or its forks.
- Every finding is checked by an independent verifier (CLAUDE.md); the bench model's author does not read the libraries (`draft-m1-bench-independence.md`).

## 5. G4: the firmware flavour, the loader gate, and what is still missing

**Firmware (K-19):** `tools/build-edk2-m1.sh --spikbd-win` puts in `WatariSpiKbdSsdtDxe` and its platform library and leaves out `WatariSpiKbdProbeDxe`, so none of our firmware code writes the keyboard blocks before Windows' driver does [verified: module-list check `tools/check-m1-spikbd.sh`, run by the build; whether the driver can start a keyboard the probe never touched is **[hypothesis]** until G4]. `tools/m3a/build-m1-payload.sh` needs `WATARI_M1_SPIKBD_WIN_OK=1` and `spikbd_inputs=measured` (or `g2-proven`: exactly 120000000 / 8000000, the pair of the G2 run), and never takes this firmware as a fallback.

**Layer and loader:** the layer is unchanged. It knows the gates G1b, G2 and G5; `poll` needs `wel2.spi.gate=G2` and `wel2.spi.powered=0xf`, and maps `spi3` and `pinctrl_ap` read/write and `pinctrl_nub` read-only [verified: `el2/boot/spi_windows.c`]. The Windows driver writes only SPI3 and the enable pin and only reads the ready pin [verified: `drivers/windows/WatariSpiHid/Hw.c`, `drivers/spi-hid/src/pin.c`], so G4 needs no wider window. G4 is therefore a **loader** gate, `watari-load.py --spi poll --gate G4`: it sends the G2 tokens after the same PMGR power check, requires a bundle manifest with exactly one `spikbd_win=1` (and no `spikbd=1` / `spikbd_g2=1`), and that firmware is refused under `--spi probe` and `--gate G2`. The layer's log prints no gate; the loader says `gate G4: the layer is given wel2.spi.gate=G2`, and its `boot arguments:` line shows G2. A separate layer token (`G4`) would be a change to `spi_windows.c` and its host test, with the same windows; it is not done.

**Still needed for G4, none of it done:**
1. G1, G1b, G2 and G3 passed on the real M1 (G3: key echo).
2. Measured register and pin tables: the rows turn `HW` and `usable = true` only in a commit citing the measurement (Marco's decision). Until then `WatariSpiHid.sys` fails `D0Entry` and writes nothing.
3. Measured reference and bus clocks (G1 A5): build the firmware with `WATARI_M1_SPIKBD_INPUTS_MEASURED=1`.
4. The driver package **rebuilt after step 2** (the tables are compiled into it) and test-signed in the build VM.
5. Bench Windows PE run S10-S12 with that package and the fake device (K-15), including Driver Verifier.
6. A BCD copy with `testsigning on`, edited in the build VM (`bcdedit`), deviating from the unchanged BCD of the RAM-disk design (Q-8, R-10).
7. The RAM-disk image with the driver folder and answer file: `tools/spi-kbd/make-setup-media.sh --driver <dir> --out <dir> --bcd <edited bcd>`; that PE loads the driver from it is **[hypothesis]** (S11).
8. A written G4 day procedure in `docs/procedures/` (bundle with `--winram`, then `watari-load.py --rung D0/D2 --edk2 WATARI_M1_EFI.fd --ramdisk winram/<image> --spi poll --gate G4`), a fresh backup and Marco's yes on the day.
