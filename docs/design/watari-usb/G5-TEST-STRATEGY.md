<!-- SPDX-License-Identifier: MIT -->
# TEST STRATEGY G5 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb`, gate G5 · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [G5-PRD](G5-PRD.md) · [G5-ARCHITECTURE](G5-ARCHITECTURE.md) · [G5-RISKS](G5-RISKS.md) · [G5-TASKS](G5-TASKS.md) · base [TEST-STRATEGY](TEST-STRATEGY.md) · [BENCH-STATUS](BENCH-STATUS.md)
- A bench PASS means "bench-consistent", never "works on the M1". One QEMU at a time; scratch disks only for write tests; the Windows base disk always `snapshot=on`.

## 1. Levels
| Level | Proves | Cannot prove |
|---|---|---|
| Host unit tests | classifier, write blocking, device count, refusal rules, gate parsing, layer windows vs `ans`/`sart`, image plan, loader repeat | behaviour of real disks |
| Bench A: QEMU `virt` with HVF, stock-style EDK2, `qemu-xhci` + `usb-storage` or `usb-uas` (the Windows run script already uses `qemu-xhci` with `usb-storage` [verified: R: `tools/run-qemu-windows.sh`]; `usb-uas` is new) | the image boots from USB; which boot-start settings are needed; unattended first boot; restart | ACPI-described xHCI, DART, our DWC3 |
| Bench B: M1-like machine (`wm1-usb`, TCG), layer + `--usbboot` firmware, a QEMU USB disk on the modelled xHCI | DART bypass set before the stack runs, guard with an **empty write log** on refused disks, `bootmgfw` found on USB, xHCI halted at `ExitBootServices` | coherency, width, PHY, VBUS; Windows speed under TCG |
| Hardware G5a to G5c | the M1 | long-term stability (soak) |

Bench B needs a check first: whether a QEMU USB device can be attached to the modelled controller's bus and whether patch 0011's synthetic `PORTSC` overlay must be switched off for it [hypothesis].

Bench B is run by `tools/m1bench/run-usb-g5.sh` (U-39; cases and limits in its header). What the runs settled: a QEMU `usb-storage` disk attaches to the modelled controller without any `PORTSC` overlay [verified: bench U-39]. The model has one root port, so the two-disk case goes through a `usb-hub` and a two-LUN case covers two units on one device [verified: `watari_m1_dwc3.c` sets p2 = p3 = 1]. The bench DART starts already in bypass, so the set-bypass write is not exercised by these cases (run-usb-g3.sh `g3-setbypass` does that) [verified: bench U-39]. The `g5-toolate` case (the approved disk swapped for another after the decision) does not prove that the boot-option filter would reject the second disk: no boot option is ever built for it there [verified: bench U-39].

## 2. Per module
| Module | First test (TDD) | Then | Edge cases |
|---|---|---|---|
| classifier | APFS partition plus valid tag is `DiskForeign` | all verdicts as a table; each allowed type; one unknown type | damaged primary or backup GPT, copies differ, hybrid MBR, no tag, two tags, tag of another disk GUID, zero partitions |
| mass storage + guard | a refused disk gets no Block I/O | approved disk refuses writes before the decision | zero disks, two disks, hub, two units, device after the decision |
| `write-image.py` | internal disk is refused | each rule of ARCHITECTURE 4.3 against fixture property lists | untagged NTFS/exFAT/Linux disk, wiped-table disk (accepted, confirmation shows the recoverable-data warning), two external disks, disk smaller than image, dry run writes nothing (fake writer raises) |
| `make-image.sh` | manifest lists ISO hash and partition GUIDs | the image boots (bench A) | wrong ISO hash stops early |
| boot manager policy | RAM disk present wins | USB only; neither | approved and RAM disk both present; refused disk never falls back |
| layer gate | `dma` without token is fatal | `gate=G5` accepted only with `dma` | token with `probe`/`host`, repeated token |
| loader repeat | stops after N | payload hash equal each time | proxy never returns (timeout), gate missing |
| write test driver | refuses a disk without approval, empty write log | pattern, read back, checksum | LBA range outside the scratch partition is impossible by construction |
| SSDT | no approval, no table | build fails without `CID`/`CCA` inputs | `check-dsdt-usb.py --filled` |
| internal disk (task U-35) | layer windows do not overlap fixture `ans`/`sart` ranges | | |

## 3. Bench A scenarios (task U-30)
| # | Scenario | Expected |
|---|---|---|
| A1 | applied image, no tweak, `usb-storage` | record the result (boot or 0x7B): this is the baseline, not a pass/fail |
| A2 | each candidate boot-start tweak alone, then combined | the smallest set that reaches the lock screen |
| A3 | same image on `usb-uas` | reaches the lock screen |
| A4 | no keyboard, no pointer attached | first boot completes to the desktop by autologon |
| A5 | restart from Windows, then boot again | reaches the desktop; `chkdsk` clean |
| A6 | `usb-storage,removable=on` | record differences (page file) |

### 3.1 Bench A results (U-30, 2026-12-22)
Image: `tools/usb-install/make-image.sh`; runs: `usbimage.py boot`, folders in `$WATARI_DATA/run-u30/`. **[verified: screenshots of each run]** unless marked.

| Case | Result |
|---|---|
| A1 `usb-storage`, no tweak | no 0x7B: the applied image boots from the USB disk through specialize (one restart), OOBE and first logon |
| A4 no keyboard, no pointer | desktop reached by autologon, first-logon script ran (about 24 minutes after power-on on the USB hard disk) |
| A5 restart and boot again; `chkdsk` | **pass** (`A5-uasdata-20261222T035859Z`, 58 min): desktop, restart from Windows, desktop again, clean shutdown; the read-only `chkdsk` finds no problems both times (exit code 0; 8.8 and 4.1 minutes); C: is a fixed disk and holds the page file |
| A3 `usb-uas`, no tweak | `INACCESSIBLE_BOOT_DEVICE (0x7B)`, repeated at every boot, no UAS command in the trace. **Inconclusive about boot-start:** in the control run (same folder as A5) a plain `usb-uas` data disk got no command either in two full Windows sessions, so either Windows does not drive QEMU's `usb-uas` or the trace point does not fire. Whether Windows needs a tweak for a real UAS disk is unknown |
| A3 control | the same unplug/plug with `usb-storage` in place of `usb-uas` boots on: the swap alone, with the same device type, does not cause it |
| A6 `removable=on` | no 0x7B, same screens as A1 up to "Avvio dei servizi"; page file difference not measured |

Bench-only: the xHCI is the PCIe one of the QEMU `virt` machine (ours is ACPI), HVF, stock ArmVirtQemu firmware, no cache model. EDK2 has no UAS driver and QEMU's `usb-uas` has no BOT alternate setting, so A3 boots from `usb-storage` and swaps the device when the firmware halts the xHCI at `ExitBootServices`; a real UAS disk with a BOT alternate setting needs no such step **[hypothesis]**.

What A2 would need (waits for Q5-8; nothing was edited): in the offline `SYSTEM` hive of the applied image, make `uaspstor` boot-start (`ControlSet001\Services\uaspstor`, `Start=0`), and if that is not enough add the `HardwareConfig\...\BootDriverFlags` / `PortableOperatingSystem` candidates of ARCHITECTURE 2.4 one at a time **[hypothesis]**. The xHCI chain and `usbstor` need no tweak on this bench. A BOT-only target (ARCHITECTURE 2.4) avoids the question for G5a and the first G5b.

Guard scenarios on bench B (task U-39): APFS disk, untagged NTFS disk, damaged primary GPT, damaged backup GPT, two disks, no disk. Expected in each: no SSDT, halt line, **empty write log**, backing files byte-identical.

Write-test cases on bench B (U-38, `run-usb-g5.sh all-write`): coherent and noncoherent DMA type (verifier PASS, every WRITE of the SCSI trace inside the region, tiling it once), two runs on one image (different seeds), untagged disk (no write opcode, file unchanged), and a negative that doctors a passing run (flipped byte inside and outside, WRITE outside the region: all judged FAIL). No caches in QEMU: the coherency variants are only exercised, not measured.

## 4. Hardware steps
| Gate | Step | Expected line or result | Abort |
|---|---|---|---|
| G3 | read-only reads by `WatariUsbRoReadDxe` (U-44), see base TEST-STRATEGY G3a-G3c | checksums equal to the Mac's | mismatch, DART `ERROR`, reset |
| G5a-1 | guard only, tagged stick | `USB: disk approved` | any other verdict |
| G5a-2 | `--usbboot --usbwrite` firmware: 1 GiB seeded pattern, first half written back before the write, second half with no cache maintenance (U-38); read back with stale-line detection; per-run seed. A PASS does not prove coherency, only a FAIL is conclusive | `verify-write-test.py check` on a Mac: region equals the pattern, everything outside unchanged | mismatch, DART `ERROR`, reset |
| G5a-3 | repeat twice with power cycles | same | same |
| G5b-1 | boot with `wel2.hold=1` | Windows starts; the panel holds at the first restart | bugcheck: photograph the code |
| G5b-2 | re-push by hand, then with `--repeat` | the disk is found again; desktop | disk not found: replug once, then stop |
| G5b-3 | 30-minute soak with a file copy in Windows (needs the unattended script to run it) | no error, `chkdsk` clean afterwards on the bench | any corruption |

## 5. Reproducibility
ISO identified by SHA-256 and already on the data disk (no download); QEMU 11.1.2 with numbered patches; EDK2 `edk2-stable202608`; fixed pattern seed `0x57415241`; partition GUIDs and sizes in the recipe; manifest with commit, firmware hashes, image hash. Images and logs live on the data disk, never in the repository.
