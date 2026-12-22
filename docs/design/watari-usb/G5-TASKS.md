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
| U-32 | `WatariDiskClassify`, `WatariUsbMassStorageDxe` (guarded copy) and `WatariUsbDiskGuardDxe` | **host tests only**: every verdict as a table (APFS with a valid tag first); no write before approval and none for a refused disk in a fake-device write log; zero, two and late devices give no approval. The Apple and allow-list rows are the proposal pending Q5-2 (default refuse) | `WatariUsbPlatformLib` (exists) |
| U-33 | `--usbboot` build flavour and checks | build contains the listed modules; **the firmware build manifest and the payload manifest carry `usbboot=1`** (every other flavour writes `usbboot=0`), checked by a test, because U-36 reads that field; production build unchanged; production+flag negative test fails; payload script refuses the flavour without `WATARI_M1_USBBOOT_OK=1` | G3 code (`WatariDartDxe`, night U-1) |
| U-34 | Boot-source policy in `WatariM1BootManagerLib` | host or bench test of the three cases; no cross fallback | U-32 |
| U-35 | Layer: `wel2.usb.gate=G5` with `dma`; test that no layer window overlaps `ans`/`sart` | `el2/tests/test_usb_windows.c` cases, including the overlap test against fixture ADT ranges; `make -C el2 test` and `run-all.sh` green; `off` byte-equal | G3 layer code (the overlap test needs none) |
| U-36 | Loader `--gate G5` and `--repeat N` | fake-proxy tests: bounded, identical payload, gate required; `--gate G5` refused unless the manifest says `usbboot=1` | U-35; manifest field from U-33 |
| U-37 | `tools/usb-install/write-image.py` | every refusal rule against fixtures (untagged non-blank NTFS, exFAT, Linux, APFS refused with no override; blank and tagged accepted); **for a blank disk the typed confirmation shows that only the first and last MiB were checked and that data further on may be recoverable and will be destroyed**; dry run default; **never run on a physical disk by an agent**. The Apple rule follows Q5-2 (default refuse) | tag format |
| U-38 | `WatariUsbWriteTest` (test build) and the two-direction coherency probe. **Done on the bench** (`--usbboot --usbwrite`, `run-usb-g5.sh all-write`); hardware G5a not run | bench B: pattern equal when the backing file is read on the host; an untagged disk gives an empty write log | U-32, U-45, G3 code |
| U-39 | Bench B: USB disk on the modelled xHCI; `--usbboot` firmware loads `bootmgfw` from it | console shows DART verdict, approval, boot manager start; xHCI halted at `ExitBootServices`. **Guard cases:** APFS, untagged NTFS, damaged primary GPT, damaged backup GPT, two disks, no disk: the model or QEMU write log is **empty** and the backing files are byte-identical; no SSDT | U-33; patch 0011 overlay question |
| U-40 | `WatariUsbSsdtDxe` consumes the approval in every flavour; `CID`/`CCA` as required build inputs | build fails without them or without the guard; no approval, no table; `check-dsdt-usb.py --filled` passes | base task U-4, night B-4, U-32 |
| U-41 | Interrupt rate with Windows on the layer (`run-m2.sh` setup plus `qemu-xhci` and `usb-storage`) during a 10-minute copy, guard on | zero guard trips, and the peak arrivals of the xHCI line in any guard window are at most half of `max_events`; numbers written in `el2/boot/README.md`. A proxy only: PCIe line, TCG speed [hypothesis] | U-30 image; **pirq-guard wired with budgets** (branch `ralph/g3-prep-p6`, night task B-3) |
| U-42 | Layer: read-only periodic DART `ERROR` check, panel line | bench error variant prints the line; no write to the DART in the model log | **Marco's yes** (Q5-4) |
| U-43 | Procedure `docs/procedures/m3a-usb-g5.md` with the abort rules, no runnable erase commands | independent reviewer checks every command against the tools' options | U-36, U-37 |
| U-44 | `WatariUsbRoReadDxe`: the G3 read-only reader, raw SCSI over `UsbIo`, no Block I/O | host tests: one transmit function with a CDB allow-list (TEST UNIT READY, REQUEST SENSE, INQUIRY, READ CAPACITY, READ), every write opcode rejected; build check: the G3 build has no `UsbMassStorageDxe`; bench (TEST-STRATEGY U10): write log empty, damaged-GPT image unchanged. Night task U-1 must follow this | night U-1 (xHCI bring-up) |
| U-45 | `tools/usb-install/make-scratch-image.py`: the G3/G5a stick image (GPT, tag, data partition filled with a seeded pattern, scratch partition, ARCHITECTURE 4.2) | deterministic output (same hash twice); the classifier approves it; a copy with one byte of the tag changed is refused | tag format |

Order: U-30, U-31; U-32, U-37 and U-45 (independent); then U-33 to U-36, U-44, then U-38 to U-41, U-43 last. U-30, U-32, U-37, U-45 and the overlap test of U-35 do not depend on the unfinished G3 code.

## B. Needs hardware (each: backup, Marco's written yes, Marco present)

| ID | Task | Gate | Criterion |
|---|---|---|---|
| U-50 | Prerequisites: G2, then G3 (read-only, U-44), then G4 with the `--usbboot` firmware and a tagged stick | G2-G4 | their own criteria; `_CCA`, `_CID`, DMA type decided (read direction; write direction at G5a) |
| U-51 | Copy the image to the writing Mac, eject Arthur, write the target with `write-image.py` | before G3 (scratch stick) and before G5b (Windows disk) | dry run reviewed, then Marco runs it |
| U-52 | Write proof on the scratch stick | G5a | SHA-256 equal on a Mac, three runs |
| U-53 | First boot from USB | G5b | lock screen or desktop; bugcheck code recorded otherwise |
| U-54 | Restart and re-push | G5b | same installation boots again; VBUS question answered |
| U-55 | Soak and `chkdsk` on the bench | G5b | clean |
| U-56 | Apply the image on the M1 from WinPE (optional) | G5c | the applied disk passes U-53 |
| U-57 | Decide persistent use and the DART route for it | G5d | a written decision |
