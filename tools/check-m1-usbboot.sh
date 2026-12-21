#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-usb G5 U-33: module-list check of the --usbboot flavour of tools/build-edk2-m1.sh.
#   tools/check-m1-usbboot.sh <built-modules.txt> <0|1>
# <built-modules.txt> has one built module/library directory per line (as written by the build script);
# 1 = the build is a --usbboot build (U-40: its module set includes WatariUsbSsdtDxe). Rules:
#   - the stock UsbMassStorageDxe is in NO flavour (G5-ARCHITECTURE section 3: forbidden in every flavour);
#   - a --usbboot build contains WatariUsbDiskGuardDxe, WatariUsbMassStorageDxe, WatariDiskClassifyLib and WatariUsbSsdtDxe;
#   - every other build (production included) contains none of the four: production + the usbboot modules is refused.
# Exit 0 = ok, 1 = refused (reason on stderr), 2 = usage.
set -u
[ $# -eq 2 ] && [ -f "$1" ] || { echo "usage: $0 <built-modules.txt> <0|1>" >&2; exit 2; }
case "$2" in 0|1) ;; *) echo "usage: $0 <built-modules.txt> <0|1>" >&2; exit 2 ;; esac
LIST="$1"; FLAG="$2"; RC=0
has() { grep -qE "(^|/)$1\$" "$LIST"; }
if has UsbMassStorageDxe; then echo "ERROR: the stock UsbMassStorageDxe is part of this build: no flavour may carry it" >&2; RC=1; fi
for m in WatariUsbDiskGuardDxe WatariUsbMassStorageDxe WatariDiskClassifyLib WatariUsbSsdtDxe; do
    if [ "$FLAG" = 1 ]; then
        has "$m" || { echo "ERROR: --usbboot build does not contain $m" >&2; RC=1; }
    else
        has "$m" && { echo "ERROR: $m is part of a build without --usbboot (usbboot=0): the guard flavour must not leak into another build" >&2; RC=1; }
    fi
done
[ "$RC" = 0 ] && echo "OK: usbboot=$FLAG module list (stock UsbMassStorageDxe absent$([ "$FLAG" = 1 ] && echo ", guard + guarded mass storage + classifier + ssdt present"))"
exit "$RC"
