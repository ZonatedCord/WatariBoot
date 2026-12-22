<!-- SPDX-License-Identifier: MIT -->
# PRD G5: Windows ARM64 installed on a USB disk on the M1 (watari-usb)

- Project: Watari Boot, subsystem `watari-usb`, gate G5 · Date: 2026-12-14 · Version: 0.2 · Status: draft, reviewed once on 2026-12-14 (failed on data-loss holes; fixes applied, **not re-reviewed**), approves nothing
- Linked documents: [G5-ARCHITECTURE](G5-ARCHITECTURE.md) · [G5-RISKS](G5-RISKS.md) · [G5-TEST-STRATEGY](G5-TEST-STRATEGY.md) · [G5-TASKS](G5-TASKS.md) · base design: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- ADR drafts: [usb-install-method](../../adr/draft-usb-install-method.md) · [usb-boot-firmware](../../adr/draft-usb-boot-firmware.md) · [usb-disk-guard](../../adr/draft-usb-disk-guard.md) · existing [usb-dma-route](../../adr/draft-usb-dma-route.md), [usb-acpi-xhci-node](../../adr/draft-usb-acpi-xhci-node.md)
- Marking: **[verified: source]** or **[hypothesis]**. `R:` = a file of this repository (branch `ralph/kbd-night`, commit ad367ea). Sources marked "third party" are community reports, never Microsoft statements, and count as [hypothesis].

## 1. Problem

The base design stops at G4: Windows sees a stick, with no write by Windows intended. Writing to a USB disk ("the install target") was outside it [verified: R: `PRD.md` section 8, row G5]. G5 answers: what is needed so that Windows ARM64 is **installed on** a USB disk attached to the 13" M1 MacBook Pro, **boots from it** on top of Watari EL2, and **keeps booting from it** after a restart, without ever touching the internal SSD.

Five facts shape the answer.

1. **The firmware must read the disk, not only Windows.** Microsoft requires Block I/O and Device Path support in the firmware for the storage that holds the EFI system partition and the Windows partition [verified: Microsoft Learn, "UEFI requirements for Windows on SoC platforms", row "Local storage boot", https://learn.microsoft.com/en-us/windows-hardware/drivers/bringup/uefi-requirements-that-apply-to-all-windows-platforms]. So the boot firmware needs an EDK2 USB stack. The base design keeps that stack in test builds only (FR-7).
2. **One free port.** j293 has two Type-C ports [verified: R: `re/usb-route.md` 1.1]; one carries the m1n1 proxy cable of the tethered boot [hypothesis: it stays occupied for the whole session]. No hub is supported in the first runs [verified: R: `TEST-STRATEGY.md` 9]. So exactly one USB disk is attached, and no USB keyboard or second stick.
3. **No input device at first boot.** The internal keyboard is a separate, unfinished subsystem [verified: R: `docs/design/watari-spi-kbd/`], and Marco uses no USB keyboard (project memory). The first boot must be fully unattended.
4. **Every restart is a new tethered boot.** `SYSTEM_RESET` fires the SoC watchdog [verified: R: `el2/boot/plat_m1.c` `m1_system_reset`], DRAM is not retained [verified: R: project memory `m1-dram-not-retained`], and variables are RAM-backed [verified: R: `WatariM1Pkg.dsc` `PcdEmuVariableNvModeEnable`]. The host must send layer and firmware again each time.
5. **Windows Setup refuses USB targets** [hypothesis: third-party reports, for example https://www.thewindowsclub.com/fix-cant-install-windows-usb-flash-drive-setup-upgrading-windows-8-1; no Microsoft page found]. Windows To Go, the supported USB install, was removed in Windows 10 2004 [hypothesis: third-party summary of Microsoft policy docs]. A USB install is therefore an unsupported configuration that works by applying an image.

## 2. Goals and non-goals

Goals
- G5-G1. Windows ARM64 boots from the USB disk to the lock screen (or desktop by autologon), with no input device.
- G5-G2. A Windows restart, followed by a host re-push, boots the same installation again.
- G5-G3. Data written by Windows is correct on the medium, proven by a check that does not go through the M1's caches.
- G5-G4. No disk other than the chosen target can be written: not the internal SSD, not a disk with macOS data.
- G5-G5. Everything that can be proven without hardware is proven on the bench first.

Non-goals
- Internal NVMe (ANS), ever, in this gate.
- Running the Windows Setup GUI against a USB disk on the M1 (see ADR install-method).
- Standalone boot without a host Mac (needs a persistent change to the boot chain: separate gate).
- USB 3, hot-plug, hubs, sleep, hibernation, Secure Boot, activation, networking.
- The dedicated DART driver (separate subsystem, `docs/design/watari-dart/BRIEF.md`).
- Daily use of the installation (gate G5d is listed, not designed).

## 3. Users and actors

| Actor | Role |
|---|---|
| Marco | approves each gate; performs every operation that writes a physical disk on a Mac |
| Ciani | second person on hardware days; host Mac |
| Windows ARM64 (inbox drivers) | writes the target disk |
| EDK2 boot firmware (USB flavour) | reads the disk and starts `bootmgfw.efi` |
| Bench (QEMU) | proves the image recipe and our code; never proves hardware behaviour |

## 4. User stories
- US5-1. As Marco, I want to build the Windows disk image on the bench and check it boots from USB there, so that the hardware day tests only the M1.
- US5-2. As Marco, I want the firmware to refuse a disk that carries macOS data, so that a cabling mistake costs nothing.
- US5-3. As Ciani, I want the host to re-send the same payload after each Windows restart, so that first boot completes without retyping commands.
- US5-4. As a maintainer, I want the later DART driver to replace bypass without rebuilding the installed disk, if that proves possible.

## 5. Functional requirements

| ID | Requirement | Module (G5-ARCHITECTURE section 3) |
|---|---|---|
| G5-FR-1 | A script builds the target disk **image** in the bench VM: GPT, ESP, MSR, NTFS Windows partition, tag partition; `Dism /Apply-Image`; `bcdboot W:\Windows /s S: /f UEFI`; offline settings of G5-ARCHITECTURE 2.6; answer file that completes first boot without input | `usb-image` |
| G5-FR-2 | A host tool writes an image only to a blank or tagged disk that passes every refusal rule; no override; dry run by default; run by Marco only | `usb-write` |
| G5-FR-3 | A firmware flavour `--usbboot` contains `WatariDartDxe`, `WatariDwc3HostDxe`, `NonDiscoverablePciDeviceDxe`, `XhciDxe`, `UsbBusDxe`, `WatariUsbMassStorageDxe`, `WatariUsbDiskGuardDxe`, `WatariUsbSsdtDxe`; the default production build stays unchanged; no flavour carries the stock `UsbMassStorageDxe`; the loader refuses `--gate G5` for any other payload. Note: `WatariDwc3HostDxe` is not a module of this flavour, because `WatariUsbDmaBringupLib` compiles its core (`WatariDwc3HostCore`) | build flavour, `watari-load.py` |
| G5-FR-4 | The firmware classifies every USB disk from raw reads **before** Block I/O exists for it, allows no write before the final decision, and approves only when exactly one USB disk is present, tagged, with allowed partition types only | `WatariUsbMassStorageDxe`, `WatariUsbDiskGuardDxe` |
| G5-FR-5 | In **every** firmware flavour the xHCI SSDT is installed only when host init succeeded **and** the guard approved | `WatariUsbSsdtDxe` |
| G5-FR-6 | The boot manager chooses deterministically: the RAM disk when one is passed, otherwise the approved USB disk; never a fallback from one to the other | `WatariM1BootManagerLib` |
| G5-FR-7 | DART bypass is set on the enabled streams of both DARTs before EDK2 starts the xHCI and stays set for Windows | `WatariDartDxe` (designed; code is task U-1 of the night list) |
| G5-FR-8 | `wel2.usb=dma` is accepted only with a gate token; G5 has its own token and loader flag `--gate G5` | `usb-windows`, `watari-load.py` |
| G5-FR-9 | The loader can wait for the proxy to return and re-send the same payload, a bounded number of times | `watari-load.py` |
| G5-FR-10 | A write test (no Windows) writes a seeded pattern to the scratch partition of the tagged target and is verified on a Mac | `WatariUsbWriteTest` (test build only) |

## 6. Non-functional requirements

| ID | Requirement | Where |
|---|---|---|
| G5-NFR-1 Maintainability | One responsibility per module; pure decision cores (classifier, image plan, refusal rules) host-tested; errors as `EFI_STATUS` plus a panel line | ARCHITECTURE 3, 4 |
| G5-NFR-2 Reproducibility | The image recipe takes its ISO by SHA-256, a fixed partition table with fixed GUIDs, a fixed answer file; a manifest records every input. Windows first boot itself is not bit-reproducible; the checks are behavioural | TEST-STRATEGY 5 |
| G5-NFR-3 Modularity | The guard, the image builder and the write tool know nothing of each other beyond the tag partition format; the DART route stays behind `watari,route` | ARCHITECTURE 3, 5 |
| G5-NFR-4 Extensibility | A second target type, a new disk-refusal rule, UAS or a new DART route is a new table row or module (ARCHITECTURE 6) | ARCHITECTURE 6 |
| G5-NFR-5 Safety | Internal disk structurally unreachable; unsuitable disks refused twice (host tool, firmware); one gate per step | ARCHITECTURE 2.8, 4, section 8 |
| G5-NFR-6 Licence | No Microsoft binaries in the repo, none analysed (F-01); images are built and kept on the data disk, with one temporary copy on the writing Mac; EDK2 modules BSD-2-Clause-Patent | ADRs |

## 7. Success metrics
1. Bench: the built image boots from `usb-storage` (and from `usb-uas`) to the desktop, three runs in a row, after a restart.
2. Hardware G5a: a 1 GiB seeded pattern written on the M1 reads back on a Mac with equal SHA-256, three runs, one of them with dirty cache lines on the source buffer.
3. Hardware G5b: lock screen or desktop from the USB disk; after one Windows restart and a re-push, the same again; `chkdsk` on a Mac-attached copy or in the bench VM reports no errors.
4. Zero writes to any disk other than the target (there is only one attached, and the guard logs what it approved).

## 8. Gates, abort rules, out of scope

G5 is split. Each sub-gate needs the previous one, Marco's written yes, a Time Machine backup and Marco present.

| Gate | Entry conditions | What it does | Abort at once if | Then |
|---|---|---|---|---|
| G5a write proof | G3 PASS (read-only) | EDK2 test driver writes and reads the scratch partition of the tagged stick, no Windows; this is the first write to a disk and the first measurement of the write-direction coherency | DART `ERROR` set; checksum differs; SoC reset; guard says anything but approved | stop; record; no retry the same day; no G5b |
| G5b boot | G4 PASS, G5a PASS, bench image boots from USB (U-30), SSDT values Q-3/Q-4 decided | Windows from the prepared disk, unattended, up to 2 restarts | bugcheck (0x7B or other); `LAYER CRC BAD`; DART `ERROR`; no progress on the panel or disk LED for 15 minutes; SoC reset | hold the power button; take the disk to the bench, inspect on a copy; change one thing per attempt |
| G5c apply on the M1 (optional) | G5b PASS | WinPE from the RAM disk applies the image onto the tagged, pre-partitioned disk | any mismatch between the disk the script selected and the tag; any G5b abort condition | as above |
| G5d persistent use | G5b PASS, soak 30 min, Marco's decision to extend bypass beyond "the first install" | ordinary use | any unexplained corruption | back to G5a |

G3 cannot measure the write direction, because it writes nothing. If G4 runs before G5a, Windows may write to its (disposable) stick with that direction unmeasured; running G5a first avoids it (question Q5-10).

Standing rules, at every gate: only one USB disk attached to the M1; it is attached before boot and not unplugged while the machine runs (sole exception: the unplug and replug of G5b step 3 after the held restart, before the re-push, with Marco's go); no disk with a Time Machine or APFS volume on the M1; no PMGR, I2C or PHY write; no command that erases a disk appears as a runnable block in a document.

"Arthur Fonzarelli" on the M1: the plan recorded on issue #103 (agreed with Marco on 2026-12-11) makes a 128 GB partition of Arthur the install target and lifts the 2026-11-24 "never Arthur on the M1" rule **only** under these conditions: Time Machine also to the NAS (quota) and a plain copy of `WatariBoot-data` on the NAS, both done and checked; then Marco shrinks the APFS container with Disk Utility leaving 128 GB free, never the whole disk; only then is Arthur connected [verified: `gh issue view 103 --comments`, 2026-12-14; also R: `docs/design/install-target/OPTIONS.md` section 1]. That plan conflicts with the standing rule above and with the guard of this design. The policy on Apple partitions is therefore **pending Q5-2**; until Marco answers, the stricter rule applies and Arthur is not used.

Bypass scope: Marco accepted bypass as provisional "for the gate days G3 and the first install" [verified: R: `docs/adr/draft-usb-dma-route.md` item 7]. That G5a, G5b and G5c fall inside that wording is **an inference of this design** [hypothesis], to be confirmed with Q5-7; **G5d certainly does not** and needs a new decision.

## 9. Risks
Summary in one line each; full table in [G5-RISKS](G5-RISKS.md): wrong disk overwritten on a Mac; bypass cannot carry the address; wrong coherency corrupts the written data; Windows does not boot from USB (0x7B); the disk vanishes mid-write (power, cable, suspend); first boot needs input; the restart path fails.

## 10. ADR references
`draft-usb-install-method.md`, `draft-usb-boot-firmware.md`, `draft-usb-disk-guard.md`, plus the four existing USB drafts.
