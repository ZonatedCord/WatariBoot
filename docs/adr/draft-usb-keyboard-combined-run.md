<!-- SPDX-License-Identifier: MIT -->
# ADR (draft): one run with the USB disk and the internal keyboard together (gate G5K)

- Date: 2026-12-28 · Status: **proposed**. The number is assigned at merge. **Test build only. This ADR approves no hardware step.**
- Marking: **[verified: source]** / **[hypothesis]**.

## Context
The owner asked for USB and internal keyboard in the same test on the M1: Windows PE / Setup starting from a USB stick, the inbox xHCI
stack seeing the stick, and WatariSpiHid typing in poll mode. The media must come from the stick: `--usb dma` with `--ramdisk` stays
refused, because under DART bypass the controller reaches all RAM. Today the build script refuses `--usbboot` with `--spikbd-win`, and the
loader refuses `--spi` with `--usb` ("one hardware experiment per run").

## Decision
One new combination, spelled explicitly at every step. No existing flag, gate or combination changes meaning.

| Where | New | Unchanged |
|---|---|---|
| Build | `tools/build-edk2-m1.sh --usbboot-spikbd-win` (needs the USB inputs `WATARI_M1_USB_CID`/`_CCA` and the two keyboard clocks) | `--usbboot --spikbd-win` is still refused; the new flag is refused with every other test flag, `--bench` and `--ramdisk` |
| Manifest | `usbkbd=1`, with `usbboot=1` and `spikbd_win=1`; `usbkbd=0` in every other build | |
| Bundle | `WATARI_M1_USBKBD_OK=1`, and the clock rule of G4 (one shared function in bundle script and loader; `spikbd_inputs=measured`, or `g2-proven`); the chain layer is the G3 test build | `WATARI_M1_USBBOOT_OK` / `WATARI_M1_SPIKBD_WIN_OK` do not bundle it; `usbboot=1` with `spikbd_win=1` without `usbkbd=1` is refused |
| Loader | `--gate G5K`, only with `--usb dma` **and** `--spi poll` | `--spi` with `--usb` under any other gate is refused; G1b, G2, G3, G4, G5 keep their rules; a `usbkbd=1` firmware is refused everywhere but `--gate G5K` |
| Layer | nothing. It gets `wel2.usb.gate=G5` and `wel2.spi.gate=G2`, which it already knows | `el2/` |

The DSC/FDF need no new define: the keyboard SSDT driver sits under `WATARI_M1_SPIKBD(_WIN)`, the USB modules under `WATARI_M1_USBBOOT`, and
the two sets are independent. The disk guard, its tag, the G5 layer and G4's clock rule all stay.

## Why the two can run together, and where they can meet

| Shared thing | Interaction |
|---|---|
| Stage-2 tables | One static pool. The two window sets are disjoint (DWC3/DART of one controller; SPI3 and two pin controllers); the pool already fits the M1 RAM map, the USB windows, the framebuffer shadow and the SPI windows [verified: `el2/tests/test_spi_windows.c`, host] |
| Guest FDT | `/watari-usb` and `/watari-spi-kbd`, two nodes, two readers |
| ACPI | Two SSDTs, OEM table IDs `WTRIUSB0`/`WTRIUSB1` and `WTRISKBD`, devices `\_SB.XHC0`/`XHC1` and `\_SB.SKBD`, `_HID` `PNP0D10` (was `WTRI0001`, F-60) and `WBHI0001` [verified: `tools/test-usbkbd-flavour.sh`] |
| AIC / interrupts | Only the xHCI has a line (AIC 777 or 857 to vINTID 809 or 889). The keyboard is polled: no interrupt, AIC 617 stays denied, so it cannot storm [verified: `el2/boot/main.c`, layer] |
| Boot arguments | The layer reads 255 characters; both token sets must fit. The loader refuses a line over 250 before anything is sent |
| Memory / DMA | The keyboard driver is PIO and programs no DMA [verified: ADR spi-kbd-pio-no-dma]. The USB controller is in bypass: a wrong address from it reaches any RAM, the keyboard driver's included |
| Power | Neither side writes PMGR. The loader checks the gates of both before sending |

## Risks of running both at once
- **Diagnosis.** A hang or bugcheck can come from either side. The order of work is: first read the USB lines on the panel (firmware), then
  the check window (Windows). If it fails before the window, repeat with the single-feature run (G5 or G4) to split it.
- **A keyboard fault takes the machine down.** A guest write outside the keyboard's allowed windows is a permission fault that halts in the
  layer [verified: `el2/boot/main.c`], and ends the USB observation with it.
- **Boot disk and driver in one Windows.** The keyboard driver is new code in the kernel of the same session that reads the stick.
- **Hubs.** The disk guard refuses a hub unless the firmware is built with `--usb-hubs` (below) [verified: `WatariUsbGuardCore.c`].
- **`_CCA` is still not measured** (Q-4). A wrong value corrupts DMA silently; in this run the SHA-256 check of the media is the first
  (partial, read-only) look at it.
- **Writes.** After approval the firmware allows writes to the approved disk and Windows' stack owns it. Nothing of ours writes to it, but
  Windows PE may; only the tagged stick is exposed, and no driver for the internal disk exists.

## Consequences
"One hardware experiment per run" gets one named exception, for two parts that have each run alone on the M1 only partly: the keyboard in
our firmware (2026-12-27), USB reads in our firmware (2026-12-27). Neither has run under Windows.

## Clock inputs
The clocks we have (120 MHz from the macOS device registry, 8 MHz from the ADT node, both used by the G2 run that typed keys:
`re/m3a-spikbd-measurements.md`) are **not** the measurement `spikbd_inputs=measured` stands for. G4 also takes `spikbd_inputs=g2-proven`
for exactly these two numbers, and G5K takes it through the same rule. Build the M1 firmware with
`WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1`, never with `WATARI_M1_SPIKBD_INPUTS_MEASURED=1`.

## Hubs (`--usb-hubs`, default off)
The adapter used on the M1 has two hubs behind it. A test build may pass over devices that are only hubs; exactly one mass-storage device
with one unit and a valid tag is still required, any other class refuses, and every arrival or removal after the decision revokes. It
waits longer for the bus (settle 8 s, at most 60 s) and takes no decision while only hubs are there [hypothesis: the values].
Manifest `usb_hubs=1`; the loader's plan says so. Bench: `tools/m1bench/run-usb-g5.sh all-hubs` and `g5-hub-off`.

**Billboards (2026-12-29, F-59).** The same setting also passes over a device whose every interface is class 0x11 with no endpoints: the
owner's adapter has one next to its hubs [verified: M1 photo, 2026-12-29], and it can carry no data beyond its descriptors. It alone may
come or go after the decision; as soon as it shows any other interface or a disk unit it refuses or revokes. Default builds refuse it.

**Open:** a hub timer can destroy a handle while `WatariM1BootManagerLib` connects the boot source (between the handle list and its use).
Handles without a device path are skipped, but the window is not closed. Theoretical so far; more relevant now that hubs are allowed.

## One stick for the ladder and the combined run
LBA 2048..4095 is a 1 MiB partition filled with 0x55, where `WatariUsbRoReadDxe` looks for its coherency pattern; the FAT32 partition
follows. The day runs the ladder firmware first (coherency line), then the combined firmware, with the same stick.

## Windows PE on the M1-like QEMU bench
The combined run on `-M virt,m1-like=on` stops after `Booting UEFI ... HARDDRIVE`: bootmgr spins (constant PC, no exception) after its
first PMCCNTR_EL0 read [verified: 2026-12-28, USB and RAM disk alike]. The modelled core has no PMUv3 and no `HACR_EL2`, so this is the
bench's known case of `docs/sessions/2026-11-16-marco-01.md` (bench nf3); on the M1 `HACR_EL2[56]` routes the access to the layer (F-43).
It does not test the USB route. Windows PE from the stick was run on the virt/HVF bench.
