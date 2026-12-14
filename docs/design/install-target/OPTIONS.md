<!-- SPDX-License-Identifier: MIT -->
# Where does Windows go first on the M1? Options (notes only, issue #103)

- Date: 2026-12-14 · Status: options for Marco, **no decision taken here** · Task B-5 of `ralph/g3-prep`
- Marking: [verified: source] = read in the repo or in issue #103 on 2026-12-14; [hypothesis] = not measured.
- Nothing was downloaded, installed or run. No disk was touched.

## 1. Rule first

**Arthur is connected to the M1 only after the NAS backups are done and checked** (#103 comment, points 3-4); it must not be connected while Windows runs (`docs/sessions/2026-11-24-marco-02.md` line 60). Disk operations are Marco's (#103 point 3).

Marco's plan of 2026-12-11 (the only comment on issue #103, by the repo owner account, "Plan agreed with Marco on 2026-12-11") says, quoted short:

- "a small spare stick (not the 16 GB one, Marco needs it). Enough for G3"
- "Time Machine also to the Synology NAS, in a shared folder with a **quota**" and "A plain copy of `WatariBoot-data` (about 79 GB) to the NAS"
- "Only after 1 and 2 are done and checked: Marco shrinks Arthur's APFS container with Disk Utility and leaves **128 GB** free for Windows"
- "Only then Arthur is connected to the M1, for the install."
- "The internal SSD stays out of scope until an ANS driver exists (#48)"

[verified: `gh issue view 103 --comments`.] Note: the comment is worded in the third person ("agreed with Marco"), so it is the plan as written down, not Marco's literal first-person words.

## 2. Context in four facts

1. No driver exists for the internal NVMe (Apple ANS, not on PCIe), so Windows cannot see the internal SSD. [verified: `docs/PLAN.md`, `docs/STATUS.md`, #48]
2. G1: the DART allows bypass on both controllers; G1b confirmed it from inside the layer on controller 1 only. The 15-minute soak was not completed. Bypass stays the provisional route for G3 and the first install. [verified: `docs/STATUS.md` line 5; `docs/design/watari-dart/BRIEF.md` section 1]
3. Gates in `docs/design/watari-usb/`: G2 register writes, no DMA; G3 DMA by bypass, keyboard then stick read-only then a 64 MB copy and checksum (task U-16); G4 Windows with the SSDT, xHCI started, "no write by Windows to the stick in the first run"; **G5 "Windows writing to any USB disk (the install target)" is outside the current design**. [verified: `docs/design/watari-usb/TASKS.md`, `docs/design/watari-usb/PRD.md`]
4. A RAM-disk WinPE reached Windows Setup's first screen on the bench and on the real M1, but the image holds `boot.wim` only: `install.wim` (7.5 GB) does not fit FAT32 and is left out, so Setup has nothing to install. [verified: `docs/design/watari-winram/DESIGN.md` lines 35-36 and 54; `docs/STATUS.md` line 12]

## 3. Comparison

| | (a) USB stick via the USB route | (b) RAM disk | (c) Arthur, 128 GB partition, over USB | (d) internal SSD via an ANS driver |
|---|---|---|---|---|
| **Needs first** | G2, G3, G4 pass, then **G5** (Windows writing to USB: no design yet); stick of at least 8 GB for the install source [verified: #103] | Nothing new: winram layer, driver and loader exist (T21-T24); Setup's driver page appears but cannot install | Same chain as (a) (G2-G5), plus Marco's NAS backups, Arthur shrunk by Marco, and the 2026-11-24 rule formally lifted | ANS/SART driver for Windows (a StorPort miniport, ported from Asahi) plus DART work; nothing written yet [verified: `docs/PLAN.md` line 103; #48] |
| **Effort** | Medium: G2-G4 are planned as one hardware day each (U-15, U-16, U-18); G5 needs its own design session | Already done as a bench result; to extend it to a real install it would need an install source Windows can read, which RAM alone does not give | Same as (a), plus a few hours of Marco's backup and partition work | Largest: a new storage driver for hardware that is not documented by the vendor [hypothesis on effort: weeks to months] |
| **Risk to Marco's data** | Low: the stick is a spare, nothing else is attached [verified: #103] | None: nothing is written to any disk | Highest of the four. Arthur holds the Time Machine volume (about 395 GB) and the bench data (about 79 GB) [verified: #103 comment] in one APFS container [verified: `docs/sessions/2026-11-24-marco-02.md` line 60]. An unproven DMA path, or Windows offering to "initialise" a disk it cannot read (APFS), could damage it | Highest if the driver misbehaves: it writes to the Mac's own SSD. Marco has put the internal SSD out of scope [verified: #103] |
| **What it proves** | The whole USB chain (DART bypass, xHCI, Windows driver) with a disposable device; read path at G3-G4, write path at G5 | Windows boots and reaches Setup on the real M1 without any storage driver (already shown); proves nothing about storage | The same chain as (a) on a device with real capacity; first persistent Windows | Windows as a self-contained system on the Mac's own disk: the end goal of M3b/M4 |
| **When possible** | After G3-G4-G5. G2 is implemented and passes on the M1-like bench, but has not run on hardware and needs Marco's yes [verified: `docs/STATUS.md` line 3 on `ralph/g3-prep`]. No date is claimed | Now, but only as a test, not an install | After (a) has passed through G5 on the stick and the backups are verified; the order the plan itself gives | Later: not before #48 produces an ANS driver. No date is claimed |

## 4. Reading the table (no recommendation)

- (a) and (c) share the same prerequisite chain; (c) differs only in the device. The plan in #103 already treats the stick as the G3 test device and Arthur as the install target, which orders it: stick for G3-G4, then Arthur [verified: #103 comment].
- (b) is the only option that is possible today, but it cannot produce an installed Windows. It remains useful as a regression bench for the layer.
- (d) is the only option with no external device, and the only one that is not on the critical path for the first install.
- A gap in the gates: G4 is read-only by design and G5 is not designed, so the step from "Windows sees the stick" to "Windows installs onto a USB disk" is unplanned today [verified: `PRD.md` G5 row].
- The install source (about 5-6 GB [hypothesis: ARM64 image size]) can sit on an 8 GB stick or on the Windows partition [verified: #103]; this is the only point where a second stick or Arthur is needed before G5.

## Open questions for Marco

1. Do you want a G5 design session (Windows writing to a USB disk) opened now, or only after G3 and G4 have passed?
2. For the first real write test, do you prefer the spare stick (disposable, small, slow) or Arthur's 128 GB partition (real capacity, higher risk)?
3. Is the 2026-11-24 "never Arthur on the M1" rule lifted by the four steps in #103 alone, or do you also want a read-only first connection (no Windows write) before the install?
4. Should the NAS backups (Time Machine with quota, plain copy of `WatariBoot-data`) be checked by a restore test before Arthur is shrunk, or is a successful backup log enough?
5. Which spare stick will you use for G3 (size and brand), and may it be erased entirely?
6. Is a RAM-disk run with a trimmed `install.wim` worth building as a stopgap, or is the RAM disk closed as a bench-only result?
