<!-- SPDX-License-Identifier: MIT -->
# Next session: preparation and M3a day 7

Written 2026-12-22 after day 6 (`docs/sessions/2026-12-22-marco-01.md`). **Status: plan. Nothing here is approved for hardware**; each jump needs Marco's explicit go.

**Goal:** find out why the USB controller sees no device (F-56), and close the 20-minute soak. G3 (DMA) waits until a port shows `CCS=1`.

## Decisions for Marco
| # | Question | Recommendation |
|---|---|---|
| D-1 | May we read the USB-C power controller (CD3217) over I2C from m1n1? It is a bus transaction: it writes the I2C controller and the register address. Today `docs/design/watari-usb/PRD.md` and `tools/m3a/README.md` forbid it | Yes, status registers only, through an ADR that amends both files **before** the tool is written. It tells whether the port supplies 5 V The same ADR must cover the PHY reads of part A item 4: the README also excludes PHY power-up registers |
| D-2 | Q-2: may the layer open the USB2 PHY window to the G2 test driver, with writes? | Decide after the reads of part B step 5; prepare the ADR now |
| D-3 | Keyboard: run the 13-word read (`day6b-spikbd-g1b-words`)? | Yes. It writes nothing and gives the clock divider |
| D-4 | Keyboard G2 (first writes to SPI3 and the enable pin)? | Not on day 7; decide after the 13 words |

## Part A: before the day, no M1 needed
Connect the data disk first: bundles and two test suites need it.

1. **Virtual power gates (F-54).** `resolve_gate` in `tools/m3a/ehw2.py` keeps refusing a gate with no real ancestor. The callers (`ehw3.py`, `usb_power.py`) may skip such a gate only when its whole parent chain is virtual and complete **and** the same node has at least one real gate; every real gate must still be ACTIVE. The result must not depend on the order of the gates in the ADT, and the skip must appear in the JSON `warnings` (the host script did neither). A missing id, a cycle or a duplicate stays a refusal. Add the real chains `[261, 346]` and `[260, 345]` with parent 294 as fixtures. Independent review.
2. **Read-back in small blocks (F-55).** The rate test reads 256 KiB at a time. Test with the fake proxy.
3. **G2 driver: read `PORTSC` again.** At least 500 ms after host init and then during the whole hold, printing every change. Bench test with a device that connects late. This is the cheapest explanation of F-56 and must be excluded first.
   **Code done 2026-12-22** (branch `marco/day7-portsc`; bench `tools/m1bench/run-usb-g2.sh host-late`). Only the `--usbhost` firmware has it (`WatariDwc3PortWatch.c`; G3 and G5 are unchanged). The block shows `ports read N times to T ms; longest not sampled a-b ms`, then per port `portN usb2|usb3 first=<PORTSC> latest=<PORTSC> no change|change@<ms>ms` and `portN CCS= PED= speed= PLS= ccs-seen= csc-seen= nodata-seen=` (ports numbered from 1; times count from host init). `no change` covers only the reads made: look at the `not sampled` interval too; `csc-seen=1` means the port logged a connect change, also one between two reads. If `first=` already has CSC (bit 17) set, `csc-seen=1` says nothing about later changes (the bit is sticky and never cleared).
4. **USB port reader, read only.** A host tool that, before the jump, prints for one controller: the USB2 PHY control and host-signal registers, the pipehandler mux, and (only with D-1) the CD3217 status. Addresses: `re/m3b-usb-display-windows.md` 2.2 and 2.3. Same power check as `ehw3.py`; dry-run golden file; independent review. Limit: before the jump the hardware is still as m1n1 left it (device mode), so these reads show the starting point, not what G2 sees.
5. **ADR draft for the PHY window (Q-2):** which registers, which writes, what the layer refuses. Code only after D-2.
6. **Run the two suites skipped on 12-22:** `tools/m3a/test_fallback_guard.sh`, `tools/test-usbboot-flavour.sh`.
7. **Rebuild the bundles as `day7-*`**, with new hashes in this file. The `day6b-*` tools still stop at G1.

**Ready for the day when:** items 1, 2, 3, 4, 6 and 7 are done and reviewed, preflight passes on the host Mac, and a backup of the M1 is confirmed.

## Part B: the day, in this order
1. **E, then W1a with the small blocks**, as on day 6. W1a validates F-55.
2. **Soak W2, 8 cores, 20 minutes.** Before the USB steps, so that nothing else cuts it short. Photos at 0, 5, 10, 15 and 20 minutes. **Nobody touches the M1 until the last photo**; put a note on the keyboard. PASS: page unchanged, `CATCH N` grows, no reset.
3. **G1 on controllers 1 and 0 with the bundled tool, no workaround.** PASS: exit 0 and `CanSetBypass` on both. This validates F-54.
4. **G1b on controller 1.** PASS: `CAN-SET-BYPASS` steady during the hold. G2 requires it.
5. **Port reads on controller 1 (part A, item 4)**, three times, each from a fresh power-on: nothing plugged; a USB stick with a light; the hub of day 6. Write down each time whether the light is on.
6. **G2 on controller 1** with the stick plugged before power-on, directly or through a plain adapter, no hub. Video from the jump to the end of the hold; write down whether the light is on **during the hold**. PASS: `dwc3 host ok`, `HCH=1`, the `hcsparams1` line, at least one `portN usb2|usb3|usb? first=` line. Photograph also the `ports read ... longest not sampled` line.
7. **Keyboard 13-word read**, if D-3 is yes.

## How to read the USB result
| Light / 5 V | G2 port | Meaning and next step |
|---|---|---|
| off | `CCS=0` | no power on the port: work on the CD3217 comes first |
| on | `CCS=0` | power is there and, with the repeated reads, timing is excluded: the USB2 PHY is the main suspect, go to D-2 |
| on | `CCS=1` | the port works: G3 can be planned. If the first read says 0 and a later one 1, day 6 looked too early; otherwise the hub is the suspect |
| off | `CCS=1` | unexpected: repeat once, then stop and compare notes |

A stick without a light proves nothing about power; use one whose light is known to work in macOS.

## Not on this day
USB G3 to G5, keyboard G2, any write to the CD3217 or to the PHY, any disk write on the M1.
