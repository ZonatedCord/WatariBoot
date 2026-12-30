<!-- SPDX-License-Identifier: MIT -->
# Next session: preparation and M3a day 7

> **Superseded by `m3a-day8.md`.** Its evening run was on 2026-12-27 (`docs/sessions/2026-12-27-marco-01.md`).

Written 2026-12-22 after day 6 (`docs/sessions/2026-12-22-marco-01.md`). **Status: plan. Nothing here is approved for hardware**; each jump needs Marco's explicit go.

**Goal (Marco, 2026-12-22):** get past Setup's driver page, and have the internal keyboard almost working. On this day that means: find out why the USB controller sees no device (F-56), read the first keys in our own firmware (needs D-3 and D-4), and close the 20-minute soak. USB G3 (DMA) was to wait until a port shows `CCS=1`; see the note below.

> **Changed on 2026-12-27.** The host is the Arduino UNO Q (`m3a-host-unoq.md`), steps 6 and 6b are replaced by the USB ladder (`m3a-usb-ladder.md`), and `CCS=1` is no longer required before the controller runs (`docs/adr/draft-usb-host-ladder.md`). The bundle hashes below are of the **old** tools: use the table in `m3a-host-unoq.md`.

## Decisions for Marco
| # | Question | Recommendation |
|---|---|---|
| D-1 | May we read the USB-C power controller (CD3217) over I2C from m1n1? It is a bus transaction: it writes the I2C controller and the register address. `docs/design/watari-usb/PRD.md` and `tools/m3a/README.md` forbade it until the ADR | **Decided yes 2026-12-22: ADR and tool** (`docs/adr/draft-usb-port-reads.md`, `tools/m3a/usbport.py`); running it needs a yes that day, before every run |
| D-2 | Q-2: may the layer open the USB2 PHY window to the G2 test driver, with writes? | Decide after the reads of part B step 5; ADR drafted: `docs/adr/draft-usb2-phy-host-window.md` (recommends not opening the window yet) |
| D-3 | Keyboard: run the 13-word read (`day7c-spikbd-g1b-words`)? | Yes. It writes nothing and gives the clock divider |
| D-4 | Keyboard G2 (first writes to SPI3 and the enable pin)? | **Marco's decision, not taken.** Possible on day 7 as the last step, only if the 13 words match `re/m3a-spikbd-measurements.md` and every precondition of `m3a-spikbd-g2.md` holds. Main risk: a wrong pin offset drives another pin (R-6) |

## Part A: before the day, no M1 needed
Connect the data disk first: bundles and two test suites need it.

1. **Virtual power gates (F-54).** **Done 2026-12-22, reviewed; not yet run on the M1.** `resolve_gate` in `tools/m3a/ehw2.py` keeps refusing a gate with no real ancestor. The callers (`ehw3.py`, `usb_power.py`) may skip such a gate only when its whole parent chain is virtual and complete **and** the same node has at least one real gate; every real gate must still be ACTIVE. The result must not depend on the order of the gates in the ADT, and the skip must appear in the JSON `warnings` (the host script did neither). A missing id, a cycle or a duplicate stays a refusal. Add the real chains `[261, 346]` and `[260, 345]` with parent 294 as fixtures. Independent review.
2. **Read-back in small blocks (F-55).** **Done 2026-12-22, reviewed; not yet run on the M1.** The rate test reads 256 KiB at a time. Test with the fake proxy.
3. **G2 driver: read `PORTSC` again.** At least 500 ms after host init and then during the whole hold, printing every change. Bench test with a device that connects late. This is the cheapest explanation of F-56 and must be excluded first.
   **Code done 2026-12-22** (reviewed; all 6 bench cases pass; bench `tools/m1bench/run-usb-g2.sh host-late`). Only the `--usbhost` firmware has it (`WatariDwc3PortWatch.c`; G3 and G5 are unchanged). The block shows `ports read N times to T ms; longest not sampled a-b ms`, then per port `portN usb2|usb3 first=<PORTSC> latest=<PORTSC> no change|change@<ms>ms` and `portN CCS= PED= speed= PLS= ccs-seen= csc-seen= nodata-seen=` (ports numbered from 1; times count from host init). `no change` covers only the reads made: look at the `not sampled` interval too; `csc-seen=1` means the port logged a connect change, also one between two reads. If `first=` already has CSC (bit 17) set, `csc-seen=1` says nothing about later changes (the bit is sticky and never cleared).
4. **USB port reader.** `tools/m3a/usbport.py --ctl 0|1 [--cd3217]`: PMGR power check, then the USB2 PHY and pipehandler words; only with `--cd3217`, five CD3217 status registers over I2C0 (ADR `docs/adr/draft-usb-port-reads.md`: an I2C read writes the controller and the register address). Limit: before the jump the hardware is still as m1n1 left it (device mode), so these reads show the starting point, not what G2 sees.
   **Code and ADR done 2026-12-22** (host test with a fake proxy and golden files; **reviewed twice, not run on the M1**). The I2C bit positions and most CD3217 field meanings are [hypothesis]. To check without a device:
   ```
   python3 -I tools/m3a/test_usbport.py
   python3 -I tools/m3a/usbport.py --ctl 1 --cd3217 --dry-run
   ```
   All `day7-*` bundles contain `usbport.py`.
5. **ADR draft for the PHY window (Q-2):** which registers, which writes, what the layer refuses. Code only after D-2. **Draft written** (2026-12-22, not approved): `docs/adr/draft-usb2-phy-host-window.md`.
6. **Run the two suites skipped on 12-22:** `tools/m3a/test_fallback_guard.sh`, `tools/test-usbboot-flavour.sh`. **Done 2026-12-22:** 61 and 56 passed, 0 failed.
7. **Rebuild the bundles as `day7-*`**, with new hashes in this file. The `day6b-*` tools still stop at G1.
   **Seven built 2026-12-22**, all from commit `968d3e2`, `dirty=0`, `SHA256SUMS` checks OK, no e4/e1 fallback in any. Older `day7-*` builds are in `$WATARI_DATA/day7-old`: do not use them. The preflight must still run on the host Mac. The keyboard clocks are marked `placeholder` because they come from macOS, not from G1. `day7-j293` holds the new Windows image: copying it to another Mac needs Marco's yes (the approval of 2026-11-15 was for the old one).

   | Bundle | Use | SHA-256 of `WATARI_M1_EFI.fd` | SHA-256 of `SHA256SUMS` |
   |---|---|---|---|
   | `day7-j293` | Windows step and soak (with `winram/`) | `fdb2d443c13535b7ba3e6864fee0f447c1121708c34591fa09d99749bacb53fa` | `db484e017433f859ccffa8f716c195f345005556cb9c1a9b44308513c2dfdc19` |
   | `day7-usbprobe` | USB G1b | `a3fa9c30a947d54fe82de77b9c83ba2f37d41d117d70cee93d3be93bf0dd06ad` | `2279074d113d63e7328b142347d0a6514c07a3bc040d38fc1349d3b50bb15e6b` |
   | `day7-usbhost` | USB G2, repeated port reads | `811cc1ab2a36882d43236eac187c8ff5880a544d2a064ae7f6d1764fcd18c355` | `51c056b5f3afa9ff527c7303dcee5716f36da180f746bc35e3eccbd9c138b9c0` |
   | `day7-usbhost-susphy` | USB SUSPHY trial (step 6b), **one extra write** | `b6bf254e24608437857abd62a3220916697f500f48372e40d64680a9e85f9135` | `12cc032f3d7fcef165b394f531c58645ccd81df0dcd106cd4cc69a7d261ae33e` |
   | `day7c-spikbd-g1b` | keyboard G1b, pin levels | `m3a-host-unoq.md` | `m3a-host-unoq.md` |
   | `day7c-spikbd-g1b-words` | keyboard G1b, 13 words (D-3) | `m3a-host-unoq.md` | `m3a-host-unoq.md` |
   | `day7c-spikbd-g2` | keyboard G2/G3, **writes** (D-4) | `m3a-host-unoq.md` | `m3a-host-unoq.md` |

   The three keyboard rows were rebuilt as `day7c-*` (their commit must contain `3eb2271`, their hashes are in `m3a-host-unoq.md`); the `day7-spikbd-*` and `day7b-spikbd-*` builds are kept and must not be used.

**Ready for the day when:** items 1, 2, 3, 4, 6 and 7 are done and reviewed, preflight passes on the host Mac, and a backup of the M1 is confirmed.

## Part B: the day, in this order
1. **E, then W1a with the small blocks**, as on day 6. W1a validates F-55.
2. **Windows step and soak W2 in one jump** (8 cores, 20 minutes), bundle `day7-j293`. Before the USB jumps, so that nothing else cuts it short. The soak uses the new image, so **one jump serves both**: first the Windows screen, then 20 minutes on it.
   **What is new:** the image (`build-winram-image.sh --setup-media`, `re/driver-page-tests.md`) lets Setup find install media, so it should pass the driver page. **Nothing can be installed from it** (`install.wim` is a stub with an empty image), and there is no keyboard or mouse: the page just stays.
   On the host Mac, from the bundle, target freshly booted in m1n1 proxy mode (set up as `m3a-day6.md` section 1, with `day7-j293`); Marco's go in chat before the jump:
   ```sh
   cd "$HOSTDIR/work/day7-j293" && shasum -a 256 -c SHA256SUMS && (cd winram && shasum -a 256 -c winram.img.sha256)
   python3 monday.py confirm image-ok --by Marco --note "setup-media image, sha256 13ee6f507d75752e"
   python3 monday.py rung W1a --force-gate "D0-D4 passed on 2026-11-17, docs/sessions/2026-11-24-ciani-01.md"   # rate test, no jump
   python3 monday.py verdict W1a PASS --note "<MB/s, read-back identical>"
   # power cycle the target, m1n1 proxy mode again, export M1N1DEVICE and MONDAY_OUT again
   python3 monday.py rung W2 --marco-go --force-gate "D4 passed 2026-11-24 (W2 PASS); W1c-e1 not run today"
   ```
   The loader must print `RAMDISK PLAN: winram.img: 748683264 bytes ... sha256 13ee6f507d75752e`; another size or hash is the wrong image: stop before the jump.
   **Expected screen:** "Attendere", then the **language page** "Seleziona le impostazioni della lingua" (Italiano / Italiano). On the bench it came 90 to 183 s after the jump (QEMU, not the M1); on the M1 the time is **unknown**.
   **If the driver page appears** ("Installa il driver per visualizzare l'hardware"): the kernel and Setup run, but Setup did not find the media. Check the loader's `sha256` line (the old image gives exactly this page). If it was the new image, the M1 differs from the bench: photograph, record the time, and **still run the 20-minute soak** on that page; no second Windows jump that day.
   **Photos:** video with a stopwatch from `kboot_boot(0x...)`; a photo at every screen change; one of the first Setup page with its time; then the whole panel and the band rows at 0, 5, 10, 15 and 20 minutes from that page, and two band photos 30 s apart at 20 minutes. **Nobody touches the M1 until the last photo**; put a note on the keyboard.
   **Stop rules:** a stop code, a layer `FATAL`, a red square or a reset: photograph all of it, record the minute, power off. No change at all (spinner, ticker, squares) for 10 minutes before Setup, or no Setup page 40 minutes after the jump: same. Hot case, fan noise or smell: power off at once.
   **PASS (soak):** after 20 minutes the language page is still on screen and unchanged, `CATCH N` grows between the two last photos, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, `CPU_ON OK 7 REF 0 UP 01234567`, no reset. Then `python3 monday.py verdict W2 PASS|FAIL|ABORT --note "..."` and power off. Windows PASS (the language page) and soak PASS are recorded separately in the diary.
3. **G1 on controllers 1 and 0 with the bundled tool, no workaround.** PASS: exit 0 and `CanSetBypass` on both. This validates F-54.
4. **G1b on controller 1.** PASS: `CAN-SET-BYPASS` steady during the hold. G2 requires it.
5. **Port reads on controller 1 (part A, item 4)**, three times, each from a fresh power-on: nothing plugged; a USB stick with a light; the hub of day 6. Write down each time whether the light is on. **Ask for Marco's yes before every run; without it, do not run.** This covers the PHY reads too, with or without `--cd3217`. On the host Mac, in zsh, from the rebuilt bundle, target in m1n1 proxy mode; set `CASE` to `empty`, `stick` or `hub`:
   ```sh
   source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/work/m3a-payload"
   shasum -a 256 -c SHA256SUMS
   export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)
   [ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
   CASE=empty
   python3 -I usbport.py --ctl 1 --cd3217 --dry-run
   PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" python3 usbport.py --ctl 1 --cd3217 --out "$HOSTDIR/work/photos/usbport-ctl1-$CASE.json" 2>&1 | tee "$HOSTDIR/work/photos/usbport-ctl1-$CASE.txt"
   echo "exit=${pipestatus[1]}"
   ```
   Exit 2: a part was refused; read why, do not force it. Exit 3 (fault, NACK, time-out, an answer not accepted, Ctrl-C): stop the port reads, do not retry, keep the `.txt`.
6. **G2 on controller 1** with the stick plugged before power-on, directly or through a plain adapter, no hub. Video from the jump to the end of the hold; write down whether the light is on **during the hold**. PASS: `dwc3 host ok`, `HCH=1`, the `hcsparams1` line, at least one `portN usb2|usb3|usb? first=` line. Photograph also the `ports read ... longest not sampled` line.
6b. **SUSPHY trial (optional).** Only after the plain G2 of step 6, only if it ended with `CCS=0` on every port **and** there was 5 V (the light on during the hold), and only with **Marco's yes** in chat that day. Fresh power cycle, same port and device. Firmware: a `tools/build-edk2-m1.sh --bgr8 --usbhost --usbhost-susphy-trial` build (manifest `usbhost_susphy_trial=1`), bundled with `WATARI_M1_USBHOST_OK=1 WATARI_M1_USBHOST_SUSPHY_OK=1`; never a fallback; bundle `day7-usbhost-susphy`. Why: our G2 sets `GUSB2PHYCFG.SUSPHY` with the controller halted, U-Boot does not [hypothesis: a suspended USB2 PHY with Run/Stop = 0 may never report a connect] (`docs/adr/draft-usb2-phy-host-window.md`, recommendation 1). One jump gives both answers: 10 s of the hold exactly as the plain build, then **one** extra write clearing only bit 6 (none if any port already had CCS), then 16 s of reads (hold 26 s). Film the whole hold. Photograph the two `susphy trial:` lines and the port lines. `ccs@<ms>` against `cleared at <ms>` tells in which phase a device appeared. Abort: `READ-BACK MISMATCH` or `reads all-ones`: photograph, power off, no retry. **The QEMU model has no SUSPHY behaviour: the bench (`run-usb-g2.sh susphy-trial` and `susphy-ccs`) proves only our sequence.**

6c. **Instrumented device (optional).** After the stick run of step 6, the same G2 with an Arduino UNO Q in place of the stick: `unoq-usb-probe.md` (Marco's yes for each jump).
7. **Keyboard 13-word read**, if D-3 is yes: bundle `day7c-spikbd-g1b-words`. It passes only with `probe pinfunc ok` seen on the M1 (a `WRONG`: stop, **no G2**). Compare with `re/m3a-spikbd-measurements.md`.
8. **Keyboard G2 and key echo**, only if D-4 is yes in chat that day and step 7 matches: bundle `day7c-spikbd-g2`, procedure and abort rules in `m3a-spikbd-g2.md`. Last step of the day.

## How to read the USB result
| Light / 5 V | G2 port | Meaning and next step |
|---|---|---|
| off | `CCS=0` | no power on the port: work on the CD3217 comes first |
| on | `CCS=0` | power is there and, with the repeated reads, timing is excluded: the USB2 PHY is the main suspect, go to D-2 |
| on | `CCS=1` | the port works: G3 can be planned. If the first read says 0 and a later one 1, day 6 looked too early; otherwise the hub is the suspect |
| off | `CCS=1` | unexpected: repeat once, then stop and compare notes |
| on | trial: `CCS=1` with `ccs@` later than `cleared at` | SUSPHY likely hid the device [hypothesis]; repeat once to be sure. Then change the G2 sequence (new ADR or review before any firmware change); the PHY window is not needed for this |
| on | trial: `cleared at`, still `ccs@none` | clearing SUSPHY late did not help; it is not excluded as a cause. Next difference from U-Boot, or D-2 (option C of the ADR) |
| on | trial: `skipped, CCS seen in phase 1` | the port works without the change: nothing to conclude about SUSPHY |

A stick without a light proves nothing about power; use one whose light is known to work in macOS.

## Not on this day
USB G3 to G5, keyboard writes without D-4, any write to the CD3217 or to the PHY (step 6b writes one bit of the DWC3, not of the PHY block), any disk write on the M1.
