#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the M3a hardware-day bundle (PLAN S16, DESIGN 2.5 and 4.2). No network, no downloads, no installs: it uses
# the Homebrew LLVM and the dtc that are already on this Mac. Nothing is written into the repository: sources are
# compiled out of tree (OUT=...) into <dir>/work, the result goes to <dir>/bundle.
#
#   tools/m3a/build-m1-payload.sh [--winram FILE|default|setup-media] [DIR]      DIR defaults to $WATARI_DATA/m3a-payload
#   --fallback-efi NAME=FILE   (T16g, day 4) also copies a DECLARED fallback firmware, NAME = e4 (model j293-e4, the four E cores) or
#                   e1 (model j293-e1, the boot core only), repeatable. Each is checked against its build manifest (model, bgr8 as the main
#                   firmware, no bench / RAM-disk stand-in / PCD, build tag equal to NAME, clean tree, SHA-256) and lands in the bundle as
#                   WATARI_M1_EFI-<NAME>.fd (+ .build.txt), listed in SHA256SUMS; `watari-load.py --edk2 WATARI_M1_EFI-e4.fd` selects it. The
#                   main WATARI_M1_EFI.fd must still pass the plain j293 guard. Build: WATARI_M1_BUILD_TAG=e4 tools/build-edk2-m1.sh --bgr8
#                   --model j293-e4 (and e1). Using one on the M1 needs Marco's OK (docs/procedures/m3a-day4-windows-ramdisk.md, "Fallbacks").
#   --winram FILE   (rung W1, PLAN T23b) also copies the Windows RAM-disk image and its .sha256 sidecar into <bundle>/winram/
#                   (never into the repository). The image is NOT in SHA256SUMS (about 700 MiB; the loader checks the sidecar
#                   itself, `--ramdisk winram/<name>`). `default` = $WATARI_DATA/winram/winram.img, the OLD image (Setup stops at the driver page);
#                   `setup-media` = $WATARI_DATA/winram-day7/winram.img (build-winram-image.sh --setup-media, day 7). In the bundle
#                   both are winram/winram.img.
#                   The copy is verified against the sidecar after copying.
#
# The bundle (everything the host Mac needs, nothing else):
#   wel2-m1.bin          layer, M1 build with the built-in EL1 payload   (rungs L1, L2)
#   wel2-chain.bin       layer, chain build, enters the guest at wel2.guest (rungs L3, L4, L5)
#   m1guest.bin          EL1 test guest G1-G12                           (rungs L3, L4, L5)
#   j293-minimal.dtb/.dts minimal device tree for m1n1's kboot_prepare_dt
#   watari-load.py       host loader (needs the m1n1 proxyclient of the host, never m1n1.setup)
#   ehw2.py              optional read-only inherited-state inventory (docs/procedures/m3a-ehw2-rung.md)
#   ehw3.py              optional read-only USB/DART measurement for gate G1 (tools/m3a/README.md; imports ehw2.py)
#   usb_power.py         read-only PMGR power check of the USB blocks, imported by watari-load.py --usb probe (needs ehw2.py)
#   usbport.py           USB port state before the jump (docs/adr/draft-usb-port-reads.md; imports ehw3.py, ehw2.py; needs Marco's yes)
#   spi_power.py         read-only PMGR power check of the keyboard blocks, watari-load.py --spi probe|poll (needs usb_power.py, ehw2.py)
#   ehw4.py              read-only internal-keyboard measurement for gate G1 and the S1 power check of G1b (docs/procedures/m3a-spikbd-g1-readonly.md;
#                        imports ehw3.py, which imports ehw2.py: all three travel together)
#   idregs.py            read-only ID/feature register dump + decode, rung ID0 (docs/procedures/m3a-monday-runbook.md)
#   hacr_probe.py        HACR_EL2[56] readback probe (writes only HACR_EL2 and restores it), rung HACR0 (docs/procedures/m3a-monday-runbook.md)
#   monday.py            Monday runner (T16i): rung commands, automatic checks, results, gates (docs/procedures/m3a-monday-runbook.md)
#   WATARI_M1_EFI.fd     EDK2 for the M1 (tools/build-edk2-m1.sh), copied from $WATARI_DATA/build-m1 (day 3: rungs D0, D2)
#   fdt_m1_dump          prebuilt universal (arm64 + x86_64) host tool: Apple Silicon or Intel host, no cc needed on it
#   gfdt_dump            prebuilt universal host tool: the guest FDT the layer would build from m1n1's prepared FDT (rung D0)
#   fdt-dump-src/        the sources of both + build.sh (used only if the host has the Command Line Tools)
# BGR8 variant: tools/build-edk2-m1.sh --bgr8 builds WATARI_M1_EFI-bgr8.fd; for a second bundle run this script with
# WATARI_M1_EFI=<that file> and another DIR (it is copied under the name WATARI_M1_EFI.fd; the bundle lands in DIR/bundle).
# Environment: WATARI_M1_EFI=<file> picks another EDK2 image; WATARI_NO_EDK2=1 builds a day-2 bundle without one.
#   winram/<image>, .sha256   only with --winram: the Windows RAM-disk image (outside SHA256SUMS; the loader checks the sidecar)
#   README-m1-payload.md the rung guide
#   SHA256SUMS           the loader refuses to run if these do not match
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
BLOCK=$((32 * 1024 * 1024))

die() { echo "build-m1-payload: $*" >&2; exit 1; }

# The host Mac of the hardware day may be Intel or Apple Silicon, on an older macOS than this one. Without an explicit
# minimum version cc targets this Mac's macOS, and dyld on an older host refuses to start the tool.
HOST_ARCH_FLAGS=(-arch arm64 -arch x86_64 -Xarch_arm64 -mmacosx-version-min=11.0 -Xarch_x86_64 -mmacosx-version-min=10.13)
# Fails unless the Mach-O file $1 has both slices.
check_universal() {
    local a
    a=" $(lipo -archs "$1") " || die "lipo cannot read $1"
    case "$a" in *" x86_64 "*) ;; *) die "$1 has no x86_64 slice (archs:$a)" ;; esac
    case "$a" in *" arm64 "*) ;; *) die "$1 has no arm64 slice (archs:$a)" ;; esac
    echo "  $(basename "$1"): archs$a"
}

DIR=""
WINRAM=""
FALLBACKS=()          # NAME=FILE pairs, NAME in e4 e1
while [ $# -gt 0 ]; do
    case "$1" in
        --winram)
            [ $# -ge 2 ] || die "--winram needs a file (or 'default' or 'setup-media')"
            WINRAM="$2"; shift 2 ;;
        --fallback-efi)
            [ $# -ge 2 ] || die "--fallback-efi needs NAME=FILE (NAME e4 or e1)"
            case "$2" in e4=*|e1=*) ;; *) die "--fallback-efi '$2': expected e4=<file> or e1=<file> (only these two are declared fallbacks)" ;; esac
            for done_fb in ${FALLBACKS[@]+"${FALLBACKS[@]}"}; do
                [ "${done_fb%%=*}" != "${2%%=*}" ] || die "--fallback-efi ${2%%=*} given twice"
            done
            FALLBACKS+=("$2"); shift 2 ;;
        -*) die "unknown option $1" ;;
        *) [ -z "$DIR" ] || die "more than one DIR"; DIR="$1"; shift ;;
    esac
done
WINRAM_KIND="given file"
case "$WINRAM" in
    default|setup-media)
        [ -n "${WATARI_DATA:-}" ] || die "--winram $WINRAM needs WATARI_DATA ('source tools/env.sh')"
        if [ "$WINRAM" = default ]; then
            WINRAM_KIND="default: the old image, Setup stops at the driver page"; WINRAM="$WATARI_DATA/winram/winram.img"
        else
            WINRAM_KIND="setup-media"; WINRAM="$WATARI_DATA/winram-day7/winram.img"
        fi ;;
esac
if [ -n "$WINRAM" ]; then
    [ -f "$WINRAM" ] || die "--winram: $WINRAM is not a file"
    [ -f "$WINRAM.sha256" ] || die "--winram: no sidecar $WINRAM.sha256 (tools/m3a/build-winram-image.sh writes it)"
    WINRAM="$(cd "$(dirname "$WINRAM")" && pwd)/$(basename "$WINRAM")"
    case "$WINRAM" in "$REPO"/*) die "refusing a ramdisk image from inside the repository ($WINRAM)" ;; esac
fi
if [ -z "$DIR" ]; then
    [ -n "${WATARI_DATA:-}" ] || die "no output directory: pass one, or 'source tools/env.sh' to set WATARI_DATA"
    DIR="$WATARI_DATA/m3a-payload"
fi
mkdir -p "$DIR"
DIR="$(cd "$DIR" && pwd)"
case "$DIR/" in "$REPO"/*) die "refusing to build inside the repository ($DIR): the bundle holds binaries" ;; esac

command -v dtc >/dev/null 2>&1 || die "dtc not found (it is installed with QEMU's dependencies: brew list dtc). Nothing is downloaded by this script."
[ -x "$LLVM/clang" ] || die "Homebrew LLVM not found at $LLVM (set LLVM=...)"
command -v ld.lld >/dev/null 2>&1 || export PATH="$LLVM:$PATH"
command -v ld.lld >/dev/null 2>&1 || die "ld.lld not found"
if command -v sha256sum >/dev/null 2>&1; then SHA() { sha256sum "$@"; }; else SHA() { shasum -a 256 "$@"; }; fi

# watari-usb G3: set only by the guard below, when the firmware is a --usbg3 TEST build and WATARI_M1_USBG3_OK=1, or a --usbboot TEST
# build and WATARI_M1_USBBOOT_OK=1 (issue 114: the G5 gate needs wel2.usb=dma): then the chain layer is built as the G3 test build (the only layer that accepts wel2.usb=dma). Every other bundle has the production layer.
LAYER_G3=""
# Hardware-firmware guard (T16e), run before any build so a wrong file fails at once.
if [ "${WATARI_NO_EDK2:-0}" != 1 ]; then
    EFI_SRC="${WATARI_M1_EFI:-${WATARI_DATA:-}/build-m1/WATARI_M1_EFI.fd}"
    [ -f "$EFI_SRC" ] || die "no EDK2 image at $EFI_SRC: run tools/build-edk2-m1.sh first, or set WATARI_M1_EFI=<file>, or WATARI_NO_EDK2=1 for a bundle without it"
    MANIFEST="$EFI_SRC.build.txt"
    # What it checks: the bundle is for the real M1, so the firmware must be the production j293 build:
    # no bench, no RAM-disk stand-in, no build tag, no PCD override, model j293. tools/build-edk2-m1.sh writes
    # <image>.build.txt with exactly that; a name with -bench/-ramdisk/-t<NN>/-vb or a missing or different manifest is refused.
    # WATARI_M1_EFI_ALLOW_BENCH=1 skips the guard (QEMU-bench bundles only, never for hardware).
    if [ "${WATARI_M1_EFI_ALLOW_BENCH:-0}" != 1 ]; then
        EFI_BASE="$(basename "$EFI_SRC")"
        case "$EFI_BASE" in
            *-bench*|*-ramdisk*|*-t[0-9]*|*-vb*|*-e4*|*-qb*|*-qv*|*-nf*)
                die "$EFI_BASE looks like a bench/tagged firmware (name has -bench, -ramdisk, -t<NN>, -vb, -e4, ...): the hardware bundle takes only the plain 'tools/build-edk2-m1.sh [--bgr8]' output (WATARI_M1_EFI_ALLOW_BENCH=1 overrides, bench bundles only)" ;;
        esac
        [ -f "$MANIFEST" ] || die "no build manifest $MANIFEST: this firmware predates the manifest (T16e): rebuild it with tools/build-edk2-m1.sh [--bgr8] as in docs/procedures/m3a-day3-hardware.md G-5 / m3a-day4-windows-ramdisk.md (it writes one), or WATARI_M1_EFI_ALLOW_BENCH=1 for a bench bundle"
        mval() { sed -n "s/^$1=//p" "$MANIFEST" | head -1; }
        [ "$(mval model)" = j293 ] || die "firmware model is '$(mval model)', not j293 ($MANIFEST)"
        [ "$(mval bench)" = 0 ] || die "firmware is a --bench build ($MANIFEST)"
        [ "$(mval ramdisk_standin)" = 0 ] || die "firmware is a --ramdisk bench build ($MANIFEST)"
        # watari-usb G1b: a --usbprobe build (read-only USB reader, WatariUsbProbeDxe) is a TEST firmware: only on the G1b day, only on purpose.
        if [ "$(mval usbprobe)" = 1 ]; then
            [ "${WATARI_M1_USBPROBE_OK:-0}" = 1 ] || die "firmware is a --usbprobe TEST build ($MANIFEST): it is for gate G1b only (docs/procedures/m3a-usb-g1b.md); set WATARI_M1_USBPROBE_OK=1 to bundle it on purpose"
            echo "  NOTE: --usbprobe test firmware (gate G1b: reads the USB windows, never writes)"
        fi
        # watari-usb G2: a --usbhost build (WatariDwc3HostDxe resets the DWC3 and reads the xHCI) is a TEST firmware: only on the G2 day, only on purpose.
        if [ "$(mval usbhost)" = 1 ]; then
            [ "${WATARI_M1_USBHOST_OK:-0}" = 1 ] || die "firmware is a --usbhost TEST build ($MANIFEST): it is for gate G2 only; set WATARI_M1_USBHOST_OK=1 to bundle it on purpose"
            echo "  NOTE: --usbhost test firmware (gate G2: resets the DWC3, reads the xHCI, never writes USBCMD)"
        fi
        # SUSPHY trial: a --usbhost build with ONE extra write (GUSB2PHYCFG.SUSPHY cleared). Its own second switch, only with usbhost=1.
        [ "$(sed -n 's/^usbhost_susphy_trial=//p' "$MANIFEST" | sort -u | awk 'END { print NR }')" -le 1 ] || die "firmware manifest has conflicting usbhost_susphy_trial= lines ($MANIFEST)"
        if [ "$(mval usbhost_susphy_trial)" = 1 ]; then
            [ "${WATARI_M1_USBHOST_SUSPHY_OK:-0}" = 1 ] || die "firmware is a --usbhost-susphy-trial TEST build ($MANIFEST): it makes one more write than G2 (GUSB2PHYCFG.SUSPHY cleared), Marco's go; set WATARI_M1_USBHOST_SUSPHY_OK=1 to bundle it on purpose"
            [ "$(mval usbhost)" = 1 ] || die "firmware manifest says usbhost_susphy_trial=1 without usbhost=1 ($MANIFEST): inconsistent"
            echo "  NOTE: !!! --usbhost-susphy-trial test firmware: after plain G2 only; clears GUSB2PHYCFG.SUSPHY after 10 s of the hold !!!"
        fi
        # watari-usb G3: a --usbg3 build (XhciDxe + WatariUsbRoReadDxe: DART bypass, the controller RUNS, DMA) is a TEST firmware: only on the
        # G3 day, only on purpose; it also switches the chain layer of this bundle to the G3 test build.
        if [ "$(mval usbg3)" = 1 ]; then
            [ "${WATARI_M1_USBG3_OK:-0}" = 1 ] || die "firmware is a --usbg3 TEST build ($MANIFEST): it runs the USB controller with DART bypass (DMA reaches all RAM), gate G3 only, Marco's go; set WATARI_M1_USBG3_OK=1 to bundle it on purpose"
            LAYER_G3=" -DWEL2_USB_G3_TEST=1"
            echo "  NOTE: --usbg3 test firmware (gate G3: DART bypass, xHCI Run/Stop, reads the stick, no write command); the chain layer is the G3 test build"
        fi
        # watari-usb G3 ladder: a --usbg3-ladder build is a G3 firmware that runs several init sequences (controller 1 only).
        if grep -qx 'usbg3_ladder=1' "$MANIFEST"; then
            [ "$(mval usbg3)" = 1 ] && [ "$(mval usbg3_ladder)" = 1 ] || die "firmware manifest says usbg3_ladder=1 without usbg3=1: inconsistent ($MANIFEST)"
            echo "  NOTE: ladder build (--usbg3-ladder: DWC3 init sequences A, B and, only with --usb-phy-host, C which writes the USB2 PHY; loader: --usb dma --gate G3 --usb-ctl 1)"
        fi
        # watari-usb: mval takes the first line, so two different values of the USB fields are refused here. A --usbboot manifest must
        # say usbwrite=0 or usbwrite=1 exactly once: a write-test build with that line removed must not pass as a read-only one.
        for k in usbg3 usbg3_ladder usbboot usbwrite usb_order spikbd spikbd_g2 spikbd_win spikbd_inputs spikbd_refclk_hz spikbd_bus_hz usbkbd usb_hubs; do
            [ "$(sed -n "s/^$k=//p" "$MANIFEST" | sort -u | awk 'END { print NR }')" -le 1 ] || die "firmware manifest has conflicting $k= lines ($MANIFEST)"
        done
        if [ "$(mval usbboot)" = 1 ]; then
            [ "$(grep -c '^usbwrite=' "$MANIFEST")" = 1 ] && grep -qx 'usbwrite=[01]' "$MANIFEST" || die "firmware manifest says usbboot=1 and must have exactly one usbwrite=0 or usbwrite=1 line ($MANIFEST): rebuild with tools/build-edk2-m1.sh --usbboot"
        fi
        if [ "$(mval usb_hubs)" = 1 ]; then
            [ "$(mval usbboot)" = 1 ] || die "firmware manifest says usb_hubs=1 without usbboot=1 ($MANIFEST): inconsistent"
            echo "  NOTE: hubs ALLOWED (usb_hubs=1): the disk guard of this TEST firmware passes over hubs and USB-C billboards; only the tagged disk may be behind them"
        fi
        # The clock-input rule of every run in which Windows drives the keyboard (G4 and G5K): one place to change.
        spikbd_inputs_ok() { [ "$(mval spikbd_inputs)" = measured ] || { [ "$(mval spikbd_inputs)" = g2-proven ] && [ "$(mval spikbd_refclk_hz)" = 120000000 ] && [ "$(mval spikbd_bus_hz)" = 8000000 ]; }; }
        # The combined USB + keyboard firmware (docs/adr/draft-usb-keyboard-combined-run.md, gate G5K): its own switch, both parts, measured
        # clocks, never a write test. usbboot=1 together with spikbd_win=1 exists only as this flavour.
        if [ "$(mval usbkbd)" = 1 ]; then
            [ "$(mval usbboot)" = 1 ] && [ "$(mval spikbd_win)" = 1 ] && [ "$(mval usbwrite)" = 0 ] && [ "$(mval spikbd)" = 0 ] && [ "$(mval spikbd_g2)" = 0 ] ||
                die "firmware manifest says usbkbd=1 needs usbboot=1, spikbd_win=1, usbwrite=0, spikbd=0 and spikbd_g2=0 ($MANIFEST): inconsistent"
            [ "${WATARI_M1_USBKBD_OK:-0}" = 1 ] || die "firmware is a --usbboot-spikbd-win TEST build ($MANIFEST): USB disk and internal keyboard in one Windows run, gate G5K only; set WATARI_M1_USBKBD_OK=1 to bundle it on purpose"
            spikbd_inputs_ok || die "--usbboot-spikbd-win firmware with spikbd_inputs='$(mval spikbd_inputs)' ($MANIFEST): Windows would drive the controller with these clock rates; rebuild with WATARI_M1_SPIKBD_INPUTS_MEASURED=1 (or, for 120000000 / 8000000 only, WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1)"
            LAYER_G3=" -DWEL2_USB_G3_TEST=1"
            if [ "$(mval usb_inputs)" != decided ]; then
                echo "  NOTE: !!! USB SSDT _CID/_CCA are PLACEHOLDERS (manifest usb_inputs='$(mval usb_inputs)', usb_cid='$(mval usb_cid)', usb_cca='$(mval usb_cca)'): Q-3/Q-4 are not decided; a wrong _CCA corrupts DMA silently. Not for an install run. !!!"
            fi
            echo "  NOTE: --usbboot-spikbd-win test firmware (gate G5K: disk guard + keyboard SSDT, ref clock $(mval spikbd_refclk_hz) Hz, bus $(mval spikbd_bus_hz) Hz; the chain layer is the G3 test build; loader: --usb dma --spi poll --gate G5K)"
        elif [ "$(mval usbboot)" = 1 ] && [ "$(mval spikbd_win)" = 1 ]; then
            die "firmware manifest says usbboot=1 and spikbd_win=1 without usbkbd=1 ($MANIFEST): inconsistent"
        fi
        # watari-usb G5 U-33: a --usbboot build (the disk guard and the guarded mass-storage driver) is a TEST firmware: only for the G5 gate, only on purpose.
        # Its manifest (usbboot=1) is copied into the bundle as WATARI_M1_EFI.fd.build.txt; the loader reads that field (U-36: --gate G5 needs usbboot=1).
        # An old manifest without the field counts as usbboot=0.
        if [ "$(mval usbboot)" = 1 ] && [ "$(mval usbkbd)" != 1 ]; then
            [ "${WATARI_M1_USBBOOT_OK:-0}" = 1 ] || die "firmware is a --usbboot TEST build ($MANIFEST): it is for the G5 gate only (it carries the USB disk guard and a mass-storage driver); set WATARI_M1_USBBOOT_OK=1 to bundle it on purpose"
            # Issue 114: the G5 gate runs the loader with --usb dma, which only the G3 test layer accepts; same layer as --usbg3.
            LAYER_G3=" -DWEL2_USB_G3_TEST=1"
            # U-40: _CID/_CCA of the xHCI SSDT are Marco's open decisions (Q-3, Q-4). Not refused (a bench run with placeholders is legitimate), but loud.
            if [ "$(mval usb_inputs)" != decided ]; then
                echo "  NOTE: !!! USB SSDT _CID/_CCA are PLACEHOLDERS (manifest usb_inputs='$(mval usb_inputs)', usb_cid='$(mval usb_cid)', usb_cca='$(mval usb_cca)'): Q-3/Q-4 are not decided; a wrong _CCA corrupts DMA silently. Not for an install run. !!!"
            fi
            echo "  NOTE: --usbboot test firmware (gate G5: USB disk guard + guarded mass storage; manifest usbboot=1); the chain layer is the G3 test build"
        fi
        # watari-usb G5 U-38: a --usbwrite build (WatariUsbWriteTest) WRITES to the scratch partition of the approved disk. It needs its
        # own second switch and only exists together with usbboot=1. With usbboot=1 the field is required (above).
        if [ "$(mval usbwrite)" = 1 ]; then
            [ "${WATARI_M1_USBWRITE_OK:-0}" = 1 ] || die "firmware is a --usbwrite TEST build ($MANIFEST): it WRITES to the USB disk (gate G5a only, Marco's go); set WATARI_M1_USBWRITE_OK=1 to bundle it on purpose"
            [ "$(mval usbboot)" = 1 ] || die "firmware manifest says usbwrite=1 without usbboot=1 ($MANIFEST): inconsistent"
            echo "  NOTE: !!! --usbwrite test firmware (gate G5a): writes $(mval usbwrite_mib) MiB at most (seed chosen at run time) into WATARI-SCRATCH, then halts; it boots nothing !!!"
        fi
        # watari-spi-kbd K-8: a --spikbd build (WatariSpiKbdSsdtDxe + WatariSpiKbdProbeDxe) is a TEST firmware: only on a keyboard gate day, only on purpose.
        # A --spikbd-g2 build also WRITES to the enable pin and SPI3 with unmeasured register rows: it needs its own, second switch.
        if [ "$(mval spikbd)" = 1 ]; then
            [ "${WATARI_M1_SPIKBD_OK:-0}" = 1 ] || die "firmware is a --spikbd TEST build ($MANIFEST): it is for the keyboard gates only (docs/procedures/m3a-spikbd-g1b.md); set WATARI_M1_SPIKBD_OK=1 to bundle it on purpose"
            echo "  NOTE: --spikbd test firmware (gate G1b: reads the keyboard windows, never writes; words=$([ "$(mval spikbd_words)" = 1 ] && echo all || echo pins); clock inputs $(mval spikbd_inputs))"
        fi
        if [ "$(mval spikbd_g2)" = 1 ]; then
            [ "${WATARI_M1_SPIKBD_G2_OK:-0}" = 1 ] || die "firmware is a --spikbd-g2 TEST build ($MANIFEST): it WRITES (enable pin, SPI3) with unmeasured register rows, gate G2 only, Marco's scope decision; set WATARI_M1_SPIKBD_G2_OK=1 to bundle it on purpose"
            echo "  NOTE: --spikbd-g2 test firmware (gate G2: writes the enable pin and SPI3; ref clock $(mval spikbd_refclk_hz) Hz, bus $(mval spikbd_bus_hz) Hz, inputs $(mval spikbd_inputs))"
        fi
        # watari-spi-kbd K-19: a --spikbd-win build (the SSDT driver, no probe) is a TEST firmware for gate G4 only: Windows' driver writes the hardware.
        if [ "$(mval spikbd_win)" = 1 ] && [ "$(mval usbkbd)" != 1 ]; then
            [ "${WATARI_M1_SPIKBD_WIN_OK:-0}" = 1 ] || die "firmware is a --spikbd-win TEST build ($MANIFEST): it shows the keyboard device to Windows, gate G4 only; set WATARI_M1_SPIKBD_WIN_OK=1 to bundle it on purpose"
            [ "$(mval spikbd)" != 1 ] && [ "$(mval spikbd_g2)" != 1 ] || die "firmware manifest says spikbd_win=1 together with spikbd/spikbd_g2=1 ($MANIFEST): inconsistent"
            spikbd_inputs_ok || die "--spikbd-win firmware with spikbd_inputs='$(mval spikbd_inputs)' ($MANIFEST): Windows would drive the controller with these clock rates; rebuild with the G1 A5 values and WATARI_M1_SPIKBD_INPUTS_MEASURED=1 (or, for 120000000 / 8000000 only, WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1)"
            echo "  NOTE: --spikbd-win test firmware (gate G4: SSDT only, no probe driver; Windows' driver is the first to write; ref clock $(mval spikbd_refclk_hz) Hz, bus $(mval spikbd_bus_hz) Hz; loader: --spi poll --gate G4)"
        fi
        [ -z "$(mval build_tag)" ] || die "firmware has a build tag '$(mval build_tag)' ($MANIFEST)"
        [ -z "$(mval build_pcd)" ] || die "firmware was built with WATARI_M1_BUILD_PCD ($MANIFEST)"
        [ "$(mval fd_sha256)" = "$(shasum -a 256 "$EFI_SRC" | cut -d' ' -f1)" ] || die "firmware SHA-256 differs from its manifest: edited, copied from elsewhere or rebuilt since ($MANIFEST)"
        [ "$(mval dirty)" = 0 ] || echo "WARNING: the firmware was built from a dirty tree ($MANIFEST)" >&2
        echo "  guard: model j293, no bench, no ramdisk stand-in, no tag/PCD, bgr8=$(mval bgr8), commit $(mval commit | cut -c1-9)"
    fi
fi

# Declared fallbacks (T16g): the main firmware stays the plain j293 (guard above, no bench override); every fallback is its own model, named
# by its tag, and must be a clean production-shaped build of that model. Nothing else (bench, RAM-disk stand-in, PCD, other tag) passes.
fb_model() { case "$1" in e4) echo j293-e4 ;; e1) echo j293-e1 ;; esac; }
if [ "${#FALLBACKS[@]}" -gt 0 ]; then
    [ "${WATARI_NO_EDK2:-0}" != 1 ] || die "--fallback-efi needs the main EDK2 image (not WATARI_NO_EDK2=1)"
    [ "${WATARI_M1_EFI_ALLOW_BENCH:-0}" != 1 ] || die "--fallback-efi is for hardware bundles: not together with WATARI_M1_EFI_ALLOW_BENCH=1"
    for fb in "${FALLBACKS[@]}"; do
        fbn="${fb%%=*}"; fbf="${fb#*=}"
        [ -f "$fbf" ] || die "--fallback-efi $fbn: $fbf is not a file"
        fbm="$fbf.build.txt"
        [ -f "$fbm" ] || die "--fallback-efi $fbn: no build manifest $fbm (rebuild with WATARI_M1_BUILD_TAG=$fbn tools/build-edk2-m1.sh --bgr8 --model $(fb_model "$fbn"))"
        fval() { sed -n "s/^$1=//p" "$fbm" | head -1; }
        [ "$(fval model)" = "$(fb_model "$fbn")" ] || die "--fallback-efi $fbn: model is '$(fval model)', not $(fb_model "$fbn") ($fbm)"
        [ "$(fval bench)" = 0 ] || die "--fallback-efi $fbn: firmware is a --bench build ($fbm)"
        [ "$(fval ramdisk_standin)" = 0 ] || die "--fallback-efi $fbn: firmware is a --ramdisk bench build ($fbm)"
        [ "$(fval usbprobe)" != 1 ] || die "--fallback-efi $fbn: a --usbprobe test build cannot be a fallback ($fbm)"
        [ "$(fval usbhost_susphy_trial)" != 1 ] || die "--fallback-efi $fbn: a --usbhost-susphy-trial test build cannot be a fallback ($fbm)"
        [ "$(fval usbhost)" != 1 ] || die "--fallback-efi $fbn: a --usbhost test build cannot be a fallback ($fbm)"
        [ "$(fval usbg3)" != 1 ] || die "--fallback-efi $fbn: a --usbg3 test build cannot be a fallback ($fbm)"
        [ "$(fval usbwrite)" != 1 ] || die "--fallback-efi $fbn: a --usbwrite test build cannot be a fallback ($fbm)"
        [ "$(fval usbboot)" != 1 ] || die "--fallback-efi $fbn: a --usbboot test build cannot be a fallback ($fbm)"
        [ "$(fval spikbd)" != 1 ] || die "--fallback-efi $fbn: a --spikbd test build cannot be a fallback ($fbm)"
        [ "$(fval spikbd_g2)" != 1 ] || die "--fallback-efi $fbn: a --spikbd-g2 test build cannot be a fallback ($fbm)"
        [ "$(fval spikbd_win)" != 1 ] || die "--fallback-efi $fbn: a --spikbd-win test build cannot be a fallback ($fbm)"
        [ "$(fval usbkbd)" != 1 ] || die "--fallback-efi $fbn: a --usbboot-spikbd-win test build cannot be a fallback ($fbm)"
        [ "$(fval build_tag)" = "$fbn" ] || die "--fallback-efi $fbn: build tag is '$(fval build_tag)', expected '$fbn' ($fbm)"
        [ -z "$(fval build_pcd)" ] || die "--fallback-efi $fbn: firmware was built with WATARI_M1_BUILD_PCD ($fbm)"
        [ "$(fval bgr8)" = "$(mval bgr8)" ] || die "--fallback-efi $fbn: bgr8=$(fval bgr8) differs from the main firmware's bgr8=$(mval bgr8)"
        [ "$(fval dirty)" = 0 ] || die "--fallback-efi $fbn: built from a dirty tree ($fbm): rebuild from a clean commit"
        [ "$(fval commit)" != unknown ] || die "--fallback-efi $fbn: no commit in the manifest ($fbm)"
        [ "$(fval fd_sha256)" = "$(shasum -a 256 "$fbf" | cut -d' ' -f1)" ] || die "--fallback-efi $fbn: SHA-256 differs from its manifest ($fbm)"
        [ "$(fval commit)" = "$(mval commit)" ] || echo "WARNING: fallback $fbn was built from commit $(fval commit | cut -c1-9), the main firmware from $(mval commit | cut -c1-9)" >&2
        echo "  guard: fallback $fbn: model $(fval model), bgr8=$(fval bgr8), no bench/stand-in/PCD, clean, commit $(fval commit | cut -c1-9)"
    done
fi

OUT="$DIR/bundle"
# make cannot handle spaces in paths (the data disk is "Arthur Fonzarelli"): when DIR has one, the work tree goes
# to a space-free temp dir (removed on exit); only the finished bundle is written under DIR (the shell quotes it).
case "$DIR" in
    *[[:space:]]*)
        WORK="$(mktemp -d /tmp/watari-m3a-work.XXXXXX)"
        trap 'rm -rf "$WORK"' EXIT
        ;;
    *)
        WORK="$DIR/work"
        ;;
esac
rm -rf "$OUT"
mkdir -p "$WORK" "$OUT"

echo "== layer, M1 build (non-chain) =="
make -s -C "$REPO/el2/boot" OUT="$WORK/m1" "$WORK/m1/wel2.bin"
echo "== layer, chain build =="
rm -rf "$WORK/chain"            # objects do not depend on XFLAGS: never reuse a G3 build for a production bundle or the reverse
make -s -C "$REPO/el2/boot" OUT="$WORK/chain" XFLAGS="-DWEL2_CHAIN=1$LAYER_G3" PAYLOAD_OBJS= "$WORK/chain/wel2.bin"
echo "== EL1 test guest =="
make -s -C "$REPO/el2/guest" OUT="$WORK/guest" "$WORK/guest/m1guest.bin"

cp "$WORK/m1/wel2.bin" "$OUT/wel2-m1.bin"
cp "$WORK/chain/wel2.bin" "$OUT/wel2-chain.bin"
cp "$WORK/guest/m1guest.bin" "$OUT/m1guest.bin"

EFI_NAME="WATARI_M1_EFI.fd"
if [ "${WATARI_NO_EDK2:-0}" != 1 ]; then
    EFI_SRC="${WATARI_M1_EFI:-${WATARI_DATA:-}/build-m1/$EFI_NAME}"
    [ -f "$EFI_SRC" ] || die "no EDK2 image at $EFI_SRC: run tools/build-edk2-m1.sh first, or set WATARI_M1_EFI=<file>, or WATARI_NO_EDK2=1 for a bundle without it"
    echo "== EDK2 image: $EFI_SRC =="
    [ -f "$MANIFEST" ] && cp "$MANIFEST" "$OUT/$EFI_NAME.build.txt"
    cp "$EFI_SRC" "$OUT/$EFI_NAME"
    for fb in ${FALLBACKS[@]+"${FALLBACKS[@]}"}; do
        fbn="${fb%%=*}"; fbf="${fb#*=}"
        echo "== declared fallback EDK2 image $fbn: $fbf -> WATARI_M1_EFI-$fbn.fd =="
        cp "$fbf.build.txt" "$OUT/WATARI_M1_EFI-$fbn.fd.build.txt"
        cp "$fbf" "$OUT/WATARI_M1_EFI-$fbn.fd"
    done
fi

echo "== device tree =="
dtc -q -I dts -O dtb -o "$OUT/j293-minimal.dtb" "$HERE/j293-minimal.dts"
cp "$HERE/j293-minimal.dts" "$OUT/"
# round trip: the DTB must decompile
dtc -q -I dtb -O dts "$OUT/j293-minimal.dtb" >/dev/null || die "DTB round trip failed"

echo "== image header checks (arm64 Image: magic at 0x38, image_size at 16) =="
check_image() {
    python3 -I - "$1" "$BLOCK" <<'PYEOF'
import struct, sys
path, block = sys.argv[1], int(sys.argv[2])
d = open(path, "rb").read()
if len(d) < 64 or d[0x38:0x3c] != b"ARM\x64":
    sys.exit(f"{path}: no arm64 Image magic at 0x38")
text_off, image_size = struct.unpack_from("<QQ", d, 8)
if len(d) > block:
    sys.exit(f"{path}: file is {len(d)} bytes, larger than the 32 MB block")
if image_size > block:
    sys.exit(f"{path}: header image_size {image_size:#x} larger than the 32 MB block")
if image_size < len(d):
    sys.exit(f"{path}: header image_size {image_size:#x} smaller than the file ({len(d)})")
print(f"  {path.rsplit('/',1)[-1]}: {len(d)} bytes, text_offset {text_off:#x}, image_size {image_size:#x}")
PYEOF
}
check_image "$OUT/wel2-m1.bin"
check_image "$OUT/wel2-chain.bin"
check_image "$OUT/m1guest.bin"
[ -f "$OUT/$EFI_NAME" ] && check_image "$OUT/$EFI_NAME"
for fb in ${FALLBACKS[@]+"${FALLBACKS[@]}"}; do check_image "$OUT/WATARI_M1_EFI-${fb%%=*}.fd"; done

echo "== fdt_m1_dump: parse the DTB with the layer's own parser =="
SRC="$OUT/fdt-dump-src"
mkdir -p "$SRC"
cp "$REPO/tools/m3a/fdt_m1_dump.c" "$REPO/el2/boot/fdt.c" "$REPO/el2/boot/fdt.h" "$REPO/el2/boot/fdt_m1.c" \
   "$REPO/el2/boot/fdt_m1.h" "$REPO/el2/boot/boot.h" "$REPO/el2/vgic/fb.c" "$REPO/el2/vgic/font5x7.h" \
   "$REPO/el2/vgic/ram_map.c" "$SRC/"
# gfdt_dump (E14): the guest-FDT builder (E5) and the range arithmetic of the layer, compiled for the host
cp "$REPO/tools/m3a/gfdt_dump.c" "$REPO/el2/vgic/fdt_build.c" "$REPO/el2/vgic/maps.c" "$REPO/el2/vgic/pt.c" "$SRC/"
# every layer header (boot.h pulls several in; the list changes with the layer)
cp "$REPO"/el2/include/*.h "$SRC/"

cat > "$SRC/build.sh" <<'EOF'
#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds fdt_m1_dump and gfdt_dump with the host's own cc (macOS: Command Line Tools are enough; Linux: a C compiler and
# the libc headers). Usage: build.sh [DIR]. Without DIR the output stays in this folder. With DIR (a Linux host: outside
# the bundle) the tools go there, with SOURCES.sha256, the record of the sources they were built from.
set -e
out=
if [ "$#" -gt 0 ]; then mkdir -p "$1"; out="$(cd "$1" && pwd)"; fi
cd "$(dirname "$0")"
command -v cc >/dev/null 2>&1 || { echo "ERROR: no C compiler (cc) on this host: the dump tools were not built" >&2; exit 1; }
[ -z "$out" ] || rm -f "$out/SOURCES.sha256"
dest="${out:-$(pwd)}"
cc -std=c11 -O1 -I. fdt_m1_dump.c fdt_m1.c fdt.c fb.c ram_map.c -o "$dest/fdt_m1_dump"
cc -std=c11 -O1 -I. gfdt_dump.c fdt_m1.c fdt.c fb.c ram_map.c fdt_build.c maps.c pt.c -o "$dest/gfdt_dump"
if [ -n "$out" ]; then
    { sha256sum *.c *.h build.sh && (cd "$out" && sha256sum fdt_m1_dump gfdt_dump); } > "$out/SOURCES.sha256"
fi
echo "built $dest/fdt_m1_dump and $dest/gfdt_dump"
EOF
chmod +x "$SRC/build.sh"
DUMP_SRCS="fdt_m1_dump.c fdt_m1.c fdt.c fb.c ram_map.c"
GFDT_SRCS="gfdt_dump.c fdt_m1.c fdt.c fb.c ram_map.c fdt_build.c maps.c pt.c"
(cd "$SRC" && cc -std=c11 -Wall -Wextra -O1 -I. $DUMP_SRCS -o "$WORK/fdt_m1_dump") \
    || die "fdt_m1_dump does not build from the bundle sources"
(cd "$SRC" && cc -std=c11 -Wall -Wextra -O1 -I. $GFDT_SRCS -o "$WORK/gfdt_dump") \
    || die "gfdt_dump does not build from the bundle sources"
(cd "$SRC" && cc "${HOST_ARCH_FLAGS[@]}" -std=c11 -O1 -I. $GFDT_SRCS -o "$OUT/gfdt_dump") \
    || die "prebuilt gfdt_dump (universal) does not build"
chmod 755 "$OUT/gfdt_dump"
check_universal "$OUT/gfdt_dump"
"$WORK/fdt_m1_dump" "$OUT/j293-minimal.dtb" > "$WORK/dtb-dump.txt"
# prebuilt for the host (universal macOS binary): the host never has to run cc (the cc shim can open the CLT installer)
(cd "$SRC" && cc "${HOST_ARCH_FLAGS[@]}" -std=c11 -O1 -I. $DUMP_SRCS -o "$OUT/fdt_m1_dump") \
    || die "prebuilt fdt_m1_dump (universal) does not build"
chmod 755 "$OUT/fdt_m1_dump"
check_universal "$OUT/fdt_m1_dump"
grep -q '^platform m1' "$WORK/dtb-dump.txt" || die "the DTB is not recognised as an M1 tree"
[ "$(grep -c '^cpu [0-9]' "$WORK/dtb-dump.txt")" = 8 ] || die "the DTB does not give 8 cpus"
grep -q '^aic 0 base=0x23b100000' "$WORK/dtb-dump.txt" || die "AIC missing"
grep -q '^uart s5l base=0x235200000' "$WORK/dtb-dump.txt" || die "UART missing"
grep -q '^wdt base=0x23d2b0000' "$WORK/dtb-dump.txt" || die "WDT missing"
sed 's/^/  /' "$WORK/dtb-dump.txt"

echo "== gfdt_dump: the guest FDT of the minimal DTB, with the layer's placement rule =="
"$WORK/gfdt_dump" "$OUT/j293-minimal.dtb" --layer 0x800000000 --entry 0x840000000 --image-size 0x300000 > "$WORK/gfdt-dump.txt" \
    || die "gfdt_dump refuses the minimal DTB"
grep -q '^  intc@f00000000:' "$WORK/gfdt-dump.txt" || die "gfdt_dump: the GIC node is missing"
if grep -qi 'apple\|serial-number\|mac-address\|seed' "$WORK/gfdt-dump.txt"; then die "gfdt_dump output carries an Apple or identifying string"; fi
sed -n '1,3p' "$WORK/gfdt-dump.txt" | sed 's/^/  /'

cp "$HERE/watari-load.py" "$OUT/"
cp "$HERE/ehw2.py" "$OUT/"
cp "$HERE/ehw3.py" "$OUT/"
cp "$HERE/ehw4.py" "$OUT/"
cp "$HERE/usb_power.py" "$OUT/"
cp "$HERE/usbport.py" "$OUT/"
cp "$HERE/spi_power.py" "$OUT/"
cp "$HERE/idregs.py" "$OUT/"
cp "$HERE/hacr_probe.py" "$OUT/"
cp "$HERE/monday.py" "$OUT/"
cp "$HERE/README-m1-payload.md" "$OUT/"

if [ -n "$WINRAM" ]; then
    echo "== Windows RAM-disk image ($WINRAM_KIND): $WINRAM sha256 $(cut -c1-16 "$WINRAM.sha256") (copied into the bundle folder only, outside SHA256SUMS) =="
    mkdir -p "$OUT/winram"
    WNAME="$(basename "$WINRAM")"
    cp "$WINRAM" "$OUT/winram/$WNAME"
    cp "$WINRAM.sha256" "$OUT/winram/$WNAME.sha256"
    ( cd "$OUT/winram" && SHA -c "$WNAME.sha256" ) || die "the copied image does not match its sidecar"
    [ -f "$WINRAM.manifest.txt" ] && cp "$WINRAM.manifest.txt" "$OUT/winram/$WNAME.manifest.txt"
fi

echo "== SHA256SUMS =="
( cd "$OUT" && find . -type f ! -name SHA256SUMS ! -path './winram/*' | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do SHA "$f"; done > SHA256SUMS )
cat "$OUT/SHA256SUMS"

cat <<EOF

Bundle ready: $OUT
Manual steps for the hardware day (docs/procedures/m3a-day2-hardware.md, README-m1-payload.md):
  1. Copy the bundle folder to the host Mac into a temp folder inside ~/WatariBoot-host/ (zero footprint).
  2. The m1n1 checkout of day 1 must be there; point the loader at it: --m1n1 <m1n1>/proxyclient or env M1N1_DIR.
  3. fdt_m1_dump and gfdt_dump are prebuilt (arm64 + x86_64) in the bundle; never run cc on the host without the Command Line Tools.
  4. python3 watari-load.py --rung L0 --dry-run first; then L1 ... L5, one rung at a time.
     Day 3 (EDK2): --rung D0 --edk2 WATARI_M1_EFI.fd (prepares, previews the guest FDT with gfdt_dump, no jump), then
     --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --go (docs/design/watari-edk2-m1/PLAN.md T13 H2-H8).
     Windows rung (W1, only if built with --winram): --rung D0 --edk2 WATARI_M1_EFI.fd --ramdisk winram/<image> (preview), the rate
     test first: --ramdisk-test 64 (docs/design/watari-winram/PLAN.md T23, README-m1-payload.md "Windows rung").
  5. Afterwards remove the bundle folder.
EOF
