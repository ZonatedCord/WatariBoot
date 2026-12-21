<!-- SPDX-License-Identifier: MIT -->
# WatariSpiHid.sys (task K-13)

**Builds; not yet run.** First build on 2026-12-21 in the N-6 EWDK build VM (EWDK 28000.3231, VS 18.8.3, WDK 10.0.28000.0): `msbuild exit code 0`,
test-signed package `WatariSpiHid.sys` (52,320 bytes) + INF + catalog; Code Analysis (`/p:RunCodeAnalysis=true`) reports no C6/C26/C28 warning
after one fix (`Acpi.c` C6101) [verified: screens `$WATARI_LOGS/screens/n7-build-ok.png`, `n7-ca5.png`]. The build log still has 24 C4083/C4005
warnings from the user-mode `vcruntime.h`/`stdint.h` that the libraries pull in (header-only, not our code; C4005 is disabled in the project).
Not done: installing it and Driver Verifier on the bench with the fake device (S10-S12, N-8); until then its runtime behaviour is [hypothesis].

## What it is
A KMDF **HID source driver on VHF** for the internal keyboard of the M1 MacBook, bound to our own ACPI `_HID` (`WBHI0001`, a development
placeholder: Q-6), with `vhf` as lower filter [verified: ADR spi-kbd-driver-model; MS-VHF]. It is glue: the protocol, controller and pin
logic is in `drivers/spi-hid` (not edited here), the rest of the logic that is not a Windows call is in `wshdrv_glue.c`.

| File | What | Windows-only |
|---|---|---|
| `wshdrv_glue.h/.c` | _DSD property store, mode gate, error mapping, chip-select timing, reset pulse, discovery runner, poll step, report framing | no (host-tested) |
| `Driver.c` | `DriverEntry`, `EvtDeviceAdd`, `EvtDevicePrepareHardware` / `ReleaseHardware`, `EvtDeviceD0Entry` / `D0Exit`, status mapping | yes |
| `Hw.c` | memory resources (`WdfCmResourceList*`, `MmMapIoSpaceEx`), `wsh_io` over `READ/WRITE_REGISTER_ULONG`, pin maps, bring-up | yes |
| `Acpi.c` | `_DSD` read with `IOCTL_ACPI_EVAL_METHOD_EX`, bounded walk of the package | yes |
| `Vhf.c` | `VhfCreate` / `VhfStart` / `VhfDelete`, `VhfReadReportSubmit`, WDF timer + work item | yes |
| `WatariSpiHid.inf`, `WatariSpiHid.vcxproj`, `build.cmd`, `stage.sh` | package, project (ARM64 Release, `WindowsKernelModeDriver10.0`, KMDF, TestSign), VM build script, source-CD packer | |

## Flow
1. `PrepareHardware`: read the `_DSD`; **mode gate**: any mode other than `poll` fails with `STATUS_NOT_SUPPORTED` (named in the log) before
   anything is mapped; incomplete properties or an unknown register-map name fail with `STATUS_DEVICE_CONFIGURATION_ERROR`; then map the three
   memory windows (spi3, pinctrl_ap, pinctrl_nub), build the pin maps and `wsh_io` structs. No register is touched.
2. `D0Entry`: `wsh_ctrl_init` (chip select released, PIO mode, FIFOs reset), enable-pin pulse from the profile's power table, discovery
   (`wsh_disc_step` driven by `wshdrv_discover`), pick the keyboard interface, `wsh_hid_desc_check` on its descriptor, `VhfCreate` + `VhfStart`,
   start the poll timer. Every failure names its step (`SPIKBD: discovery: timeout at <row>`), maps the library error to an NTSTATUS and fails D0 entry:
   no retry loop (Device Manager shows a problem code).
3. Poll (mode `poll`): WDF periodic timer, 8 ms, at DISPATCH only enqueues a passive work item. The work item takes the bus wait lock,
   reads the ready pin, and only if it is asserted clocks one packet in, feeds `wsh_input_feed`, checks the report against the descriptor
   (`wshdrv_frame_report` -> `wsh_hid_frame_for_vhf`) and submits it with `VhfReadReportSubmit`. Up to 4 packets per tick.
4. `D0Exit`: flag cleared, timer stopped and work item flushed, an all-zero keyboard report is submitted (no stuck key), `VhfDelete`, chip select off.

## Safety
- The driver never touches PMGR, DART or DMA; it has no code for them. Registers are written only through `wsh_io` by the libraries: the SPI
  controller and the two pin registers, only in `poll`, only inside the mapped windows (`IoRd32`/`IoWr32` refuse other offsets).
- **The v1 register and pin tables are `usable = false`** (every row is a hypothesis until G1b/G2). The libraries therefore refuse every write
  with `WSH_E_REGMAP`: on the current tree the driver loads, fails `D0Entry` with `STATUS_DEVICE_CONFIGURATION_ERROR`
  (`SPIKBD: ctrl-init: regmap`) and writes nothing. That is the intended gate; it opens only with a library commit that cites a measurement.
- The mode is read from the ACPI `_DSD`. `irq` is G5 and refused (`STATUS_NOT_SUPPORTED`, `SPIKBD: refused: mode-irq`); `probe` is the read-only
  mode of the layer and is refused too (this driver writes); a missing, unknown or misspelled mode is refused (fail closed).

## `_DSD` properties the driver reads
`wsh,mode` (string, required), `wsh,regmap` (string, required, `v1`), `wsh,enable-pin`, `wsh,ready-pin`, `wsh,ref-clk-hz` (integers, required),
`wsh,layout`, `wsh,bus-hz` (default 8 MHz), `wsh,enable-res`, `wsh,ready-res` (optional; index of the memory resource that holds each pin, default 1 and 2,
so a swap of the controllers (H-5) needs no rebuild). **`wsh,mode`, `wsh,ref-clk-hz`, `wsh,bus-hz`, `wsh,enable-res` and `wsh,ready-res` are
not yet in the SSDT template of DESIGN-IN-THE-SMALL 2.7**: the SSDT generator task must add them (the FDT node already has the mode and, by the layer, the pins).
The reference clock has no source yet [hypothesis H-2].

## Build in the VM (not yet run)
1. On the Mac: `drivers/windows/WatariSpiHid/stage.sh` (packs the driver, the libraries it builds from and `build.cmd` into `$WATARI_DATA/ewdk/watari-src.iso`).
2. Start the build VM as in `BUILD-ENV.md` (EWDK ISO + this source ISO), log in, `LaunchBuildEnv.cmd` as administrator, then `<source drive>:\build.cmd`.
3. `build.cmd` copies the tree to `C:\watari\spihid-src`, runs `msbuild WatariSpiHid.vcxproj /p:Configuration=Release /p:Platform=ARM64`, writes
   `C:\watari\build-spihid-log.txt`; the last line is `BUILD-RESULT: OK` or `BUILD-RESULT: FAIL`.

Expected first-build fixes (listed so the reviewer looks there first, see the report of N-7): include of `hidport.h` / `vhf.h`, the `UseHighResolutionTimer`
field, `ACPI_METHOD_*` macros, `_ARM64_BARRIER_SY`, MSVC warnings in the portable files (set to non-fatal for them), the `vhfkm.lib` path.

## Tests
- Host (clang, ASan/UBSan, virtual time): `make -C drivers/windows/WatariSpiHid test` builds `wshdrv_glue.c` with the libraries and runs `tests/test_glue.c`:
  mode gate (every mode, missing property, bad values), error mapping, reset pulse with the minimum margin, chip-select setup/inactive timing and release on
  error, discovery against a silent device (named step, nothing clocked), poll step (idle line, keyboard packet, bad CRC, bus error, other device), report framing.
  `make -C drivers/spi-hid test` stays green (the libraries are unchanged).
- Planned on the bench VM, after the first successful build and the owner's consent for tools (backup rule): **Code Analysis** (`/analyze` through the WDK
  `RunCodeAnalysis` property, driver rule set) on all four Windows files; **Driver Verifier** (standard settings plus pool tracking, IRQL checking, I/O verification,
  DMA checking off: the driver has no DMA) on `WatariSpiHid.sys` during the bench scenarios S10-S12 of TEST-STRATEGY; a **PnP stop/start cycle** (disable/enable the device) and
  a **sleep-free unload** (`D0Exit` after typing: no bus access afterwards, `VhfDelete` returns); **Static Driver Verifier** if it is available in the EWDK.
  A Plug-and-Play query of the device must show the `vhf` lower filter and one HID keyboard child.

## Design points not covered yet (deliberate)
`GetFeature` / `SetFeature` / `WriteReport` are refused with `STATUS_NOT_SUPPORTED` (design 2.6 forwards the feature reports later; the keyboard LEDs are not driven).
One keyboard child only; the trackpad is a second child later (ARCHITECTURE 7). No interrupt mode. No power management beyond re-initialising at every D0 entry.
