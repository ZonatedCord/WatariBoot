<!-- SPDX-License-Identifier: MIT -->
# WatariSpiHid.sys (task K-13)

**Works in Windows Setup on the real M1 (2027-01-01):** typed keys arrive and the trackpad moves the arrow, on eight cores, in a short
test (`docs/sessions/2027-01-01-marco-01.md`). Polled, no interrupt yet. The fault handling of F-62 and F-63 is proven on the QEMU bench only.

Built and test-signed in Windows PE on 2026-12-28 (`build-pe.cmd`, EWDK 28000, KMDF 1.33,
`WatariSpiHid.sys` 58,784 bytes). Rehearsed in QEMU virt: `drvload` succeeds with testsigning on, and a stand-in device without
resources ends in Code 10 (0xC0000182) [verified: run of 2026-12-28; `tools/spi-kbd/README.md`]. Code Analysis last ran on the
2026-12-21 source; Driver Verifier never. Its behaviour against the real keyboard is measured only as far as the run of 2027-01-01.

**Not proven on the M1:** the error paths of `wshdrv_glue.c` (repeated discovery, backoff after faults), long use, sleep and restart.
The normal path (reset, discovery, polling, key releases) ran there on 2027-01-01. Before that, G2 ran the libraries of `drivers/spi-hid` under the EDK2 probe driver, which has its own
loop and timing.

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
   (`wsh_disc_step` driven by `wshdrv_discover`), pick the keyboard interface, `wsh_hid_desc_check` on its descriptor, keep only its first top-level collection, `VhfCreate` + `VhfStart`,
   start the poll timer. Every failure names its step (`SPIKBD: discovery: timeout at <row>`), maps the library error to an NTSTATUS and fails D0 entry:
   no retry loop (Device Manager shows a problem code).
   A discovery request whose reply is damaged or late is sent again, up to 2 times, without cycling the power: 250 ms per
   copy, and the last copy of a request whose answer is used waits the full 1 s. A boot packet with a bad checksum, or none
   within 1 s, does not stop discovery either: the first request is sent and its answer decides (a later boot packet is
   dropped). Longest D0 entry, computed from the waits: about 2.5 s for a dead device, about 8 s in the worst partial case
   (7 s before). [hypothesis: the real device answers a request after a lost boot packet; the bench model does]
   [verified: host tests; not yet run in Windows]
3. Poll (mode `poll`): WDF periodic timer, 8 ms, at DISPATCH only enqueues a passive work item. The work item takes the bus wait lock
   and runs one tick of the glue (`wshdrv_poll_tick`): while the ready pin is asserted, up to 8 packets are clocked in, fed to
   `wsh_input_feed`, checked against the descriptor (`wshdrv_frame_report`) and submitted with `VhfReadReportSubmit`.
   The burst is 8 packets (4 bad ones) so that trackpad reports do not queue a key report behind them.
   - **Lost reports.** After a bus or packet error, a dropped report or a refused submit, an all-keys-released report is sent at once
     (retried every tick until VHF takes it); no key report passes before it; the next one read resynchronises, since a keyboard
     report carries the whole key state.
   - **Failing bus.** A transfer is bounded to 20 ms. After 3 errors in a row ticks are skipped (1, 2, 4 .. 32, about 256 ms).
     The driver never gives up and never marks the device failed: it keeps retrying at that pause, and the first good packet
     (or 4 polled ticks with an idle line and no error) restores full speed. Owed releases go out before any new report. The log
     has the 1st, 2nd, 4th .. error in a row and one line on recovery. The ready wait of discovery sleeps after 2 ms instead
     of spinning. [hypothesis: the controller itself recovers without a new bring-up; on the bench only the ready line was stuck]
4. `D0Exit`: flag cleared, timer stopped and work item flushed, all keys released (same report as above), `VhfDelete`, chip select off.

## Trackpad as a mouse (task K-21, stage 2a)
If interface 2 gave a descriptor whose first collection is Generic Desktop / Mouse, a second VHF child is created with that
collection and the trackpad's input reports are forwarded unchanged. Nothing new is sent to the hardware.
Before multitouch is enabled the trackpad reports as a relative mouse, and VHF accepts two children of one device [verified: M1,
2027-01-01: Windows starts one `Keyboard` and one `Mouse` device and the arrow moves]. The pointer is optional: no interface, another kind of
descriptor, a failed `VhfCreate`/`VhfStart`, a refused submit or a report that does not fit the descriptor cost only the
pointer (one log line), never the keyboard or D0 entry. A bus or packet error releases both children.

## Safety
- The driver never touches PMGR, DART or DMA; it has no code for them. Registers are written only through `wsh_io` by the libraries: the SPI
  controller and the two pin registers, only in `poll`, only inside the mapped windows (`IoRd32`/`IoWr32` refuse other offsets).
- **Guards before the first write:** only the measured pins are accepted (enable 195 on resource 1, ready 13 on resource 2,
  `WSHDRV_E_PINS`); the function select of SPI3 pins 46 to 49 is read and must be 1. The v1 register table and the level rows of
  the pin table are `usable`; the interrupt rows are not (`irq_usable = false`, `WSH_E_REGMAP`).
- The mode is read from the ACPI `_DSD`. `irq` is G5 and refused (`STATUS_NOT_SUPPORTED`, `SPIKBD: refused: mode-irq`); `probe` is the read-only
  mode of the layer and is refused too (this driver writes); a missing, unknown or misspelled mode is refused (fail closed).

## `_DSD` properties the driver reads
`wsh,mode` (string, required), `wsh,regmap` (string, required, `v1`), `wsh,enable-pin`, `wsh,ready-pin`, `wsh,ref-clk-hz` (integers, required),
`wsh,layout`, `wsh,bus-hz` (default 8 MHz), `wsh,enable-res`, `wsh,ready-res` (index of the memory resource that holds each pin; default 1 and 2,
and no other value is accepted). The SSDT builder (`WatariSpiKbdSsdtCore.c`) emits all of them; `test_contract` feeds its bytes to the driver.

## Values the driver relies on
G2 = the run on the j293 of 2026-12-27 (`docs/sessions/2026-12-27-marco-01.md`), same library code as this driver.

| Value | Evidence | Confirmed on the M1 |
|---|---|---|
| SPI3 0x23510c000, length 0x4000 | device tree of the machine, macOS registry | yes (G2) |
| pinctrl_ap 0x23c100000, pinctrl_nub 0x23d1f0000 | layer table | yes in effect (G2); length 0x4000 [hypothesis] |
| v1 register offsets, control, config, shift and pin-config bits | transcribed from the Linux SPI driver | yes, G2 ran them |
| FIFO error bits, transfer-done bits | same | [hypothesis]: only counted, never provoked |
| Reference clock 120 MHz | macOS registry, clock id 379 | G2 worked with it; not measured |
| Bus 8 MHz (divider 15) | ADT `ipd` 125 ns [meaning is hypothesis] | rate on the wire [hypothesis], 16 MHz if OpenBSD reads the divider right; settle: time one 256-byte transfer |
| Enable: pin 195, pinctrl_ap, active high, pulse 5/5/50 ms | ADT, G1b | yes (G2 wrote it, the keyboard answered) |
| Ready: pin 13, pinctrl_nub, active low | ADT, G1b | yes (G2; nub window read only) |
| SPI3 pins 46 to 49, function 1, set by the boot chain | words read on the machine | yes (D8) |
| Pin register = 4 x pin, output and input bit 0 | Linux pinctrl | yes (G2) |
| Chip select 65/65/250 us, 200 us status delay, 256-byte packet, CRC-16/ARC | Linux HID SPI driver | yes in effect (G2) |
| Interrupt group, AIC 330 | ADT, outside reports | [hypothesis]; settle at G5: unmask level-low on pin 13, watch AIC 330 |

**Power.** The SPI3 power domains are active at hand-over (the loader checks) and neither the layer, EDK2 nor Windows PE has a
PMGR driver that would turn them off [hypothesis for Windows PE: nothing was run there on the M1]. The keyboard enable pin is low
at hand-over and the driver does the reset pulse itself.

**Fixes of `re/m1-spikbd-compare.md`.** Rows 2, 3, 5 and 6 are in the shared library, so in this driver. Row 1: the driver reads
the SPI3 pin functions before its first write and never writes one. Row 4 (raw fallback) is in the EDK2 probe only.

## Build in Windows PE
The way used now: no login, no msbuild. See `tools/spi-kbd/README.md` ("Driver package and testsigning BCD").

## Build in the VM (msbuild)
1. On the Mac: `drivers/windows/WatariSpiHid/stage.sh` (packs the driver, the libraries it builds from and `build.cmd` into `$WATARI_DATA/ewdk/watari-src.iso`).
2. Start the build VM as in `BUILD-ENV.md` (EWDK ISO + this source ISO), log in, `LaunchBuildEnv.cmd` as administrator, then `<source drive>:\build.cmd`.
3. `build.cmd` copies the tree to `C:\watari\spihid-src`, runs `msbuild WatariSpiHid.vcxproj /p:Configuration=Release /p:Platform=ARM64`, writes
   `C:\watari\build-spihid-log.txt`; the last line is `BUILD-RESULT: OK` or `BUILD-RESULT: FAIL`.

## Tests
- Host (clang, ASan/UBSan, virtual time): `make -C drivers/windows/WatariSpiHid test` builds `wshdrv_glue.c` with the libraries and runs `tests/test_glue.c`:
  mode gate (every mode, missing property, bad values), error mapping, reset pulse with the minimum margin, chip-select setup/inactive timing and release on
  error, discovery against a silent device (named step, nothing clocked), poll step (idle line, keyboard packet, bad CRC, bus error, other device), poll tick
  (lost key-up, lost key-down, refused submit, repeated errors, a long failure and recovery), report framing.
  `make -C drivers/spi-hid test` stays green (the libraries are unchanged).
- **Code Analysis** (`/analyze` through the WDK `RunCodeAnalysis` property, driver rule set) ran on 2026-12-21 (result at the top).
- Planned on the bench VM: **Driver Verifier** (standard settings plus pool tracking, IRQL checking, I/O verification,
  DMA checking off: the driver has no DMA) on `WatariSpiHid.sys` during the bench scenarios S10-S12 of TEST-STRATEGY; a **PnP stop/start cycle** (disable/enable the device) and
  a **sleep-free unload** (`D0Exit` after typing: no bus access afterwards, `VhfDelete` returns); **Static Driver Verifier** if it is available in the EWDK.
  A Plug-and-Play query of the device must show the `vhf` lower filter and one HID keyboard child.

## Design points not covered yet (deliberate)
`GetFeature` / `SetFeature` / `WriteReport` are refused with `STATUS_NOT_SUPPORTED` (design 2.6 forwards the feature reports later; the keyboard LEDs are not driven).
No multitouch enable for the trackpad (nothing is sent to it); gestures and Precision Touchpad are later steps. No interrupt mode. No power management beyond re-initialising at every D0 entry.
