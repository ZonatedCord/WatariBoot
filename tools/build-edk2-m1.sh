#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build of edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc: the EDK2 firmware for the Apple M1 (j293) at EL1
# on top of Watari EL2 (docs/design/watari-edk2-m1/, PLAN E1-E4).
#
# Usage: tools/build-edk2-m1.sh [--bench] [--bgr8] [--ramdisk] [--usbprobe|--usbhost [--usbhost-susphy-trial]|--usbboot [--usbwrite]|--usbboot-spikbd-win|--spikbd|--spikbd-win] [--model <acpigen model>] [DEBUG|RELEASE]
#   (default)  production configuration: no UART of any kind, ACPI tables of acpigen model j293.
#              Output: $WATARI_DATA/build-m1/WATARI_M1_EFI.fd
#   --bench    QEMU bench configuration (-D WATARI_M1_BENCH_PL011=TRUE): serial and debug through
#              the PL011 of QEMU's device tree, ACPI tables of model qemu-virt (GIC at QEMU's
#              addresses), the Shell with acpiview, boots the Shell by default.
#              Output: $WATARI_DATA/build-m1/WATARI_M1_EFI-bench.fd  (separate WORKSPACE)
#   --ramdisk  T16a/T21, bench only: the production configuration (hypercall console, the layer holes the PL011 away from the
#              guest) plus the stand-in boot application WatariM1BenchBootTest.efi (copied to
#              $WATARI_DATA/build-m1/WatariM1BenchBootTest.efi). The RAM-disk driver WatariM1RamDiskDxe (T21) is in EVERY build
#              (it does nothing without the guest FDT node /reserved-memory/ramdisk); this flag only adds the stand-in application.
#              Output name gets "-ramdisk", separate WORKSPACE. A build without --ramdisk must not contain the application (check 2).
#   --usbprobe watari-usb gate G1b, TEST BUILD ONLY: -D WATARI_M1_USBPROBE=TRUE adds WatariUsbProbeDxe (edk2-apple/WatariM1Pkg/Drivers/WatariUsbProbeDxe), the
#              read-only reader of the /watari-usb node that `wel2.usb=probe` creates. Reads only. Output name gets "-usbprobe", separate WORKSPACE.
#              Check 2 then lets exactly that one module name through its unanchored `Usb` pattern; a build WITHOUT the flag must not contain it.
#   --usbhost  watari-usb gate G2, TEST BUILD ONLY: -D WATARI_M1_USBHOST=TRUE adds WatariDwc3HostDxe (edk2-apple/WatariM1Pkg/Drivers/WatariDwc3HostDxe), WatariDwc3HostInit:
#              with `wel2.usb=host` it resets the DWC3, sets PRTCAPDIR = host, waits for HCH/CNR and reads the xHCI registers. It never writes USBCMD.
#              Not together with --usbprobe. Output name gets "-usbhost", separate WORKSPACE. A build WITHOUT the flag must not contain it.
#   --usbhost-susphy-trial  (only with --usbhost) TEST BUILD ONLY: after 10 s of the hold, if no port ever had CCS, ONE extra write clears
#              GUSB2PHYCFG.SUSPHY and the reads go on (docs/procedures/m3a-day7.md part B). Suffix "-susphy"; manifest usbhost_susphy_trial=1
#              (0 in EVERY other build); tools/m3a/build-m1-payload.sh refuses it without WATARI_M1_USBHOST_SUSPHY_OK=1.
#   --usbg3    watari-usb gate G3, TEST BUILD ONLY: -D WATARI_M1_USB=TRUE adds WatariUsbRoReadDxe plus EDK2's NonDiscoverablePciDeviceDxe, XhciDxe and UsbBusDxe.
#              With `wel2.usb=dma` (which only a G3 layer test build accepts) it sets the DART bypass, registers the xHCI (XhciDxe RUNS it) and reads
#              a stick, read only: no UsbMassStorageDxe, no write opcode. In any other mode it touches nothing. Not together with the other test flags.
#              Output name gets "-usbg3", separate WORKSPACE. A build WITHOUT the flag must contain none of the four (check 2).
#   --usbg3-ladder   implies --usbg3: the same driver runs the ladder of docs/adr/draft-usb-host-ladder.md after ConnectAll
#              (controller 1 only). Output name gets "-usbg3-ladder"; manifest key usbg3_ladder=1.
#   --usbboot  watari-usb G5 U-33, TEST BUILD ONLY: -D WATARI_M1_USBBOOT=TRUE adds WatariUsbDiskGuardDxe, WatariUsbMassStorageDxe (the guarded project copy of the
#              mass-storage driver) and the library class WatariDiskClassifyLib. The stock UsbMassStorageDxe is in NO flavour (check 2 refuses it everywhere), and a build
#              WITHOUT the flag must contain none of the three (tools/check-m1-usbboot.sh). U-33b: it also carries the EDK2 USB stack of G3 (NonDiscoverablePciDeviceDxe,
#              XhciDxe, UsbBusDxe) but not WatariUsbRoReadDxe; it also carries WatariDartDxe (G5-FR-7: DART bypass + DWC3 host init + xHCI registration, sharing WatariUsbDmaBringupLib with WatariUsbRoReadDxe).
#              Not together with another test flag. Output name gets "-usbboot", separate WORKSPACE. Manifest: usbboot=1 here, usbboot=0 in EVERY other build (U-36 reads it);
#              tools/m3a/build-m1-payload.sh refuses it without WATARI_M1_USBBOOT_OK=1.
#              U-40: a --usbboot build ALSO contains WatariUsbSsdtDxe (the xHCI SSDT, installed only when the guard approved a disk). It needs two REQUIRED
#              build inputs, no defaults: WATARI_M1_USB_CID=PNP0D10|PNP0D15 (Q-3) and WATARI_M1_USB_CCA=0|1 (Q-4); without them the script stops (exit 2) before
#              any work. The script fills the template (tools/fill-usb-ssdt.py), runs tools/check-dsdt-usb.py --filled and iasl on it, and records usb_cid/usb_cca
#              and usb_inputs=decided (only with WATARI_M1_USB_INPUTS_DECIDED=1, i.e. Q-3/Q-4 are Marco's decisions) or usb_inputs=placeholder
#              in the manifest. No other flavour contains the module (the guard exists only here).
#              DWC3 init order of the bring-up: WATARI_M1_USB_ORDER=uboot (default, issue 125) or g2 (the order that saw no device on the M1, F-56);
#              manifest: usb_order=.
#   --usbwrite watari-usb G5 U-38 (only with --usbboot), TEST BUILD ONLY: adds WatariUsbWriteTest (-D WATARI_M1_USBWRITE=TRUE). The firmware
#              asks the disk guard, writes a seeded pattern inside the WATARI-SCRATCH partition ONLY, reads it back, prints SHA-256 and HALTS:
#              it never boots an OS. A plain --usbboot firmware does not contain it (check-m1-usbboot.sh). Optional WATARI_M1_USBWRITE_MIB
#              (size limit, default 1024; the partition limits it further); the pattern seed is chosen at run time and printed. Suffix
#              "-usbwrite", manifest usbwrite=1 (usbwrite=0 in EVERY other build); build-m1-payload.sh needs WATARI_M1_USBWRITE_OK=1.
#   --spikbd   watari-spi-kbd K-7, TEST BUILD ONLY: -D WATARI_M1_SPIKBD=TRUE adds WatariSpiKbdSsdtDxe (edk2-apple/WatariM1Pkg/Drivers/WatariSpiKbdSsdtDxe), which installs the
#              internal keyboard's SSDT at EndOfDxe when the /watari-spi-kbd node says poll (and nothing otherwise). Not together with --usbprobe or --usbhost.
#              Output name gets "-spikbd", separate WORKSPACE. A build WITHOUT the flag must not contain WatariSpiKbd* (check 2); a build WITH it must contain the driver.
#              REQUIRED for every --spikbd build, no default: WATARI_M1_SPIKBD_REFCLK_HZ and WATARI_M1_SPIKBD_BUS_HZ (decimal Hz), emitted in the
#              SSDT's _DSD. Manifest: spikbd_inputs=measured (only with WATARI_M1_SPIKBD_INPUTS_MEASURED=1, i.e. both come from the G1 A5
#              measurement), spikbd_inputs=g2-proven (only with WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1 and exactly 120000000 / 8000000: the
#              pair that worked in the G2 run, not a measurement) or spikbd_inputs=placeholder.
#              It also adds WatariSpiKbdProbeDxe (K-8): in a plain --spikbd build only the READ-ONLY probe of gate G1b (pin levels; a guard refuses every write).
#   --spikbd-words  (implies --spikbd) the G1b probe also reads the 13 whitelist words of the controller; without it, pin levels only (first run). Suffix "-words".
#   --spikbd-g2     (implies --spikbd) DELIBERATE G2 build: the probe driver makes a local usable copy of the UNMEASURED v1 tables and WRITES (enable pin, SPI3):
#              reset pulse, discovery, key echo. Marco's G2 scope decision. Uses the same two clock inputs (G1 A5). Suffix "-g2"; manifest spikbd_g2=1; tools/m3a/build-m1-payload.sh refuses it without WATARI_M1_SPIKBD_G2_OK=1.
#   --spikbd-win  watari-spi-kbd K-19 (gate G4), TEST BUILD ONLY: the Windows keyboard flavour. WatariSpiKbdSsdtDxe and its platform library, WITHOUT
#              WatariSpiKbdProbeDxe: our firmware does not touch the keyboard hardware, Windows' driver is the first to. Same two clock inputs as --spikbd.
#              Not together with any other test flag. Output name gets "-spikbd-win", separate WORKSPACE. Manifest spikbd_win=1 (spikbd=0);
#              tools/m3a/build-m1-payload.sh needs WATARI_M1_SPIKBD_WIN_OK=1 and spikbd_inputs=measured (or g2-proven).
#   --usbboot-spikbd-win  TEST BUILD ONLY, gate G5K (docs/adr/draft-usb-keyboard-combined-run.md): the --usbboot and the --spikbd-win module sets in
#              one firmware (disk guard, guarded mass storage, both SSDTs; no keyboard probe driver). The one combination; alone on the command line
#              (--bgr8, --model, the target aside). Needs the inputs of both (WATARI_M1_USB_CID, _CCA, WATARI_M1_SPIKBD_REFCLK_HZ, _BUS_HZ). Suffix
#              "-usbkbd"; manifest usbkbd=1 with usbboot=1 and spikbd_win=1 (usbkbd=0 in EVERY other build); build-m1-payload.sh needs
#              WATARI_M1_USBKBD_OK=1 and spikbd_inputs=measured (or g2-proven).
#   --usb-hubs (only with --usbboot or --usbboot-spikbd-win), TEST BUILD ONLY, default OFF: the disk guard passes over devices that are only
#              hubs or only USB-C billboards without endpoints (F-59), and waits longer for the bus (-D WATARI_M1_USB_HUBS=TRUE). Everything else stays as strict. Suffix "-hubs", manifest
#              usb_hubs=1 (usb_hubs=0 in every other build); the loader's plan says so.
#   --bgr8     -D WATARI_FB_REPORT_BGR8=TRUE (E11): the 10-bit panel is reported as 8-bit BGR GOP (untruthful,
#              DESIGN 8.5 stage 2). Output name gets "-bgr8", separate WORKSPACE.
#   --model m  override the acpigen model.
#
# Env WATARI_M1_BUILD_TAG=<tag> (letters, digits, - _): a private build area for parallel work: the EDK2 workspace becomes
# $WATARI_LINK/build-m1<suffix>-<tag>, the log m1-build<suffix>-<tag>.log, the firmware copy WATARI_M1_EFI<suffix>-<tag>.fd and the
# stand-in application WatariM1BenchBootTest-<tag>.efi (all under $WATARI_DATA/build-m1/). Without it nothing changes.
# Env WATARI_M1_OUT_NAME=<name> (same letters): an UNTAGGED build (a bundle accepts it) kept apart from earlier ones: the firmware and its
# manifest go to $WATARI_DATA/build-m1/<name>/ and the workspace is its own; an existing output there is never overwritten.
#
# Nothing is downloaded or installed. The EDK2 tree is the one on the data disk (WATARI_EDK2); the
# only change to it is the idempotent HVF/GICv3 patch tools/edk2-hvf-gicv3.patch, as in the other
# build scripts. Build outputs go under $WATARI_DATA, never in the repository.
#
# Checks (the build fails if one fails):
#   1. DSDT processor _UIDs == `acpigen madt -m j293` GICC UIDs (tools/check-dsdt-uids.py), and the
#      same after an `iasl -d` round trip of the compiled AML;
#   2. the list of built modules and libraries has no VirtNorFlashDxe, QemuFwCfg*, virtio, PCI or
#      PL011 module (PL011/FdtPL011 are allowed in a --bench build only);
#   3. the image header: magic "ARM\x64" at +0x38 and image_size (+0x10) == the FD size.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/.." && pwd)"
# shellcheck source=env.sh
source "$HERE/env.sh"

BENCH=0
BGR8=0
RAMDISK=0
USBPROBE=0
USBHOST=0
SUSPHY=0
USBG3=0
LADDER=0
USBBOOT=0
USBWRITE=0
SPIKBD=0
SPIKBD_G2=0
SPIKBD_WORDS=0
SPIKBD_WIN=0
USBKBD=0
USBHUBS=0
MODEL=""
TARGET="DEBUG"
while [ $# -gt 0 ]; do
    case "$1" in
        --bench) BENCH=1 ;;
        --bgr8) BGR8=1 ;;
        --ramdisk) RAMDISK=1 ;;
        --usbprobe) USBPROBE=1 ;;
        --usbhost) USBHOST=1 ;;
        --usbhost-susphy-trial) SUSPHY=1 ;;
        --usbg3) USBG3=1 ;;
        --usbg3-ladder) USBG3=1; LADDER=1 ;;
        --usbboot) USBBOOT=1 ;;
        --usbwrite) USBWRITE=1 ;;
        --spikbd) SPIKBD=1 ;;
        --spikbd-g2) SPIKBD=1; SPIKBD_G2=1 ;;
        --spikbd-words) SPIKBD=1; SPIKBD_WORDS=1 ;;
        --spikbd-win) SPIKBD_WIN=1 ;;
        --usbboot-spikbd-win) USBKBD=1 ;;
        --usb-hubs) USBHUBS=1 ;;
        --model) MODEL="$2"; shift ;;
        DEBUG|RELEASE|NOOPT) TARGET="$1" ;;
        *) echo "usage: $0 [--bench] [--bgr8] [--ramdisk] [--usbprobe|--usbhost|--usbg3|--usbg3-ladder|--usbboot [--usbwrite]|--usbboot-spikbd-win|--spikbd [--spikbd-g2] [--spikbd-words]|--spikbd-win] [--usb-hubs] [--model <name>] [DEBUG|RELEASE]" >&2; exit 2 ;;
    esac
    shift
done
# The one combination of two test flavours: it refuses every test flag (the two it stands for included) before the checks below see it.
if [ "$USBKBD" = 1 ]; then
    for v in "$USBPROBE" "$USBHOST" "$SUSPHY" "$USBG3" "$USBBOOT" "$USBWRITE" "$SPIKBD" "$SPIKBD_WIN" "$BENCH" "$RAMDISK"; do
        [ "$v" = 0 ] || { echo "ERROR: --usbboot-spikbd-win cannot be combined with another test flag, --bench or --ramdisk" >&2; exit 2; }
    done
fi
if [ "$SUSPHY" = 1 ] && [ "$USBHOST" != 1 ]; then echo "ERROR: --usbhost-susphy-trial needs --usbhost" >&2; exit 2; fi
if [ "$USBPROBE" = 1 ] && [ "$USBHOST" = 1 ]; then echo "ERROR: --usbprobe and --usbhost are mutually exclusive (one test firmware per gate)" >&2; exit 2; fi
if [ "$USBG3" = 1 ] && { [ "$USBPROBE" = 1 ] || [ "$USBHOST" = 1 ] || [ "$SPIKBD" = 1 ]; }; then echo "ERROR: --usbg3 cannot be combined with another test firmware flag (one test firmware per gate)" >&2; exit 2; fi
if [ "$SPIKBD" = 1 ] && { [ "$USBPROBE" = 1 ] || [ "$USBHOST" = 1 ]; }; then echo "ERROR: --spikbd cannot be combined with --usbprobe or --usbhost (one test firmware per gate)" >&2; exit 2; fi
if [ "$USBBOOT" = 1 ] && { [ "$USBPROBE" = 1 ] || [ "$USBHOST" = 1 ] || [ "$USBG3" = 1 ] || [ "$SPIKBD" = 1 ] || [ "$BENCH" = 1 ] || [ "$RAMDISK" = 1 ]; }; then echo "ERROR: --usbboot cannot be combined with another test flag, --bench or --ramdisk (one test firmware per gate)" >&2; exit 2; fi
if [ "$USBWRITE" = 1 ] && [ "$USBBOOT" != 1 ]; then echo "ERROR: --usbwrite needs --usbboot (the write test runs only behind the disk guard)" >&2; exit 2; fi
if [ "$SPIKBD_WIN" = 1 ] && { [ "$USBPROBE" = 1 ] || [ "$USBHOST" = 1 ] || [ "$USBG3" = 1 ] || [ "$USBBOOT" = 1 ] || [ "$SPIKBD" = 1 ]; }; then echo "ERROR: --spikbd-win cannot be combined with another test firmware flag (one test firmware per gate)" >&2; exit 2; fi
# --usbboot-spikbd-win is the two module sets; every refusal above has already run on the flags as typed.
if [ "$USBKBD" = 1 ]; then USBBOOT=1; SPIKBD_WIN=1; fi
if [ "$USBHUBS" = 1 ] && [ "$USBBOOT" != 1 ]; then echo "ERROR: --usb-hubs needs --usbboot or --usbboot-spikbd-win (it is a setting of the disk guard)" >&2; exit 2; fi
# KBD: either keyboard flavour (same SSDT driver, same clock inputs).
KBD=0
if [ "$SPIKBD" = 1 ] || [ "$SPIKBD_WIN" = 1 ]; then KBD=1; fi
USBWRITE_MIB="${WATARI_M1_USBWRITE_MIB:-1024}"
if [ "$USBWRITE" = 1 ]; then
    case "$USBWRITE_MIB" in ''|*[!0-9]*|0*) echo "ERROR: WATARI_M1_USBWRITE_MIB must be a decimal number of MiB, 1..1024" >&2; exit 2 ;; esac
    [ "${#USBWRITE_MIB}" -le 4 ] && [ "$USBWRITE_MIB" -le 1024 ] || { echo "ERROR: WATARI_M1_USBWRITE_MIB must be a decimal number of MiB, 1..1024" >&2; exit 2; }
fi
# issue 125: DWC3 init order of the --usbboot bring-up (WatariDartDxe): U-Boot's (the one that saw devices on the M1, F-56), or the old G2 one.
USB_ORDER="${WATARI_M1_USB_ORDER:-uboot}"
if [ "$USBBOOT" = 1 ]; then
    case "$USB_ORDER" in uboot|g2) ;; *) echo "ERROR: WATARI_M1_USB_ORDER must be uboot (default) or g2" >&2; exit 2 ;; esac
    # U-40: _CID and _CCA are required inputs, never defaulted (Q-3, Q-4 are Marco's decisions; a wrong _CCA corrupts silently, R-4).
    case "${WATARI_M1_USB_CID:-}" in PNP0D10|PNP0D15) ;; *) echo "ERROR: --usbboot needs WATARI_M1_USB_CID=PNP0D10 or PNP0D15 (Q-3), no default" >&2; exit 2 ;; esac
    case "${WATARI_M1_USB_CCA:-}" in 0|1) ;; *) echo "ERROR: --usbboot needs WATARI_M1_USB_CCA=0 or 1 (Q-4), no default" >&2; exit 2 ;; esac
    for n in "0 0x382280000 809" "1 0x502280000 889"; do     # both controllers: the driver picks the one of the layer's node
        read -r ctl base gsiv <<<"$n"
        FILLED="$(mktemp -d)/WatariUsb$ctl.asl"
        python3 -I "$HERE/fill-usb-ssdt.py" --ctl "$ctl" --cid "$WATARI_M1_USB_CID" --cca "$WATARI_M1_USB_CCA" -o "$FILLED"
        python3 -I "$HERE/check-dsdt-usb.py" "$FILLED" --filled --base "$base" --len 0x8000 --gsiv "$gsiv" --uid "$ctl"
        ( cd "$(dirname "$FILLED")" && iasl -p "WatariUsb$ctl" "$FILLED" >/dev/null ) || { echo "ERROR: iasl rejects the filled USB SSDT of controller $ctl" >&2; exit 1; }
    done
fi
if [ "$KBD" = 1 ]; then
    # The SSDT carries the clock rates (and G2 writes hardware with them): explicit inputs, never a default of this script.
    # A leading 0 is refused (octal in C); the SSDT property and the driver take 32 bits.
    for v in WATARI_M1_SPIKBD_REFCLK_HZ WATARI_M1_SPIKBD_BUS_HZ; do
        case "${!v:-}" in ''|*[!0-9]*|0*) echo "ERROR: --spikbd / --spikbd-win needs $v=<decimal Hz>, no default" >&2; exit 2 ;; esac
        { [ "$(printf '%s' "${!v}" | wc -c)" -le 10 ] && [ "${!v}" -le 4294967295 ]; } || { echo "ERROR: $v does not fit in 32 bits" >&2; exit 2; }
    done
    { [ "$WATARI_M1_SPIKBD_REFCLK_HZ" -ge 1000000 ] && [ "$WATARI_M1_SPIKBD_BUS_HZ" -ge 100000 ] && [ "$WATARI_M1_SPIKBD_BUS_HZ" -le "$WATARI_M1_SPIKBD_REFCLK_HZ" ]; } || { echo "ERROR: WATARI_M1_SPIKBD_REFCLK_HZ and WATARI_M1_SPIKBD_BUS_HZ must be in Hz: reference >= 1 MHz, bus >= 100 kHz and not above the reference" >&2; exit 2; }
    # g2-proven: the clocks have no measurement, the exact pair drove the keyboard in the G2 run of 2026-12-27; nothing else.
    if [ "${WATARI_M1_SPIKBD_INPUTS_G2_PROVEN:-}" = 1 ]; then
        { [ "$WATARI_M1_SPIKBD_REFCLK_HZ" = 120000000 ] && [ "$WATARI_M1_SPIKBD_BUS_HZ" = 8000000 ] && [ "${WATARI_M1_SPIKBD_INPUTS_MEASURED:-}" != 1 ]; } || { echo "ERROR: WATARI_M1_SPIKBD_INPUTS_G2_PROVEN is only for reference 120000000 and bus 8000000, without WATARI_M1_SPIKBD_INPUTS_MEASURED" >&2; exit 2; }
    fi
fi
if [ "$BENCH" = 1 ]; then
    SUFFIX="-bench"; MODEL="${MODEL:-qemu-virt}"
else
    SUFFIX=""; MODEL="${MODEL:-j293}"
fi
[ "$BGR8" = 1 ] && SUFFIX="${SUFFIX}-bgr8"
[ "$RAMDISK" = 1 ] && SUFFIX="${SUFFIX}-ramdisk"
[ "$USBPROBE" = 1 ] && SUFFIX="${SUFFIX}-usbprobe"
[ "$USBHOST" = 1 ] && SUFFIX="${SUFFIX}-usbhost"
[ "$SUSPHY" = 1 ] && SUFFIX="${SUFFIX}-susphy"
[ "$USBG3" = 1 ] && SUFFIX="${SUFFIX}-usbg3"
[ "$LADDER" = 1 ] && SUFFIX="${SUFFIX}-ladder"
[ "$USBBOOT" = 1 ] && SUFFIX="${SUFFIX}-usbboot"
[ "$USBWRITE" = 1 ] && SUFFIX="${SUFFIX}-usbwrite"
[ "$USBHUBS" = 1 ] && SUFFIX="${SUFFIX}-hubs"
[ "$SPIKBD" = 1 ] && SUFFIX="${SUFFIX}-spikbd"
[ "$SPIKBD_G2" = 1 ] && SUFFIX="${SUFFIX}-g2"
[ "$SPIKBD_WORDS" = 1 ] && SUFFIX="${SUFFIX}-words"
[ "$SPIKBD_WIN" = 1 ] && SUFFIX="${SUFFIX}-spikbd-win"
[ "$USBKBD" = 1 ] && SUFFIX="${SUFFIX/-usbboot/-usbkbd}" && SUFFIX="${SUFFIX/-spikbd-win/}"
case "$MODEL" in j293|j293-e4|j293-e1|qemu-virt|qemu-virt-bench) ;; *) echo "ERROR: --model must be j293, j293-e4, j293-e1, qemu-virt or qemu-virt-bench (got '$MODEL')" >&2; exit 2 ;; esac
TAGSUF=""
if [ -n "${WATARI_M1_BUILD_TAG:-}" ]; then
    case "$WATARI_M1_BUILD_TAG" in *[!A-Za-z0-9_-]*) echo "ERROR: WATARI_M1_BUILD_TAG may hold letters, digits, - and _ only" >&2; exit 2 ;; esac
    TAGSUF="-$WATARI_M1_BUILD_TAG"
    echo "NOTE: build tag '$WATARI_M1_BUILD_TAG': for the bench only, build-m1-payload.sh will refuse this firmware. For an M1 bundle, build without a tag from a clean commit" >&2
fi
OUTSUF=""; OUTSUB=""
if [ -n "${WATARI_M1_OUT_NAME:-}" ]; then
    case "$WATARI_M1_OUT_NAME" in *[!A-Za-z0-9_-]*) echo "ERROR: WATARI_M1_OUT_NAME may hold letters, digits, - and _ only" >&2; exit 2 ;; esac
    OUTSUF="-$WATARI_M1_OUT_NAME"; OUTSUB="/$WATARI_M1_OUT_NAME"
    [ ! -e "$WATARI_DATA/build-m1$OUTSUB/WATARI_M1_EFI${SUFFIX}${TAGSUF}.fd" ] || { echo "ERROR: that output already exists under WATARI_M1_OUT_NAME=$WATARI_M1_OUT_NAME" >&2; exit 2; }
fi
mkdir -p "$WATARI_LOGS"

# One build at a time from here on: every worktree shares $WATARI_EDK2 (Conf, BaseTools).
# shellcheck disable=SC1091
source "$HERE/edk2-lock.sh"
watari_edk2_lock "$WATARI_EDK2/Conf"

# HVF/GICv3 patch, idempotent (as build-edk2-watari.sh).
if git -C "$WATARI_EDK2" apply --check "$HERE/edk2-hvf-gicv3.patch" 2>/dev/null; then
    git -C "$WATARI_EDK2" apply "$HERE/edk2-hvf-gicv3.patch"
fi

# EDK2 does not accept spaces in PACKAGES_PATH: link the repository from a path without spaces.
# One link per checkout (a hash of its path): the other build scripts share /tmp/watari-repo, and two worktrees building at
# the same time re-pointed it under each other's feet (a build failed with "No rule to make target" on its own source).
LINK="/tmp/watari-repo-$(printf '%s' "$REPO" | shasum | cut -c1-8)"
if [ "$(readlink "$LINK" 2>/dev/null)" != "$REPO" ]; then rm -f "$LINK"; ln -s "$REPO" "$LINK"; fi

# --- check 1a: the ASL against the acpigen model (before spending minutes in the build) -----------
make -s -C "$REPO/tools/acpigen" build/acpigen >/dev/null
ACPIGEN_BIN="$REPO/tools/acpigen/build/acpigen"
DSDT_ASL="$REPO/edk2-apple/WatariM1Pkg/AcpiTables/Dsdt.asl"
python3 -I "$HERE/check-dsdt-uids.py" "$DSDT_ASL" "$ACPIGEN_BIN" --model j293

# Separate WORKSPACE (OUTPUT_DIRECTORY is Build/WatariM1-AArch64 in both configurations). The FDF
# !include lines resolve from WORKSPACE only, so it holds links to every EDK2 package (but Build, Conf).
export WORKSPACE="$WATARI_LINK/build-m1${SUFFIX}${TAGSUF}${OUTSUF}"
mkdir -p "$WORKSPACE"
for e in "$WATARI_EDK2"/*; do
    n="$(basename "$e")"
    case "$n" in Build|Conf) continue ;; esac
    [ -e "$WORKSPACE/$n" ] || ln -s "$e" "$WORKSPACE/$n"
done
export CONF_PATH="$WATARI_EDK2/Conf"
export PACKAGES_PATH="$WATARI_EDK2:$LINK/edk2-apple"
export WATARI_ACPIGEN="$LINK/tools/acpigen"
export WATARI_SPIHID="$LINK/drivers/spi-hid"    # sources and headers of WatariSpiKbdProbeDxe (compiled from here, not copied)
export PYTHON_COMMAND="${PYTHON_COMMAND:-python3}"
# VirtualRealTimeClockLib starts its clock from the build time (BUILD_EPOCH = $(SOURCE_DATE_EPOCH)).
export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$REPO" log -1 --format=%ct 2>/dev/null || date +%s)}"
cd "$WATARI_EDK2"
set +u; set --
# shellcheck disable=SC1091
source edksetup.sh
set -u
make -C BaseTools -j"$(sysctl -n hw.ncpu)" >/dev/null

DEFS=(-D WATARI_M1_ACPIGEN_MODEL="$MODEL")
if [ "$BENCH" = 1 ]; then
    DEFS+=(-D WATARI_M1_BENCH_PL011=TRUE -D WATARI_M1_ACPIVIEW=TRUE -D WATARI_M1_SHELL_BOOT=TRUE)
fi

[ "$BGR8" = 1 ] && DEFS+=(-D WATARI_FB_REPORT_BGR8=TRUE)
[ "$RAMDISK" = 1 ] && DEFS+=(-D WATARI_M1_BENCH_RAMDISK=TRUE)
[ "$USBPROBE" = 1 ] && DEFS+=(-D WATARI_M1_USBPROBE=TRUE)
[ "$USBHOST" = 1 ] && DEFS+=(-D WATARI_M1_USBHOST=TRUE)
[ "$SUSPHY" = 1 ] && DEFS+=(-D WATARI_M1_USBHOST_SUSPHY=TRUE)
[ "$USBG3" = 1 ] && DEFS+=(-D WATARI_M1_USB=TRUE)
[ "$LADDER" = 1 ] && DEFS+=(-D WATARI_M1_USB_LADDER=TRUE)
[ "$USBBOOT" = 1 ] && DEFS+=(-D WATARI_M1_USBBOOT=TRUE -D WATARI_M1_USB_ORDER="$USB_ORDER" -D WATARI_M1_USB_CID="$WATARI_M1_USB_CID" -D WATARI_M1_USB_CCA="$WATARI_M1_USB_CCA")
[ "$USBHUBS" = 1 ] && DEFS+=(-D WATARI_M1_USB_HUBS=TRUE)
[ "$USBWRITE" = 1 ] && DEFS+=(-D WATARI_M1_USBWRITE=TRUE -D WATARI_M1_USBWRITE_MIB="$USBWRITE_MIB")
[ "$KBD" = 1 ] && DEFS+=(-D WATARI_M1_SPIKBD=TRUE -D WATARI_M1_SPIKBD_REFCLK_HZ="$WATARI_M1_SPIKBD_REFCLK_HZ" -D WATARI_M1_SPIKBD_BUS_HZ="$WATARI_M1_SPIKBD_BUS_HZ")
[ "$SPIKBD_WIN" = 1 ] && DEFS+=(-D WATARI_M1_SPIKBD_WIN=TRUE)
[ "$SPIKBD_G2" = 1 ] && DEFS+=(-D WATARI_M1_SPIKBD_G2=TRUE)
[ "$SPIKBD_WORDS" = 1 ] && DEFS+=(-D WATARI_M1_SPIKBD_WORDS_ALL=TRUE)
# T22 experiments: WATARI_M1_BUILD_PCD="gWatariM1TokenSpaceGuid.PcdWatariRamDiskType=0" (RAM disk as Reserved, NFIT published)
[ -n "${WATARI_M1_BUILD_PCD:-}" ] && DEFS+=(--pcd "$WATARI_M1_BUILD_PCD")

# F-12: EDK2 does not notice changes to the acpigen headers (a path outside PACKAGES_PATH), so the
# platform's modules are rebuilt every time.
OUT="$WORKSPACE/Build/WatariM1-AArch64/${TARGET}_${WATARI_TOOLCHAIN}"
rm -rf "$OUT/AARCH64/WatariM1Pkg"

LOG="${BUILD_LOG:-$WATARI_LOGS/m1-build${SUFFIX}${TAGSUF}${OUTSUF}.log}"
build -a AARCH64 -t "$WATARI_TOOLCHAIN" -b "$TARGET" \
      -p WatariM1Pkg/WatariM1Pkg.dsc -n "$(sysctl -n hw.ncpu)" "${DEFS[@]}" \
      2>&1 | tee "$LOG"

FD="$OUT/FV/WATARI_M1_EFI.fd"
[ -f "$FD" ] || { echo "ERROR: $FD was not produced" >&2; exit 1; }

# --- check 2: module list -----------------------------------------------------------------------
# Every module and library that was built has a directory <package path>/<module>/ under AARCH64.
BUILT="$(cd "$OUT/AARCH64" && find . -name OUTPUT -type d | sed -e 's|^\./||' -e 's|/OUTPUT$||' | sort)"
echo "$BUILT" > "$WORKSPACE/built-modules.txt"
FORBID='VirtNorFlash|QemuFwCfg|FwCfg|Virtio|PciBus|PciHostBridge|PciLib|NvmExpress|QemuRamfb|PL031|Xhci|Usb'
if [ "$BENCH" = 0 ]; then FORBID="$FORBID|PL011"; fi
if [ "$RAMDISK" = 0 ]; then FORBID="$FORBID|WatariM1BenchBootTest"; fi
# watari-usb G1b: the read-only reader is the ONE module allowed to match the unanchored `Usb` pattern, and only in a --usbprobe build;
# every other build must not contain it. (Anything else with Xhci/Usb in its name still fails.)
if [ "$USBPROBE" = 0 ]; then FORBID="$FORBID|WatariUsbProbe"; else BUILT="$(echo "$BUILT" | grep -v 'WatariUsbProbeDxe' || true)"; fi
# watari-usb G2: the same for WatariDwc3HostDxe (its name has no Usb/Xhci, so only the without-flag exclusion is needed).
if [ "$USBHOST" = 0 ]; then FORBID="$FORBID|WatariDwc3Host"; fi
# watari-usb P-4c: the shared helper library of those two test drivers has `Usb` in its name; it is built only because one of them links it.
if [ "$USBPROBE" = 1 ] || [ "$USBHOST" = 1 ]; then BUILT="$(echo "$BUILT" | grep -v 'Library/WatariUsbPlatformLib' || true)"; fi
# watari-usb G3: the USB stack and the read driver exist only in a --usbg3 build, which must really contain them. UsbMassStorageDxe (and
# every other Usb/Xhci module) stays forbidden there too: only the exact directory names below are let through.
G3_MODULES='WatariUsbRoReadDxe NonDiscoverablePciDeviceDxe XhciDxe UsbBusDxe'
STACK_MODULES='NonDiscoverablePciDeviceDxe XhciDxe UsbBusDxe'
if [ "$USBG3" = 0 ] && [ "$USBBOOT" = 0 ]; then
    FORBID="$FORBID|WatariUsbRoRead|NonDiscoverable|UsbBus|WatariDart"
elif [ "$USBG3" = 1 ]; then
    for m in $G3_MODULES; do
        echo "$BUILT" | grep -qE "(^|/)$m(/|\$)" || { echo "ERROR: --usbg3 build does not contain $m" >&2; exit 1; }
    done
    BUILT="$(echo "$BUILT" | grep -vE '/(WatariUsbRoReadDxe|XhciDxe|UsbBusDxe|UefiUsbLib|WatariUsbPlatformLib|WatariUsbDmaBringupLib)$' || true)"
else
    # watari-usb G5 U-33b (G5-FR-3): a --usbboot build carries the same EDK2 stack as G3 but NOT the G3-only read driver (the module-list check
    # in tools/check-m1-usbboot.sh enforces both directions); the stock UsbMassStorageDxe stays forbidden.
    FORBID="$FORBID|WatariUsbRoRead"
    for m in $STACK_MODULES; do
        echo "$BUILT" | grep -qE "(^|/)$m(/|\$)" || { echo "ERROR: --usbboot build does not contain $m" >&2; exit 1; }
    done
    BUILT="$(echo "$BUILT" | grep -vE '/(XhciDxe|UsbBusDxe|UefiUsbLib|WatariUsbPlatformLib|WatariUsbDmaBringupLib)$' || true)"
fi
# watari-spi-kbd K-7/K-19: the keyboard modules exist only in the keyboard flavours; --spikbd-win has the SSDT driver and no probe.
"$HERE/check-m1-spikbd.sh" "$WORKSPACE/built-modules.txt" "$SPIKBD" "$SPIKBD_WIN"
# watari-usb G5 U-33: the guard, the guarded mass-storage driver and the disk classifier exist only in a --usbboot build, which must contain all three;
# the stock UsbMassStorageDxe is in no flavour. Done by tools/check-m1-usbboot.sh (host-tested: tools/test-usbboot-flavour.sh), on the list BEFORE the
# exact names are let through the unanchored `Usb` pattern below.
"$HERE/check-m1-usbboot.sh" "$WORKSPACE/built-modules.txt" "$USBBOOT" "$USBG3" "$USBWRITE"
if [ "$USBWRITE" = 1 ]; then BUILT="$(echo "$BUILT" | grep -vE '(^|/)WatariUsbWriteTest$' || true)"; fi
if [ "$USBBOOT" = 1 ]; then BUILT="$(echo "$BUILT" | grep -vE '(^|/)(WatariUsbDiskGuardDxe|WatariUsbMassStorageDxe|WatariDiskClassifyLib|WatariUsbSsdtDxe|WatariDartDxe)$' || true)"; fi
if echo "$BUILT" | grep -E "$FORBID"; then
    echo "ERROR: forbidden module(s) listed above are part of this build (bench=$BENCH)" >&2
    exit 1
fi
echo "OK: no fw_cfg, virtio, PCI, NOR, PL031$([ "$BENCH" = 0 ] && echo ', PL011') module among the $(echo "$BUILT" | wc -l | tr -d ' ') built modules/libraries"

# watari-usb SUSPHY trial: the manifest flag must match what was compiled (the trial's screen text is in the driver only with the define).
if [ "$USBHOST" = 1 ]; then
    DRV="$(find "$OUT/AARCH64/WatariM1Pkg/Drivers/WatariDwc3HostDxe" -name 'WatariDwc3HostDxe.efi' | head -1)"
    [ -n "$DRV" ] || { echo "ERROR: WatariDwc3HostDxe.efi not found" >&2; exit 1; }
    HAS=0; grep -qa "susphy trial" "$DRV" && HAS=1
    [ "$HAS" = "$SUSPHY" ] || { echo "ERROR: SUSPHY trial code present=$HAS but --usbhost-susphy-trial=$SUSPHY" >&2; exit 1; }
    echo "OK: SUSPHY trial code present=$HAS, as asked"
fi

# watari-usb ladder: the manifest flag must match what was compiled (the result line is in the driver only with the define).
if [ "$USBG3" = 1 ]; then
    DRV="$(find "$OUT/AARCH64/WatariM1Pkg/Drivers/WatariUsbRoReadDxe" -name 'WatariUsbRoReadDxe.efi' | head -1)"
    [ -n "$DRV" ] || { echo "ERROR: WatariUsbRoReadDxe.efi not found" >&2; exit 1; }
    HAS=0; grep -qa "USB: RESULT" "$DRV" && HAS=1
    [ "$HAS" = "$LADDER" ] || { echo "ERROR: ladder code present=$HAS but --usbg3-ladder=$LADDER" >&2; exit 1; }
    echo "OK: ladder code present=$HAS, as asked"
fi

# issue 125: the manifest's usb_order must match what was compiled.
if [ "$USBBOOT" = 1 ]; then
    DRV="$(find "$OUT/AARCH64/WatariM1Pkg/Drivers/WatariDartDxe" -name 'WatariDartDxe.efi' | head -1)"
    [ -n "$DRV" ] || { echo "ERROR: WatariDartDxe.efi not found" >&2; exit 1; }
    case "$USB_ORDER" in uboot) WANT="USB: g5 init order=u-boot" ;; *) WANT="USB: g5 init order=g2" ;; esac
    grep -qa "$WANT" "$DRV" || { echo "ERROR: WatariDartDxe was not built with usb_order=$USB_ORDER" >&2; exit 1; }
    echo "OK: USB init order $USB_ORDER, as asked"
fi

# --- check 1b: the compiled DSDT round trips through iasl -d to the same eight devices -----------
AML="$(find "$OUT/AARCH64/WatariM1Pkg/AcpiTables" -name '*.aml' | head -1)"
[ -n "$AML" ] || { echo "ERROR: no Dsdt.aml built" >&2; exit 1; }
python3 -I "$HERE/check-dsdt-uids.py" "$DSDT_ASL" "$ACPIGEN_BIN" --model j293 --aml "$AML"

# --- check 3: the arm64 Image header --------------------------------------------------------------
FDSIZE="$(stat -f %z "$FD")"
MAGIC="$(xxd -s 0x38 -l 4 -p "$FD")"
ISIZE="$(xxd -s 0x10 -l 8 -e -g 8 "$FD" | awk '{print $2}')"
[ "$MAGIC" = "41524d64" ] || { echo "ERROR: header magic at +0x38 is $MAGIC, expected 41524d64 (ARM\\x64)" >&2; exit 1; }
[ $((16#$ISIZE)) -eq "$FDSIZE" ] || { echo "ERROR: header image_size $((16#$ISIZE)) != FD size $FDSIZE" >&2; exit 1; }
echo "OK: image header: magic ARM\\x64 at +0x38, image_size = FD size = $FDSIZE"

mkdir -p "$WATARI_DATA/build-m1$OUTSUB"
if [ "$RAMDISK" = 1 ]; then
    TESTAPP="$(find "$OUT/AARCH64/WatariM1Pkg/Application/WatariM1BenchBootTest" -name WatariM1BenchBootTest.efi | head -1)"
    [ -n "$TESTAPP" ] || { echo "ERROR: WatariM1BenchBootTest.efi was not built" >&2; exit 1; }
    cp "$TESTAPP" "$WATARI_DATA/build-m1$OUTSUB/WatariM1BenchBootTest${TAGSUF}.efi"
fi
DEST="$WATARI_DATA/build-m1$OUTSUB/WATARI_M1_EFI${SUFFIX}${TAGSUF}.fd"
cp "$FD" "$DEST"
# Build manifest (T16e): the file name and the log carry no model line, so a sidecar records what this firmware is. The bundle script
# (tools/m3a/build-m1-payload.sh) refuses a firmware without it, and a bench/tagged/non-j293 one, unless told otherwise.
{
    echo "model=$MODEL"
    echo "bench=$BENCH"
    echo "ramdisk_standin=$RAMDISK"
    echo "usbprobe=$USBPROBE"
    echo "usbhost=$USBHOST"
    echo "usbhost_susphy_trial=$SUSPHY"
    echo "usbg3=$USBG3"
    echo "usbg3_ladder=$LADDER"
    echo "usbboot=$USBBOOT"
    echo "usbwrite=$USBWRITE"
    echo "usb_hubs=$USBHUBS"
    echo "usbwrite_mib=$([ "$USBWRITE" = 1 ] && echo "$USBWRITE_MIB")"
    echo "usb_order=$([ "$USBBOOT" = 1 ] && echo "$USB_ORDER")"
    echo "usb_cid=$([ "$USBBOOT" = 1 ] && echo "$WATARI_M1_USB_CID")"
    echo "usb_cca=$([ "$USBBOOT" = 1 ] && echo "$WATARI_M1_USB_CCA")"
    echo "usb_inputs=$([ "$USBBOOT" = 1 ] && { [ "${WATARI_M1_USB_INPUTS_DECIDED:-}" = 1 ] && echo decided || echo placeholder; })"
    echo "spikbd=$SPIKBD"
    echo "spikbd_g2=$SPIKBD_G2"
    echo "spikbd_words=$SPIKBD_WORDS"
    echo "spikbd_win=$SPIKBD_WIN"
    echo "usbkbd=$USBKBD"
    echo "spikbd_refclk_hz=$([ "$KBD" = 1 ] && echo "$WATARI_M1_SPIKBD_REFCLK_HZ")"
    echo "spikbd_bus_hz=$([ "$KBD" = 1 ] && echo "$WATARI_M1_SPIKBD_BUS_HZ")"
    echo "spikbd_inputs=$([ "$KBD" = 1 ] && { [ "${WATARI_M1_SPIKBD_INPUTS_MEASURED:-}" = 1 ] && echo measured || { [ "${WATARI_M1_SPIKBD_INPUTS_G2_PROVEN:-}" = 1 ] && echo g2-proven || echo placeholder; }; })"
    echo "bgr8=$BGR8"
    echo "target=$TARGET"
    echo "build_tag=${WATARI_M1_BUILD_TAG:-}"
    echo "build_pcd=${WATARI_M1_BUILD_PCD:-}"
    echo "commit=$(git -C "$REPO" rev-parse HEAD 2>/dev/null || echo unknown)"
    echo "dirty=$([ -n "$(git -C "$REPO" status --porcelain 2>/dev/null)" ] && echo 1 || echo 0)"
    echo "fd_size=$FDSIZE"
    echo "fd_sha256=$(shasum -a 256 "$FD" | cut -d" " -f1)"
} > "$DEST.build.txt"
echo "Output: $FD -> $DEST (manifest $DEST.build.txt)"
ls -l "$DEST"
