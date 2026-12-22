<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Getting the keyboard driver into Windows Setup: an answer-file driver path on our own image first, DISM into `boot.wim` as the fallback

- Date: 2026-12-14 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-spi-kbd/`.
- Marking: **[verified: source]** / **[hypothesis]**. `MS-DISM` = https://learn.microsoft.com/en-us/windows-hardware/manufacture/desktop/add-and-remove-drivers-to-an-offline-windows-image .
- **This ADR approves no hardware step and no download.**

## Context
The goal is a keyboard **during Setup**. Setup runs in WinPE from `boot.wim`; our RAM-disk image carries `boot.wim` unchanged plus the files of the winram design, and the BCD is Microsoft's file taken unchanged [verified: R: `docs/design/watari-winram/DESIGN.md` 1.2-1.3]. Microsoft documents two ways to add a driver to a WinPE environment: offline servicing of the image with `DISM /Add-Driver` (a driver package added to a mounted WIM is added to the driver store and bound by PnP at boot; `/ForceUnsigned` exists for unsigned packages, with a note about x64 [verified: MS-DISM]), and, for drivers WinPE needs to see disks or the network, the **`windowsPE` configuration pass of an answer file** [verified: MS-DISM, the note citing "Add Device Driver packages to Windows During Windows Setup"]. Our test VM already uses an `autounattend.xml` found on the media, and its `FirstLogonCommands` set `testsigning` for the installed system [verified: R: `tools/autounattend/README.md`]. DISM is a Windows tool: it does not run on the Mac.

## Decision (proposed)
1. **Primary route:** the driver package (INF, SYS, CAT, test-signed) goes in a folder on **our own RAM-disk image**, next to the files already there, and an answer-file fragment in the `windowsPE` pass names that folder as a driver path. `boot.wim` is not modified. The image is built by `tools/m3a/build-winram-image.sh` and extended by `tools/spi-kbd/make-setup-media.sh`.
2. **Test signing in WinPE:** the BCD of the image needs `testsigning on` for the WinPE loader entry; it is edited with `bcdedit` inside the bench Windows VM on a copy kept on the data disk and never committed (the fallback the winram design already names) [hypothesis: WinPE honours testsigning from its BCD; checked on the bench, TEST-STRATEGY S11].
3. **The drive letter of the image** is not known in advance; whether the answer-file path accepts a relative path or needs a letter is [hypothesis], checked on the bench; if it needs a letter, the fragment is generated with the letter the bench shows for the RAM disk, and the same check is repeated at G4.
4. **Fallback:** `DISM /Add-Driver` into `boot.wim` (both indexes: WinPE and Setup) on a **copy**, run in the bench Windows VM; the modified WIM lives on the data disk only (ADR-0005: no Microsoft binary in the repo). The 4 GB FAT32 limit is not an issue for `boot.wim` (about 642 MB) [verified: R: winram DESIGN 1.2].
5. **Installed system:** the same package is added for the installed OS by an answer-file pass of the normal Setup flow (`$WinPEDriver$`-style or `offlineServicing`) [hypothesis: exact mechanism to verify on the bench]; the existing `testsigning` first-logon command stays.
6. No Microsoft binary or code is read or analysed to find out what WinPE contains: only presence of the inbox HID stack is observed by the bench run's behaviour and by public documentation.

## Consequences
- The route does not touch Microsoft's image, matching the project's rules, and is reproducible by a script on any Mac that has the data disk.
- A new check at the bench (S11) decides whether the primary route works before any hardware day; the fallback needs the bench VM and a persistent copy of `boot.wim`.
- The Setup flow depends on an answer file being found on the media: the winram image already has an `autounattend` precedent only in the VM, not on the real M1 image; one more thing to verify at G4 [hypothesis].

## Alternatives
| Option | Why not first |
|---|---|
| `drvload` typed at a WinPE command prompt | needs a keyboard (circular); usable with a USB keyboard as a test tool only |
| `DISM` into `boot.wim` as the primary route | modifies a Microsoft file, needs a Windows host for every rebuild; kept as the fallback |
| A second small USB stick with the driver | needs the USB route (G2-G4 of watari-usb) and defeats the goal |
| Build the driver into the layer or the firmware | impossible: the driver must be loaded by Windows |
