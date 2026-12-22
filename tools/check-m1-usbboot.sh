#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-usb G5 U-33: module-list check of the --usbboot flavour of tools/build-edk2-m1.sh.
#   tools/check-m1-usbboot.sh <built-modules.txt> <0|1> [<0|1: the build is --usbg3> [<0|1: --usbwrite>]]
# <built-modules.txt> has one built module/library directory per line (as written by the build script);
# 1 = the build is a --usbboot build (U-40: its module set includes WatariUsbSsdtDxe). Rules:
#   - the stock UsbMassStorageDxe is in NO flavour (G5-ARCHITECTURE section 3: forbidden in every flavour);
#   - a --usbboot build contains WatariUsbDiskGuardDxe, WatariUsbMassStorageDxe, WatariDiskClassifyLib and WatariUsbSsdtDxe;
#   - every other build (production included) contains none of the four: production + the usbboot modules is refused.
#   - U-33b: a --usbboot build also contains the EDK2 USB stack (NonDiscoverablePciDeviceDxe, XhciDxe, UsbBusDxe) and NOT the G3-only WatariUsbRoReadDxe;
#     a build that is neither --usbboot nor --usbg3 (3rd argument, default 0) contains none of the stack modules nor WatariUsbRoReadDxe.
#   - G5-FR-7: a --usbboot build also contains WatariDartDxe (DART bypass + DWC3 host init + xHCI registration; no other build has it) and
#     WatariUsbDmaBringupLib, the library it shares with the G3 WatariUsbRoReadDxe: required in --usbboot and --usbg3, absent in every other build.
#   - U-38: WatariUsbWriteTest is in a --usbwrite build (which must also be --usbboot) and in NO other, the plain --usbboot flavour included.
# Exit 0 = ok, 1 = refused (reason on stderr), 2 = usage.
set -u
[ $# -ge 2 ] && [ $# -le 4 ] && [ -f "$1" ] || { echo "usage: $0 <built-modules.txt> <0|1>" >&2; exit 2; }
case "$2" in 0|1) ;; *) echo "usage: $0 <built-modules.txt> <0|1>" >&2; exit 2 ;; esac
G3="${3:-0}"; case "$G3" in 0|1) ;; *) echo "usage: $0 <built-modules.txt> <0|1> [<0|1>]" >&2; exit 2 ;; esac
WR="${4:-0}"; case "$WR" in 0|1) ;; *) echo "usage: $0 <built-modules.txt> <0|1> [<0|1> [<0|1>]]" >&2; exit 2 ;; esac
LIST="$1"; FLAG="$2"; RC=0
has() { grep -qE "(^|/)$1\$" "$LIST"; }
if has UsbMassStorageDxe; then echo "ERROR: the stock UsbMassStorageDxe is part of this build: no flavour may carry it" >&2; RC=1; fi
for m in WatariUsbDiskGuardDxe WatariUsbMassStorageDxe WatariDiskClassifyLib WatariUsbSsdtDxe WatariDartDxe; do
    if [ "$FLAG" = 1 ]; then
        has "$m" || { echo "ERROR: --usbboot build does not contain $m" >&2; RC=1; }
    else
        has "$m" && { echo "ERROR: $m is part of a build without --usbboot (usbboot=0): the guard flavour must not leak into another build" >&2; RC=1; }
    fi
done
for m in NonDiscoverablePciDeviceDxe XhciDxe UsbBusDxe; do
    if [ "$FLAG" = 1 ]; then
        has "$m" || { echo "ERROR: --usbboot build does not contain the USB stack module $m" >&2; RC=1; }
    elif [ "$G3" = 0 ]; then
        has "$m" && { echo "ERROR: USB stack module $m is part of a build that is neither --usbboot nor --usbg3" >&2; RC=1; }
    fi
done
if [ "$FLAG" = 1 ] || [ "$G3" = 1 ]; then
    has WatariUsbDmaBringupLib || { echo "ERROR: a --usbboot/--usbg3 build does not contain WatariUsbDmaBringupLib" >&2; RC=1; }
else
    has WatariUsbDmaBringupLib && { echo "ERROR: WatariUsbDmaBringupLib is part of a build that is neither --usbboot nor --usbg3" >&2; RC=1; }
fi
if [ "$FLAG" = 1 ] || [ "$G3" = 0 ]; then
    has WatariUsbRoReadDxe && { echo "ERROR: the G3-only WatariUsbRoReadDxe is part of a build that is not --usbg3" >&2; RC=1; }
fi
if [ "$WR" = 1 ]; then
    [ "$FLAG" = 1 ] || { echo "ERROR: --usbwrite without --usbboot" >&2; RC=1; }
    has WatariUsbWriteTest || { echo "ERROR: --usbwrite build does not contain WatariUsbWriteTest" >&2; RC=1; }
else
    has WatariUsbWriteTest && { echo "ERROR: WatariUsbWriteTest (it writes to the disk) is part of a build without --usbwrite" >&2; RC=1; }
fi
[ "$RC" = 0 ] && echo "OK: usbboot=$FLAG module list (stock UsbMassStorageDxe absent$([ "$FLAG" = 1 ] && echo ", guard + guarded mass storage + classifier + ssdt + dart bring-up + USB stack present"))"
exit "$RC"
