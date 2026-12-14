<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Only a marked disk with no Apple partitions is ever written

- Date: 2026-12-14 · Status: **proposed**. Number assigned at merge. Design: `docs/design/watari-usb/G5-ARCHITECTURE.md` 2.8 and 4.

## Context
G5 is the first gate where Windows writes to a disk. The likely accidents are a wrong disk on a Mac when the image is written, and a data disk (Time Machine, bench data) plugged into the M1, where Windows may offer to initialise a file system it cannot read. The internal NVMe is already unreachable: not mapped by stage 2, no driver, no ACPI node.

## Decision (proposed)
1. The target carries a marker file that names its GPT disk GUID.
2. The host writer and the firmware both refuse any disk with an Apple partition type, marker or not.
3. In the `--usbboot` flavour a refused or unmarked disk means: no SSDT (Windows gets no USB), no boot, a panel line, halt. No override option exists.
4. Exactly one USB disk is attached during G5 runs.

## Consequences
- A disk that holds both macOS data and a Windows partition (the 128 GB partition on Arthur of issue #103) is **refused**. Using Arthur needs a new decision that weakens this rule; the recommendation is a dedicated disk.
- The guard stops mistakes, not an attacker.
- A device plugged in after boot is not checked; hot-plug is unsupported and forbidden by the gate rules.

## Alternatives
- **Procedure only:** one wrong cable costs the backups.
- **Refuse by size or serial list:** depends on someone keeping the list right.
- **Guard inside the layer:** puts a USB stack at EL2; rejected by the architecture rule.
