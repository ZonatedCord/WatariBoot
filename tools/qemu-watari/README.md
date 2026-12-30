<!-- SPDX-License-Identifier: GPL-2.0-or-later -->
# tools/qemu-watari: QEMU with an Apple AIC next to the GIC (issue #42)

A patch series on top of **QEMU 11.1.2** (the version of the Homebrew QEMU used everywhere else in the
project) plus the script that builds it. The result is a test bench for Watari EL2 against Apple-like
interrupt hardware (an AICv1 register block, devices that interrupt through it) without a reboot of the
Mac. The Homebrew QEMU is never touched: our binary is used by explicit path (`QEMU=...`).

## License

QEMU is GPL-2.0. The files in this directory (`patches/*.patch`, `build.sh`, this README) and every new
QEMU source file they add are **GPL-2.0-or-later** (`SPDX-License-Identifier: GPL-2.0-or-later`), a separate
work from the MIT-licensed Watari EL2 layer in `el2/`, which includes no GPL code. The AIC model was written
from public documentation only (Asahi Linux `hw/soc/aic.md`, the Linux DT binding `apple,aic`, the register
table in `el2/include/wel2_aic.h`); nothing was copied from Inferno (AGPL), qemu-t8030 or the Linux driver.
QEMU's own device models were read for the API (`pl031.c`, `or-irq.h`, `virt.c`).

## What the series does

| Patch | Content |
|---|---|
| `0001-hw-intc-add-watari-aic.patch` | New device `watari-aic` (`hw/intc/watari_aic.c`, `include/hw/intc/watari_aic.h`): AICv1 layout of the t8103 (INFO, WHOAMI as the per-CPU view, EVENT with auto-mask, IPI_SEND/ACK/MASK_SET/MASK_CLR, TARGET_CPU, SW_SET/SW_CLR, MASK_SET/MASK_CLR, HW_STATE); one IRQ output per core. Simplifications are listed at the top of the file. |
| `0002-hw-arm-virt-add-aic-machine-option.patch` | `virt` machine options `aic=on` and `aic-routes=none\|rtc\|uart\|rtc+uart` (default `rtc+uart`). The GICv3 stays (QEMU provides the `ICH_*` CPU interface only with it, and the M1 has `ICH_*` too). The AIC is mapped at `0x0f004000` (0x8000 bytes, a free hole of the memory map), each CPU's IRQ line becomes the OR (`TYPE_OR_IRQ`) of the GIC and AIC outputs, and the selected devices (PL031 RTC, PL011 UART0) are wired to AIC inputs instead of GIC SPIs. The AIC input number of a device is its usual SPI number (RTC 2, UART0 1), so a layer that exposes AIC hwirq `h` as vINTID `32 + h` (the intr_map rule) keeps the INTIDs that the FDT / ACPI already announce. The FDT gets a node `watari-aic@f004000`: `compatible = "watari,aic-v1"`, `reg`, `watari,num-irq`, `watari,num-cpu`, `watari,routed-irqs`. |
| `0003-hw-arm-virt-add-ram-base-option.patch` | `virt` option `ram-base=<n GiB>`: guest RAM base (default 1 GiB), e.g. `ram-base=0x800000000` as on the M1 (all M1 RAM is above 4 GiB). |
| `0004-target-arm-add-watari-m1-cpu.patch` | CPU type `watari-m1` (`-cpu watari-m1`): M1 ID registers (HF-03, HF-04), no EL3, no PMUv3, `HCR_EL2.E2H` stuck at 1 (HF-08), E-core MIDR, CNTFRQ 24 MHz, `ICH_VTR_EL2 = 0x90580007` (HF-07) behind a flag `ARMCPU.wm1_ids`. |
| `0005-hw-arm-add-wm1-var-and-sysregs.patch` | `hw/arm/watari_m1_{var,sysregs}.c`: the variant table (`wm1-var`, ledger rows with alternatives) and the Apple system registers (part 1: `VM_TMR_FIQ_ENA_EL2`); P-core MIDR, the E2H0 variant. |
| `0006-hw-arm-add-wm1-fiq-hub.patch` | `hw/arm/watari_m1_hub.c`: the one writer of each core's FIQ pin: guest and EL2 timers behind the gate bits, plus the GIC FIQ as a source; exit counters. |
| `0007-hw-arm-virt-add-m1-like-machine-option.patch` | `virt` option `m1-like=on` (+ `m1-soc`, `wm1-var`, `wm1-trace`): `watari-m1` cores with the real MPIDRs, PSCI disabled, timers to the hub, AIC at 0x23b100000 (window 0xc000), project FDT through `-dtb`. |
| `0008-hw-arm-add-wm1-uart-and-wdt.patch` | `hw/arm/watari_m1_{uart,wdt}.c`: the S5L UART (0x235200000, AIC IRQ 605) and the watchdog (0x23d2b0000, reset = guest reset request). |
| `0010-hw-arm-add-wm1-dart-and-dwc3-xhci.patch` | Part 3 (machine option `wm1-usb=on`, needs `m1-like=on`): `hw/arm/watari_m1_dart.c` (two DARTs of USB controller 0 at 0x3_82f0_0000 and 0x3_82f8_0000: PARAMS, TCR, TTBR, CONFIG lock, ERROR, STREAMS_ENABLE; bypass `full36`/`trunc32`/`fault`, a simplified 3-level 16 KB translation, six initial states, AIC 781) and `hw/arm/watari_m1_dwc3.c` (DWC3 window 0xcd00 at 0x3_8228_0000 with GCTL, GSNPSID, GHWPARAMS0; QEMU's own `sysbus-xhci` behind it, its DMA through an IOMMU region that asks both DARTs; AIC 777). `hcd-xhci` gets one property, `wm1-ac64` (HCCPARAMS1.AC64, default on = stock). `ARM_VIRT` selects `USB_XHCI_SYSBUS`. Not modelled: coherency (QEMU has no cache), PHY, tipd, VBUS, the Apple vendor block, a TLB, DAPF, the real Apple PTE format, the twin controller dwc3_1. |
| `0011-hw-arm-wm1-dwc3-g2-registers-and-write-log.patch` | DWC3 model for G2 (host init on the bench): GSNPSID default 0x33313130 as on the M1 (HF-51; variants `dwc31-190a`, `unsupported-id`, `dwc3-330a` = 0x5533330a), GCTL reset 0x30c12004, DCTL (0xc704) CSFTRST bit 30 self-clearing (variant HF-55 `core-reset-stuck`: never clears; GCTL bit 11 is harmless), GFLADJ/GSBUSCFG0/1 read-only with hypothesis reset values, `GUSB2PHYCFG` (0xc200) and `GUSB3PIPECTL` (0xc2c0) with a self-clearing PHYSOFTRST bit 31 (HF-62, variant `stuck`), two xHCI root ports (MaxPorts = 2), a PORTSC overlay that shows a high-speed device on the USB2 root port (PORTSC at op+0x410) or a super-speed one on the USB3 root port (op+0x400) (HF-63, `wm1-var=HF-63=usb2-hs`), a log line `WM1-DWC3 W off=0x.... val=0x........` for every write to the window (with `wm1-trace=on`), a loud line that is always printed, `WM1-DWC3 USBCMD-WRITE ...` for any write to USBCMD, and the exit counters (always printed) `usbcmd_writes`, `rs_set`, `dwc3_writes`, `core_resets`, `phy_resets` appended to the `WM1-DWC3` line. |
| `0012-hw-arm-add-wm1-spi3-pinctrl-and-fake-spi-hid-keyboard.patch` | Part 4 (machine option `wm1-spi=on`, needs `m1-like=on`, off by default: then nothing changes): `hw/arm/watari_m1_spi.c` with three devices. `watari-spi3` (0x2_3510_c000, 0x4000 bytes, AIC 617 level high): the Apple SPI controller of the Asahi driver (CTRL, CFG, PIN with the CS bit, TXDATA/RXDATA FIFOs of 16 words (HF-65 depth8/depth32), FIFOSTAT, IE/IF_XFER, IE/IF_FIFO with sticky RXUNDERRUN/TXOVERFLOW, SHIFTCFG, PINCFG, delays; shifting timed by CLKDIV at 120 MHz in virtual time; variants stuck FIFO (HF-66) and no-pop RXDATA (HF-67)); two `watari-pinctrl` (pinctrl_ap 0x2_3c10_0000 212 pins, group lines AIC 190-196; pinctrl_nub 0x2_3d1f_0000 23 pins, AIC 330-336): pin words, group interrupt status with write-one-to-clear, every other word plain storage that logs its writes; a fake SPI HID keyboard behind CS 0: enable pin 195 on pinctrl_ap resets it, a boot packet, ready line pin 13 on pinctrl_nub (active low, HF-73 variant), 256-byte packets with a CRC16 (HF-75 variants arc/xmodem/modbus), the 4-byte status word after every write, device info, interface info and HID report descriptors (our own keyboard and trackpad descriptors, HF-78), a scripted phrase `watari boot` ending with Esc typed after discovery, fault models (HF-76: silent-boot/info/desc/all, unrelated-first, type-mismatch, bad-crc-once, bad-crc-boot, truncated-desc, oversize-desc), chip select timing of the DTS (65/65/250 us and 200 us write-to-status) counted and, with `HF-69=strict`, corrupting the transfer. Logs: `WM1-SPI3 W off=...`, `WM1-PINAP W ...`, `WM1-PINNUB W ...` per write (with `wm1-trace=on`), `WM1-SPIDEV ...` events, and exit counter lines `WM1-SPI3`, `WM1-SPIDEV`, `WM1-PINAP`, `WM1-PINNUB` (always printed). Written from public Asahi Linux sources and the DTS only (ledger rows HF-64 to HF-78); driven by `tools/m1bench/run-spi-kbd.sh`. |
| `0013-hw-arm-wm1-usb-controller-1-and-phy-pages.patch` | Machine option `wm1-usb-ctl1=on` (off by default: nothing changes): with it the USB controller of `wm1-usb=on` (both DARTs and the DWC3/xHCI) sits at the dwc3_1 addresses, and logged plain-storage pages stand at atc-phy1's USB2 PHY and pipehandler and at the Apple vendor block (HF-80). For the G3 ladder cases of `tools/m1bench/run-usb-g3.sh`, which need controller 1. The PHY pages have no effect on the DWC3. |
| `0014-hw-arm-wm1-spi3-pin-function-at-reset.patch` | With `wm1-spi=on`, pins 46..49 of pinctrl_ap reset to function 1 (b6:5 = 1), the SPI3 pins the keyboard firmware checks before its first write; a binary without it makes the `--spikbd-g2` firmware refuse. No HF row or variant, so a wrong value cannot be injected on the bench (host tests only). |
| `0015-hw-arm-wm1-spi-silent-faults-type-on-their-own.patch` | With HF-76 `silent-boot` or `silent-info` the fake keyboard starts typing by itself 2.5 s after power-on, so the bench can type into the firmware's fallback read. |
| `0016-hw-arm-wm1-usb-controller-1-raises-its-own-aic-line.patch` | With `wm1-usb-ctl1=on` the xHCI raises AIC 857 instead of 777 (HF-81). |
| `0017-hw-usb-add-watari-billboard.patch` | New device `watari-usb-billboard`: a USB-C billboard (class 0x11, no endpoints, full speed), as the M1 test adapter has (F-59). |
| `0018-hw-arm-wm1-hacr-el2-traps-pmuv3.patch` | `HACR_EL2` is storage and its bit 56 traps the PMUv3 registers of EL1/EL0 to EL2 with EC 0x18 (HF-26, HF-27 `trap-ec18`): Windows gets past bootmgr on the M1-like bench (F-60). |
| `0019-hw-arm-wm1-spi-keyboard-types-qemu-key-events.patch` | Key events of QEMU's input layer (monitor command `sendkey`) become input reports of the fake SPI keyboard, so the bench can type at any time, also inside Windows (F-61, S11). Dropped before the keyboard descriptor was served. |
| `0020-hw-arm-wm1-spi-trackpad-moves-as-a-mouse.patch` | The monitor commands `mouse_move` and `mouse_button` become reports of the fake SPI trackpad in the relative mouse form of its descriptor (report id 2, buttons, dx, dy). That the real trackpad does this before multitouch is enabled is a [hypothesis]. |
| `0021-hw-arm-wm1-spi-faults-on-demand.patch` | `qom-set <path of the SPI device> fault <name>:<count>` on the monitor makes the fake keyboard and trackpad misbehave while Windows runs: spoiled packet or message checksums (`crc`, `msgcrc`), random packets (`noise`), a stuck or silent ready line (`ready`, `busy`, in ms), a restart (`restart`), half messages (`fragment`), an unknown device (`alien`), and trackpad reports of the wrong size or ID (`tpmt`, `tpid`, `tpshort`) or in floods (`tpflood`). The shapes are invented to be hostile, not measured. |
| `0022-hw-arm-wm1-sysregs-ipi-rr-global.patch` | A write to `IPI_RR_GLOBAL_EL1` raises the fast IPI of the target core (HF-21). Without it the layer stopped with an undefined instruction as soon as Windows signalled another core, so only one core could be used. |

The model behind 0004-0013 is written from `docs/design/m1-like-bench/HARDWARE-FACTS.md` only; every hunk cites an `HF-nn` row (`tools/m1bench/check_facts.py`). The MIT bench tooling that drives it is in `tools/m1bench/`.

`tools/qemu-watari/check-patches.sh` applies the whole series to the pristine tarball (only the files it edits are extracted into a temporary directory) with no fuzz and no reject, without building anything.

## Build

Prerequisites (see `docs/INSTALLED.md`): Homebrew `ninja` (QEMU bundles meson), the data disk mounted, the
tarball in `$WATARI_DATA/qemu-watari/dl/` (downloaded by hand after the Time Machine backup; sha256 checked by
the script):

```
# The tarball is already in $WATARI_DATA/qemu-watari/dl/ (with its .sig). Only if it is lost: Time Machine backup first, Marco's go,
# then: curl -fLO https://download.qemu.org/qemu-11.1.2.tar.xz   (135 MB). build.sh checks the pinned sha256 only; the .sig is
# stored but NOT verified (that would need the QEMU release signer's public key, a possible download: backup rule).
tools/qemu-watari/build.sh             # unpack, patch, configure --target-list=aarch64-softmmu, ninja
tools/qemu-watari/build.sh --clean     # start from the tarball again (after changing a patch)
```

The script prints the binary path on stdout: `/private/tmp/watari-qemu/build/qemu-system-aarch64`.
QEMU's `configure` refuses a path with spaces and the data disk is called "Arthur Fonzarelli", so the work
tree lives in a 12 GB sparse APFS image (`$WATARI_DATA/qemu-watari/work.sparseimage`) that the script attaches
at `/private/tmp/watari-qemu` (and `tools/uninstall-watari.sh` detaches). After a reboot just run `build.sh`
again: it re-attaches the image and ninja finds the build tree intact.

## Use

```
export QEMU=/private/tmp/watari-qemu/build/qemu-system-aarch64
el2/boot/run-m1-6.sh                   # PL031 alarm through the AIC, 4 cores, re-target on CPU_OFF
CPUIF=trap el2/boot/run-m1-6.sh        # same, virtual CPU interface in TRAP_EMULATE mode
```

Any other `el2/boot/run-*.sh` honours `QEMU=` (stock `virt` behaviour, useful to check that our build boots
the existing tests). `run-m2.sh` also takes `MACHINE_OPTS=aic=on` (Windows on the hybrid machine).
`el2/boot/run-all.sh` runs `run-m1-6.sh` as an optional entry only when the binary exists.

## Regenerating a patch

`build.sh` keeps a pristine tree `src/orig` next to the patched `src/qemu-11.1.2`. After editing the patched
tree: `cd /private/tmp/watari-qemu/src && diff -urN orig/<dir> qemu-11.1.2/<dir> > ...` per patch, then
`build.sh --clean` to check that the series still applies from the tarball.

## Status (2026-11-15, T9b)

- **Built and working:** the series (0001-0003) compiles offline (one fix: `qapi/error.h` in `watari_aic.c`), `run-m1-6.sh` PASSES and
  `el2/boot/run-aic.sh` (test guest G1-G12 on `aic=on`) PASSES. Patch 0003 adds `ram-base=` (RAM above 4 GiB).
- **Not covered:** plat_m1 itself (Apple FIQ timer, fast IPI, Apple sysregs): no QEMU model, see `re/qemu-aic-bench.md`.

The MIT-licensed bench tooling (run script, report, fact checker, parking stub) is deliberately NOT in this directory: it lives in `tools/m1bench/` (docs/design/m1-like-bench/, ADR draft-m1-bench-qemu-patch-licence).
