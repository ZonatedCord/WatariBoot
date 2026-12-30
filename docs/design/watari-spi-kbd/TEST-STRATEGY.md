<!-- SPDX-License-Identifier: MIT -->
# TEST-STRATEGY: internal keyboard (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Vocabulary follows `docs/adr/draft-m1-bench-independence.md`: a bench PASS is "bench-consistent", never "works on the M1". No QEMU is started by this design session; every run below is planned, one QEMU at a time (the bench Mac has 8 GB [verified: R: `docs/sessions/2026-11-24-marco-02.md`, as cited by watari-usb TEST-STRATEGY]).

## 1. Principle: what each level can and cannot say
| Level | Can show | Cannot show |
|---|---|---|
| Host unit tests (fake register file, virtual time) | CRC and framing rules, reassembly, discovery state machine, PIO engine against a FIFO model, pin access, window table, FDT bytes, `ehw4` read-only property | anything about the real controller or device |
| Bench (QEMU M1-like machine, part 4) | layer window modes and S2AP, FDT node, SSDT binding, EDK2 test driver and the Windows driver against a **modelled** controller and device, interrupt route 617, a key reaching a Windows PE program | the real register map, CRC variant, timing, the device's behaviour after iBoot, power state (QEMU has no PMGR for it). Print this limit in every report |
| M1 read-only (G1) | ADT facts, PMGR state | what the controller does |
| M1, guest reads (G1b) | register values as iBoot left them: turns `ASM` rows into `HW` or refutes them | behaviour after a write |
| M1, EDK2 test build (G2, G3) | reset, handshake, descriptors, key reports, CRC variant, ready-line behaviour | Windows' behaviour |
| M1, Windows (G4-G7) | VHF/HID stack on this device, Setup reacting, soak | long-term power management |

**Common-mode risk (R-12 of watari-usb applies):** the bench model and the libraries are both written from the same hypotheses H-1..H-12. Rules: the model author does not read the libraries or the driver; each `ASM` row has at least one alternative selectable by a model option (CRC variant, discovery order, ready-pin polarity, FIFO depth, pop-on-read on/off); a row is "live" only if switching it changes a check; the bench report says "bench-consistent". The G1b/G2 values re-grade the rows.

## 2. Pyramid (counts are targets [hypothesis])
- **About 60 host unit tests**, milliseconds each: `drivers/spi-hid/tests/` (core, ctrl, pin, hid-desc; run with `make -C drivers/spi-hid test`, same style as `make -C el2 test`), `el2/tests/test_spi_windows.c`, `tools/m3a/test_ehw4.py`.
- **About 12 bench checks** (section 3), each a script with a declared expectation.
- **One bench Windows PE run** (a typed phrase reaches a program) and **one EDK2 run** (key echo).
- **Hardware steps** per gate (section 5), each with a precondition and a photo-able result line.

## 3. Bench checks (what part 4 must model and what each check expects)
The bench subsystem owns the model; this design **adds requirements** to it. Added rows go to the bench ledger as `ASM` until G1b/G2 grade them.

| # | Check | Model requirement | Declared expectation |
|---|---|---|---|
| S1 | `wel2.spi=off` | none | stage-2 tables **byte-equal** to a run without the option; no `/watari-spi-kbd` node; no `SPI win` log line; the whole guest FDT blob byte-identical |
| S2 | window modes | none | `probe`: a guest write to any SPI window is a stage-2 permission fault and the **layer halts with a panel dump**; reads work; `poll`: SPI3 and `pinctrl_ap` writable, a write to `pinctrl_nub` halts; `irq`: all three writable; `probe`, `poll` and `irq` without their `wel2.spi.gate=` token or without `powered` are fatal at boot (the window rows shown assume the Asahi-DT role assignment; a swapped assignment from G1 swaps the two pin-controller rows) |
| S3 | FDT node | none | node has `reg` list, `watari,mode`, `watari,pins`, `watari,gsiv` (empty unless `irq`), `watari,powered`, `watari,regmap`; a dtc dump matches a golden text |
| S4 | controller PIO | `watari-spi3` at 0x23510c000 with a 16-entry FIFO option, underrun/overflow flags, pop-on-read option | `wsh_ctrl_xfer` of 256 bytes against a loopback device returns the bytes; a stuck-FIFO option -> `WSH_E_TIMEOUT` counted in virtual time; an overflow option -> counted, and `WSH_E_TIMEOUT` if a byte was lost; the DMA-bit option set at power-up -> `init` clears it and reads it back |
| S5 | discovery matrix | fake device with options: normal, wrong CRC on one packet, truncated descriptor, descriptor over the size cap, silent device, an unrelated packet before the reply (input report, status message), reply with other type bytes | normal: descriptors accepted, one keyboard interface; bad packet CRC: dropped, the wait goes on; truncated or oversize keyboard descriptor: `WSH_E_DESC`, no VHF child; silent mandatory step: `WSH_E_TIMEOUT` at the named step; interface info and other descriptors are optional (recorded, the script goes on); unrelated or mismatching packets: dropped within the step's 1 s, then `WSH_E_TIMEOUT` (changed 2026-12-27) |
| S6 | CRC variant | model option: 3 variants | the library built for variant A passes with A and fails closed (`WSH_E_CRC`) with B and C; changing the table row switches it (proves the row is live) |
| S7 | pin lines | enable pin resets the device model; ready pin level follows queued data | after the enable pulse the device restarts its script; the ready pin is read-only in `poll` (a write halts) |
| S8 | interrupt route (mode `irq`) | SPI3 line wired to AIC 617 and the pin-controller group line | with the vSPI enabled: delivered as a level interrupt, masked from ack to EOI; disabled: not delivered and the AIC line stays masked; any other line fired 10 000 times: never reaches the guest |
| S9 | EDK2 test driver | fake keyboard emitting a scripted phrase | the panel echo shows the phrase; quiesce at ExitBootServices leaves CS inactive and the ready IRQ masked; a second quiesce is a no-op |
| S10 | SSDT binding | Windows VM run (not started in this design session) with the three windows behind the model | the device shows up, started, in Device Manager read through `autounattend`-style output (not a doctored screenshot); a wrong `_CRS` gives the expected problem code (10) |
| S11 | Windows PE keyboard | the PE image of the winram design with the driver folder and the answer-file fragment; fake keyboard typing a phrase of 200 characters at several rates | a program started in PE (a small test console app or the Setup language page) receives exactly the phrase: zero lost, zero duplicated; reported as bench-consistent. **Passed on the bench on 2026-12-30** at two rates (about 200 characters, none lost; `docs/FAILURES.md`, F-61) |
| S12 | re-init | model option "device reboots": the enable pulse mid-typing | the driver's D0 entry path re-discovers; no stuck key remains after re-init (a key-up for held keys is sent) |

Cut line of part 4: if the whole SPI3 model is dropped, S4-S8 and S11-S12 move to after G1b and run against a trace recorded from the real device (a replay model reading the fixture); S1-S3 (layer and FDT) and all host tests survive. The G1 day depends on the bench not at all.

## 4. Per-module tests

### 4.1 `spihid-core` (host)
- **First test (TDD):** `wsh_pkt_decode` of a packet with one flipped payload bit returns `WSH_E_CRC`. Then: round trip; every header field out of range (`length > data size`, `offset + length > remaining`) -> `WSH_E_FRAME`; reassembly of 1, 2, N fragments; out-of-order fragment -> `WSH_E_PROTO`; message larger than the buffer -> `WSH_E_FRAME` and reset; the discovery script against the fixture trace.
- Property tests with the fixed seed `0x57415241`: random valid headers round-trip; random byte strings never crash `decode` and never produce a success unless the CRC is right; a mutation of one bit in 10 000 random encoded packets is always caught.
- Edge cases: CRC of an all-zero packet and of an all-ones packet; zero-length data; the maximum length; a descriptor exactly at the cap and one byte over; a reply with other message type bytes or the read flag (skipped, bounded; the packet device of a reply is not examined, as in the source); a boot word as a bare 4-byte read (dropped: the boot word is a full packet of length 4); a device count of 2 (refused) and of 5 (clamped to 3).

### 4.2 `spihid-ctrl` (host)
- A **FIFO model** (16 entries, option for the size) with virtual time and a write log. **First test:** `init` with `usable = false` returns `WSH_E_REGMAP` and the write log is **empty**. Then: divider computation table (reference clock x bus frequency -> divider, rounding up, out-of-range -> `WSH_E_REGMAP`); transfer of N bytes in both directions; timeout counted in virtual time; underrun and overflow flags; chip select polarity; pop-on-read option proves the library never reads the data port outside `xfer`.
- Edge cases: `len` of 1, FIFO-depth, FIFO-depth + 1, 256; `tx == NULL` sends idle bytes; `rx == NULL` drains and discards.

### 4.3 `spihid-pin` (host)
- **First test:** `wsh_pin_out` on a pin that is not in the allowed set returns `WSH_E_PARAM` with an empty write log. Then: read-modify-write touches only the pin's register; read-back mismatch after one bounded wait -> `WSH_E_TIMEOUT`; mode below `poll` -> `WSH_E_NOTREADY` with an empty log.

### 4.4 `spi-windows` (layer, host + bench)
- **First test:** empty command line -> mode off, no windows. Then: every parser refusal of DESIGN-IN-THE-SMALL 2.5 as a table; window selection by `powered` mask; alignment assertion; pool exhaustion code; FDT fill matches the golden bytes; S1/S2 on the bench.

### 4.5 `ehw4` (host)
- No-write test (the module has no write call); power guard (unpowered block -> exit 2, no further read of that block); ADT/table disagreement is a hard stop; golden output against a fixture ADT snapshot (a saved dump of a **synthetic** ADT, not Apple data).

### 4.6 `WatariSpiHid.sys`
- The driver glue contains no logic that is not in a library (rule of ARCHITECTURE 3). It is tested on the bench (S10-S12) and with the Windows tools on the bench VM: Driver Verifier on the driver, a static-analysis pass, and a Plug-and-Play stop/start cycle (disable and enable the device) [hypothesis: the tools are available once a WDK is installed in the VM, Q-3; installation needs the backup rule].

### 4.7 SSDT
- `tools/check-dsdt-spikbd.py` with a negative test per rule (wrong memory descriptor, no `_HID`, two devices, resource not in the FDT node); the template is filled from the FDT golden file in a host test.

## 5. Hardware steps (preconditions and result lines)
| Gate | Precondition | Result line (photo) |
|---|---|---|
| G1 | backup confirmed; Marco's yes; ADT read-only | `ehw4` table complete, exit 0 or 2 with the PMGR word |
| G1b | G1 table shows all four domains on; Marco's yes; one run per power cycle | `SPIKBD: probe <offset>=<value>` lines and the pin levels; no write |
| G2 | G1b graded; Marco's yes to the enable-pin write and SPI3 writes | `SPIKBD: reset ok`, `disc <state> ok` per step, `desc kbd 0x<len> ok` or the failing step |
| G3 | G2 PASS | `key <usage>` lines for a typed fixed phrase; 100 of 100 |
| G4 | G3 PASS; driver package built and test-signed; image built; Marco's yes | Setup's language page advanced by keyboard; photo before and after; Device Manager state if reachable |
| G5 | AIC device-IRQ path validated on hardware by another subsystem (or here) | counters: interrupts taken equals reports submitted |
| G6, G7 | G4 PASS | pointer moves; soak counters, zero hangs |

## 6. Determinism and reproducibility
- Pinned toolchain per the project (clang/lld Homebrew LLVM for host and EDK2; the WDK version for the driver is recorded in `docs/design/watari-spi-kbd/BUILD-ENV.md`, Q-3). Fixed seed `0x57415241`. Fake register files and time are virtual: no sleeping, no wall clock. Fixtures carry a header line naming their source (`bench-model`, `hw-G2-<date>`, `synthetic`), and a hardware-derived fixture is added only after the corresponding gate.
- Hardware-derived traces are **private data**: they contain nothing personal in principle (key reports of a typed test phrase), but they go to `$WATARI_DATA`, and only the typed fixed phrase is committed, as an expected sequence, never raw typing.
