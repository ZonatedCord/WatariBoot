#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build a bootable Windows 11 ARM64 USB disk image (task U-30/U-31): a blank file, then Windows PE from our ISO
# applies install.wim to it in QEMU/HVF. Windows Setup is never run on the disk. No network, no downloads.
# Usage: tools/usb-install/make-image.sh [--iso FILE] [--out FILE]
# Exit: 0 image built, 1 refused or failed, 2 usage.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}"
# SHA-256 of the ISO this recipe was tested with (same value as $WATARI_DATA/iso/SHA256.txt).
ISO_SHA256=de651996af788d7f55b8d11bfa45d5b20e22013687ea2c37f3325a8cd4d7c5e5
ISO="$DATA/iso/Windows11_Client_arm64_it-it_26300_9457.iso"
OUT="$DATA/usb-image/win11-usb.img"

die() { echo "make-image: $*" >&2; exit 1; }
while [ $# -gt 0 ]; do
    case "$1" in
        --iso) [ $# -ge 2 ] || exit 2; ISO="$2"; shift ;;
        --out) [ $# -ge 2 ] || exit 2; OUT="$2"; shift ;;
        *) echo "usage: make-image.sh [--iso FILE] [--out FILE]" >&2; exit 2 ;;
    esac
    shift
done

# Refusals first: they need nothing but the arguments.
case "$OUT" in /dev|/dev/*) die "refusing a /dev path as output: $OUT" ;; esac
case "$(python3 -I -c 'import os,sys; print(os.path.realpath(sys.argv[1]))' "$OUT")" in
    /dev|/dev/*) die "refusing an output that resolves to /dev: $OUT" ;;
esac
[ ! -e "$OUT" ] && [ ! -L "$OUT" ] || die "output exists, not overwriting: $OUT"
[ ! -e "$OUT.manifest.txt" ] || die "manifest exists, not overwriting: $OUT.manifest.txt"
[ -f "$ISO" ] || die "no such ISO: $ISO"
echo "checking the ISO SHA-256 (about a minute)"
GOT="$(shasum -a 256 "$ISO" | cut -d' ' -f1)"
[ "$GOT" = "$ISO_SHA256" ] || die "ISO SHA-256 mismatch: got $GOT, want $ISO_SHA256"

exec python3 -I "$HERE/usbimage.py" build --iso "$ISO" --iso-sha256 "$GOT" --out "$OUT"
