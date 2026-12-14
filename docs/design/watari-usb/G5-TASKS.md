<!-- SPDX-License-Identifier: MIT -->
# TASKS G5 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb`, gate G5 · Date: 2026-12-14 · Version: 0.1 · Status: draft (design task list; nothing here approves a hardware step)
- Linked documents: [G5-PRD](G5-PRD.md) · [G5-ARCHITECTURE](G5-ARCHITECTURE.md) · [G5-RISKS](G5-RISKS.md) · [G5-TEST-STRATEGY](G5-TEST-STRATEGY.md) · base [TASKS](TASKS.md)
- Numbering starts at U-30 so it does not collide with U-0 to U-22 of [TASKS](TASKS.md). `U-1`/`U-3` in `ralph/TASKS-kbd.md` are the night list's own names.
- No task downloads or installs anything. No task touches a physical disk except the hardware ones.

## A. Without hardware, behind gate tokens and test builds (buildable now)

| ID | Task | Testable criterion | Needs |
|---|---|---|---|
| U-30 | Bench A: boot an applied Windows image from `usb-storage`/`usb-uas`; find the boot-start set | scenarios A1-A6 recorded with screenshots read by the reviewer; smallest tweak set written into the recipe | one QEMU slot; ISO on the data disk |
| U-31 | `tools/usb-install/make-image.sh` + answer file + manifest | builds the image from a blank file; A4 and A5 pass; wrong ISO hash stops | U-30; if Q5-8 is refused, stop before offline registry settings |
| U-32 | `WatariDiskClassify` and `WatariUsbDiskGuardDxe` | host tests (APFS first); test build boots on bench B with approved and refused disks | `WatariUsbPlatformLib` (exists) |
| U-33 | `--usbboot` build flavour and checks | build contains the listed modules; production build unchanged; production+flag negative test fails; payload script refuses it without `WATARI_M1_USBBOOT_OK=1` | G3 code (`WatariDartDxe`, night U-1) |
| U-34 | Boot-source policy in `WatariM1BootManagerLib` | host or bench test of the three cases; no cross fallback | U-32 |
| U-35 | Layer: `wel2.usb.gate=G5` with `dma` | `el2/tests/test_usb_windows.c` cases; `make -C el2 test` and `run-all.sh` green; `off` byte-equal | G3 layer code |
| U-36 | Loader `--gate G5` and `--repeat N` | fake-proxy tests: bounded, identical payload, gate required | U-35 |
| U-37 | `tools/usb-install/write-image.py` | every refusal rule against fixtures; dry run default; **never run on a physical disk by an agent** | marker format |
| U-38 | `WatariUsbWriteTest` (test build) and the two-direction coherency probe | bench B: pattern equal when the backing file is read on the host; unmarked disk gives an empty write log | U-32, G3 code |
| U-39 | Bench B: USB disk on the modelled xHCI; `--usbboot` firmware loads `bootmgfw` from it | console shows DART verdict, approval, boot manager start; xHCI halted at `ExitBootServices` | U-33; patch 0011 overlay question |
| U-40 | `WatariUsbSsdtDxe` consumes the approval; `CID`/`CCA` as required build inputs | build fails without them; no approval, no table; `check-dsdt-usb.py --filled` passes | base task U-4, night B-4 |
| U-41 | Measure the xHCI interrupt rate under disk load; check the guard budget | a number in `el2/boot/README.md`; the guard does not trip | U-30 or U-39 |
| U-42 | Layer: read-only periodic DART `ERROR` check, panel line | bench error variant prints the line; no write to the DART in the model log | **Marco's yes** (Q5-4) |
| U-43 | Procedure `docs/procedures/m3a-usb-g5.md` with the abort rules, no runnable erase commands | independent reviewer checks every command against the tools' options | U-36, U-37 |

Order: U-30, U-31, then U-32 and U-37 (independent), then U-33 to U-36, then U-38 to U-41, U-43 last. U-30, U-32, U-37 and the host part of U-35/U-36 do not depend on the unfinished G3 code.

## B. Needs hardware (each: backup, Marco's written yes, Marco present)

| ID | Task | Gate | Criterion |
|---|---|---|---|
| U-50 | Prerequisites: G2, then G3 (with the write-direction probe added), then G4 | G2-G4 | their own criteria; `_CCA`, `_CID`, DMA type decided |
| U-51 | Prepare the target disk on a Mac with `write-image.py` | before G5a | dry run reviewed, then Marco runs it |
| U-52 | Write proof on the scratch stick | G5a | SHA-256 equal on a Mac, three runs |
| U-53 | First boot from USB | G5b | lock screen or desktop; bugcheck code recorded otherwise |
| U-54 | Restart and re-push | G5b | same installation boots again; VBUS question answered |
| U-55 | Soak and `chkdsk` on the bench | G5b | clean |
| U-56 | Apply the image on the M1 from WinPE (optional) | G5c | the applied disk passes U-53 |
| U-57 | Decide persistent use and the DART route for it | G5d | a written decision |
