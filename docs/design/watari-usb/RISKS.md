<!-- SPDX-License-Identifier: MIT -->
# RISKS: USB for Windows on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb` · Date: 2026-11-29 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-PATTERNS](DESIGN-PATTERNS.md) · [DESIGN-IN-THE-SMALL](DESIGN-IN-THE-SMALL.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Scale: probability P and impact I each L (low), M (medium), H (high); score = P x I with L=1, M=2, H=3. All probabilities are **[hypothesis]** (judgement, no data) unless a fact is cited.

## 1. Risk table
| ID | Risk | P | I | Score | Detection | Mitigation / response | Owner |
|---|---|---|---|---|---|---|---|
| R-1 | Bypass truncates to 32 bits or faults (route (a) dead). No source states the width; NTASP's "works" is weak indirect evidence [verified: usb-route 3.3] | M | H | 6 | G1 M5 (bus width) is partial; G3a keyboard with ERROR/no-DMA | route (b) per ADR dma-route; bench variants `trunc32`/`fault` show our software's behaviour first | Marco decides switch |
| R-2 | DART `CONFIG` lock set: no write possible, translation stays on with empty tables; **both (a) and (b) are dead for that controller**. NTASP never checked the bit [verified: usb-route 2.2] | L | H | 3 | G1 M1 reads bit 15 before any write | try the other controller; if both locked, USB stays closed until a way to reset the lock is found (power-cycling the PMGR domain is a hypothesis, not planned, needs its own approval); report to Marco | Marco |
| R-3 | The DWC3 AXI master drives only 32 address bits (`GHWPARAMS0`): no bypass can carry RAM above 4 GB | L | H | 3 | G1 M5 | route (b) with IOVA below 4 GB (translation fixes this case); record in ADR dma-route | Marco |
| R-4 | Coherency wrong: `_CCA` or EDK2 DmaType contradicts the hardware; silent corruption or hang. Linux DT says non-coherent (no `dma-coherent`), NTASP registers coherent; they disagree and neither is a measurement [verified: usb-route 1.2] | M | H | 6 | coherency probe (TEST-STRATEGY 8), copy test with checksums | choose by measurement; keep both DMA types selectable by the FDT property; do not install the SSDT until the probe passed | Sonnet author, Opus review |
| R-5 | USB 2.0 host needs `usb2phy`/pipehandler writes or PD controller (VBUS, orientation) that this plan excludes; the device never connects | M | M | 4 | G2 `PORTSC` empty although a device is plugged | tier-2 PHY windows behind a per-window ADR and Marco's approval; the PD route (I2C) is a separate design; plug the device before boot, try the other orientation and port | Marco |
| R-6 | A wrong USB-C step resets the SoC ("some watchdog kicks in ... forces a full SoC reset", seen mostly with USB4) [verified: m3b-usb 2.1] | M | M | 4 | panel stops, machine reboots | a reset ends the step, not the day's safety (macOS and recovery untouched); one step per power cycle; print-before-write so the last line says what ran; no retry the same day | Marco, Ciani |
| R-7 | Windows' USBXHCI rejects or mis-drives the Synopsys core without a quirk | L | M | 2 | G4 problem code in Device Manager | collect the code; the EDK2 test already proved the controller works; the next step would be a filter driver (out of scope) or `_CID` change | Marco |
| R-8 | Bypass DMA can reach the layer's 32 MB carve-out and any guest memory; a controller or driver bug could overwrite it [verified: m3b-usb 3; usb-route 3.4] | L | M | 2 | canary CRC mismatch on the panel | ADR bypass-isolation: accept, record, optional canary; route (b) is the real fix | Marco |
| R-9 | A 16 KB stage-2 granule around a tier-2 window (`usb2phy`, pipehandler) also exposes neighbouring registers [hypothesis: sizes from the ADT, not read] | M | M | 4 | ehw3 M6/M7 print the ADT `reg` sizes and neighbours | read the ADT lengths first; map only if the granule holds nothing else harmful; per-window ADR | Opus review |
| R-10 | EDK2's stock USB stack misbehaves (cache handling, ExitBootServices quiesce) and the test build then says nothing about the controller | M | L | 2 | bench U10/U11, hardware G3 | the production path does not use that stack; if it fails, the DWC3 host init is still checked by `PORTSC`/`USBSTS` reads and by Windows directly | Sonnet author |
| R-11 | Windows needs more than `_CRS` + `_CID` (IORT `_DMA`, a root-hub child, `_UPC/_PLD`); the inbox driver then fails; no Microsoft page was found on `_DMA` for an xHCI [verified: usb-route 4.4] | M | M | 4 | bench U12 (binding), G4 | template includes the root-hub child and `_UPC/_PLD` from the start; if a failure points at DMA description, the IORT variant is a new ADR | Opus |
| R-12 | The bench confirms our own assumptions (common-mode error): the bench DART/xHCI models are written from the same research | H | M | 6 | independence mechanisms, mutation sensitivity | `draft-m1-bench-independence.md` rules 1-7; the matrix is reported as "bench-consistent"; G1 values re-grade the rows | Opus |
| R-13 | A read on the G1 day hits an unpowered block and hangs the machine | L | M | 2 | `ehw3` power guard, M0 first | exit code 2 before any read; PMGR base from the ADT; read the other controller | Ciani |
| R-14 | The route (b) window "all RAM below 4 GB" is unacceptable for Windows (a few GB at most) and breaks the winram design | M | M | 4 | design review of ADR dma-route | (b) is a fallback with a stated price; a different fallback (a third route) is a new design, not a patch | Marco |
| R-15 | The stage-2 table pool is nearly full (21 of 24 used on QEMU) [verified: R: session 2026-11-24 marco-02] and the USB windows do not fit | L | M | 2 | bench U1/U2 | grow the pool in the same change; the table test counts tables | Sonnet author |
| R-16 | Marco's gates are bypassed by an agent running a write mode | L | H | 3 | loader refuses without `--gate`; stage-2 read-only windows | two independent checks (tool + hardware); gates are listed in the PRD, not in agent prompts; agents are told "no write mode on the M1" | Opus |

## 2. Debt this design takes on knowingly
- A tier-2 PHY window list that may be needed later (per-window ADR each).
- The 16 KB granule exposes the whole DWC3 4-granule window in the EDK2 stage; the release call that narrows it is optional.
- The route slot (`watari,route`) has one implemented value until route (b) is built.
- The test build carries `XhciDxe`, `UsbBusDxe` and friends: more EDK2 code than the minimal production firmware (kept out of production by a build check).

## 3. What would make us stop
- DART locked on both controllers (R-2): USB closed; report.
- Two unexplained SoC resets on one controller (R-6): stop, Marco decides.
- A write mode ever running without its gate (R-16): process failure, stop and review.
