<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): Windows driver model for the internal keyboard: a KMDF HID source driver on VHF (also the stack decision of watari-spi-kbd)

- Date: 2026-12-14 · Status: **proposed**. The number is assigned at merge. Subsystem design: `docs/design/watari-spi-kbd/`. Plays the role of ADR-0001 for that subsystem.
- Marking: **[verified: source]** / **[hypothesis]**. `MS-VHF` = https://learn.microsoft.com/en-us/windows-hardware/drivers/hid/virtual-hid-framework--vhf- ; `MS-HIDMINI` = https://learn.microsoft.com/en-us/previous-versions/ff540774(v=vs.85) ("Creating KMDF HID Minidrivers").
- **This ADR approves no hardware step.**

## Context
Windows has no inbox driver for the Apple SPI controller or its HID transport [hypothesis, `re/m3b-inherited-state.md:104`]. `docs/PLAN.md:45` planned "a KMDF HID driver". Microsoft documents two ways to feed HID data to Windows from a driver of ours: a HID **transport minidriver** under the HID class driver, or, since Windows 10, a **HID source driver on the Virtual HID Framework (VHF)**, which "eliminates the need to write a transport minidriver"; VHF creates the child devices, `vhf.sys` must be a lower filter of our driver, and our driver calls `VhfReadReportSubmit` for each input report [verified: MS-VHF]. KMDF HID minidrivers are the older model and Microsoft warns that poorly written ones can crash the system [hypothesis: seen only as a search-result excerpt of MS-HIDMINI; read the page before implementing]. The project stack is fixed for everything else (C11 freestanding, EDK2 `edk2-stable202608`, Python 3) [verified: R: `CLAUDE.md`]; the Windows driver toolchain is new.

## Decision (proposed)
1. **`WatariSpiHid.sys` is a KMDF driver that is a VHF HID source driver**, bound to our own ACPI `_HID`, with `vhf` as lower filter in the INF. It creates one VHF child per accepted interface (keyboard first, trackpad later). It owns the hardware directly (memory and interrupt resources of the ACPI node): **no SPB controller driver and no SpiSerialBus resource**.
2. **All logic lives in three portable C11 libraries** (`spihid-core`, `spihid-ctrl`, `spihid-pin`) with callbacks for I/O; the driver is glue. The same libraries serve the EDK2 test driver and, later, ConIn.
3. **The keyboard report descriptor comes from the device** and is forwarded unchanged; the driver does not interpret key reports [hypothesis H-4: the device supplies descriptors; if it does not, a static descriptor from the HID usage tables becomes a table row].
4. Language of the driver: C (WDK C11 mode, warning level 4 as errors), no C++ exceptions or STL; the libraries are also compiled by clang on the host with strict warnings and sanitizers.
5. Signing: test signing for development and for the Setup run (`bcdedit testsigning`); distribution signing is a later problem (R: `docs/PLAN.md:123`).
6. **Stack alternatives for the build environment** (WDK in a VM, cross-build on the Mac, a Windows machine of Ciani's) are decided by Marco (Q-3 in DESIGN-STATUS); nothing is downloaded before the backup rule is satisfied.

## Consequences
- No HID minidriver to maintain, and the HID class/`kbdhid` stack handles the keyboard like any HID keyboard once VHF presents it.
- A dependency on `vhf.sys` being present in the WinPE of Setup [hypothesis: it is, because it is an inbox driver; checked first on the bench, TEST-STRATEGY S11].
- The controller and the transport are not separable at the Windows level (one driver); the separation is inside, as libraries.
- A second consumer of the same hardware (ConIn in EDK2) needs the libraries, not the driver.

## Alternatives
| Option | Why not (now) |
|---|---|
| (a) SPB model: an SPI controller driver (`SpbCx`) plus a HID-over-SPB client | cleanest layering and what Windows expects for SPI peripherals [hypothesis]; needs a second driver, a new ACPI resource shape (`SpiSerialBus`), and the Apple transport is not the Microsoft HID-over-SPI protocol, so the client would be custom anyway; double the Windows-side code before any key is typed |
| (b) KMDF HID transport minidriver | older, more code (descriptor and IOCTL handling that VHF provides), Microsoft's own caution |
| (c) User-mode (UMDF) driver | cannot map MMIO and take interrupts without extra resources and is awkward for WinPE; no benefit |
| (d) Keyboard emulation as a USB device in the layer | violates "only the minimal EL2 layer" [verified: R: `CLAUDE.md`] |
