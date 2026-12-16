<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Install Windows on the USB disk by applying an image off target

- Date: 2026-12-14 · Status: **proposed**. Number assigned at merge. Design: `docs/design/watari-usb/G5-*.md`.
- Approves no hardware step and no disk operation.

## Context
The goal is Windows ARM64 installed on a USB disk used by the M1. Windows Setup is reported to refuse USB targets [hypothesis: third-party reports]. On the M1 there is one free port, no input device and a tethered boot with a volatile RAM disk; `install.wim` (7.5 GB) does not fit the RAM-disk image [verified: `docs/design/watari-winram/DESIGN.md` line 36]. The documented OEM deployment applies `install.wim` with DISM and writes boot files with `bcdboot` [verified: Microsoft Learn, "Capture and apply Windows using a single WIM file"; "BCDBoot command-line options"].

## Decision (proposed)
1. The disk image is built on the bench, in a WinPE VM, by a scripted recipe (partition, apply, `bcdboot`, offline USB boot settings, unattended answer file, tag partition).
2. The image is proven to boot from emulated USB before it goes near hardware.
3. Marco copies the image to that Mac's internal storage, ejects Arthur and writes it to the physical disk with a tool that refuses unsafe targets. The M1 only boots it.
4. Applying on the M1 itself (G5c) is optional and later. Running the Setup GUI against a USB disk is not pursued.

## Consequences
- The first M1 run tests only "boot and run from USB", not "install".
- "Installed on the M1" is true only in the sense that first boot (specialize) happens there.
- The result is an unsupported Windows configuration (USB boot); updates may break it [hypothesis].
- Marco's plan on issue #103 (connect Arthur to the M1 "for the install") changes in order: the image is written first. Marco must agree.

## Alternatives
- **Setup GUI on the M1:** refuses USB [hypothesis], needs input, needs a second source disk and port.
- **DISM from WinPE on the M1 as the first route:** more untested things at once (RAM disk plus USB DMA plus long writes), and the source must sit on the target.
- **Move the bench VM disk image as is:** carries virtio hardware state and is not generalized; rejected.
