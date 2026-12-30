#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# K-14 (docs/design/watari-spi-kbd/TASKS.md): put the WatariSpiHid driver folder, load.cmd (drvload) and the
# answer file that runs it in the windowsPE pass onto a COPY of the winram image, so that
# Windows PE / Setup loads our keyboard driver. The original image is only read. macOS built-ins only (hdiutil,
# diskutil, cp, shasum): nothing is installed. Details: tools/spi-kbd/README.md.
set -euo pipefail

usage() {
    cat <<USAGE
Usage: $0 --driver DIR --out DIR [--image IMG] [--bcd FILE] [--force] [--dry-run]
  --driver DIR  driver package folder: WatariSpiHid.sys, .inf, .cer, watarispihid.cat and WatariVhfChild.inf (the build output, K-13)
  --out DIR     output folder (new or empty; must be under \$WATARI_DATA, e.g. \$WATARI_DATA/setup-media-n8/)
  --image IMG   winram image to COPY (default: \$WATARI_DATA/winram/winram.img); it is never modified
  --bcd FILE    a BCD store you edited inside the build VM (testsigning on); replaces \efi\microsoft\boot\bcd on the copy
  --force       reuse a non-empty output folder (existing files are overwritten)
  --dry-run     check the inputs and print the plan; write nothing
Output: <out>/winram-spihid.img (+ .sha256), <out>/WatariSpiHid-unattend-fragment.xml, <out>/bcd-from-image/,
        <out>/load.cmd, <out>/NEXT-STEPS.txt
USAGE
}

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "$HERE/../.." && pwd -P)"
# shellcheck source=../env.sh
source "$HERE/../env.sh"

DRIVER=""; OUT=""; IMAGE="$WATARI_DATA/winram/winram.img"; BCD=""; FORCE=0; DRY=0
while [ $# -gt 0 ]; do
    case "$1" in
        --driver) DRIVER="${2:?}"; shift 2 ;;
        --out) OUT="${2:?}"; shift 2 ;;
        --image) IMAGE="${2:?}"; shift 2 ;;
        --bcd) BCD="${2:?}"; shift 2 ;;
        --force) FORCE=1; shift ;;
        --dry-run) DRY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
die() { echo "ERROR: $*" >&2; exit 1; }
[ -n "$DRIVER" ] && [ -n "$OUT" ] || { usage >&2; exit 2; }

# ---- inputs ----------------------------------------------------------------------------------------------------
[ -d "$DRIVER" ] || die "driver folder not found: $DRIVER"
DRIVER="$(cd "$DRIVER" && pwd -P)"
# The whole package by name (load.cmd names the .inf), each file there and not empty.
PKG_FILES="WatariSpiHid.sys WatariSpiHid.inf watarispihid.cat WatariSpiHid.cer WatariVhfChild.inf"
missing=""
for f in $PKG_FILES; do
    [ -s "$DRIVER/$f" ] || missing="$missing $f"
done
[ -z "$missing" ] || die "driver folder $DRIVER lacks or has empty:$missing (the output of drivers/windows/WatariSpiHid/build-pe.cmd)"
[ -f "$IMAGE" ] || die "winram image not found: $IMAGE (tools/m3a/build-winram-image.sh)"
IMAGE="$(cd "$(dirname "$IMAGE")" && pwd -P)/$(basename "$IMAGE")"
if [ -n "$BCD" ]; then [ -f "$BCD" ] || die "--bcd file not found: $BCD"; fi
# Validate --out lexically BEFORE creating anything (no symlink or ".." tricks, nothing is made outside the data folder).
case "$OUT" in /*) ;; *) OUT="$PWD/$OUT" ;; esac
OUT="${OUT%/}"
case "/$OUT/" in */../*|*/./*) die "--out must not contain . or .. components" ;; esac
case "$OUT/" in "$WATARI_DATA"/*) ;; *) die "--out must be under \$WATARI_DATA ($WATARI_DATA)" ;; esac
[ "$OUT" != "$WATARI_DATA" ] || die "--out must not be \$WATARI_DATA itself"
case "$(basename "$OUT")" in setup-media*) ;; *) die "the last component of --out must start with 'setup-media' (e.g. \$WATARI_DATA/setup-media-n8)" ;; esac
case "$OUT/" in "$REPO_ROOT"/*) die "refusing output inside the repo (Microsoft files must never land there)" ;; esac
[ "$OUT/" != "$(dirname "$IMAGE")/" ] || die "--out is the folder of the original image; use a separate folder"
COPY="$OUT/winram-spihid.img"
[ "$IMAGE" != "$COPY" ] || die "--image is the output copy path; use the original image"
if [ "$DRY" != 1 ]; then
    mkdir -p "$OUT"; OUT="$(cd "$OUT" && pwd -P)"; COPY="$OUT/winram-spihid.img"
    case "$OUT/" in "$WATARI_DATA"/*) ;; *) die "--out resolves outside \$WATARI_DATA" ;; esac
    if [ -n "$(ls -A "$OUT" 2>/dev/null)" ] && [ "$FORCE" != 1 ]; then die "$OUT is not empty (use --force)"; fi
fi

DRVNAME="WatariSpiHid"
DRVDIR_ON_IMG="watari-drivers/$DRVNAME"

echo "driver : $DRIVER ($(find "$DRIVER" -maxdepth 1 -type f | wc -l | tr -d ' ') files)"
echo "image  : $IMAGE (read only; copied to $COPY)"
echo "out    : $OUT"
if [ "$DRY" = 1 ]; then
    echo "dry-run: would copy the image, add \\$DRVDIR_ON_IMG\\, load.cmd and \\autounattend.xml to the copy, write the fragment and BCD copies"
    exit 0
fi

# ---- the answer-file fragment and the load script (text we write ourselves) --------------------------------------
# The answer file runs load.cmd in the windowsPE pass: drvload, then the device state on the screen (on the M1 the
# screen is the only channel). The drive letter of the RAM disk is not known in advance, so it is searched.
mkfrag() {  # no arguments; prints the windowsPE fragment
    echo '<settings pass="windowsPE">'
    echo '  <component name="Microsoft-Windows-Setup" processorArchitecture="arm64"'
    echo '             publicKeyToken="31bf3856ad364e35" language="neutral" versionScope="nonSxS"'
    echo '             xmlns:wcm="http://schemas.microsoft.com/WMIConfig/2002/State">'
    echo '    <RunSynchronous>'
    echo '      <RunSynchronousCommand wcm:action="add">'
    echo '        <Order>1</Order>'
    echo "        <Path>cmd /c for %d in (C D E F G H) do @if exist %d:\\watari-drivers\\load.cmd call %d:\\watari-drivers\\load.cmd</Path>"
    echo '      </RunSynchronousCommand>'
    echo '    </RunSynchronous>'
    echo '  </component>'
    echo '</settings>'
}
mkload() {  # the script Windows PE runs; CRLF line ends
    cat <<LOADEOF | sed 's/$/\r/'
@echo off
rem SPDX-License-Identifier: MIT
title Watari keyboard driver
set D=%~dp0$DRVNAME
echo WATARI: loading $DRVNAME from %D%
drvload "%D%\\$DRVNAME.inf"
echo WATARI: drvload exit %errorlevel%
ping -n 5 127.0.0.1 >nul
drvload "%D%\\WatariVhfChild.inf"
echo WATARI: virtual keyboard driver exit %errorlevel%
echo WATARI: the next window reports the device and stays open: type on the internal keyboard there.
ping -n 5 127.0.0.1 >nul
start "Watari: type here" cmd /k "pnputil /enum-devices /deviceid ACPI\\WBHI0001 & echo WATARI type here"
LOADEOF
}

# ---- copy the image, mount the copy ------------------------------------------------------------------------------
cp -f "$IMAGE" "$COPY"
IMG_DEV=""; MNT="$(mktemp -d "${TMPDIR:-/tmp}/setupmedia.XXXXXX")"
cleanup() {
    set +e
    if [ -n "$IMG_DEV" ]; then diskutil unmount "$MNT" >/dev/null 2>&1; hdiutil detach "$IMG_DEV" -force -quiet 2>/dev/null; fi
    rmdir "$MNT" 2>/dev/null
}
trap cleanup EXIT; trap 'exit 130' INT; trap 'exit 143' TERM

dev_of_image() {  # the /dev/diskN that hdiutil lists for exactly this file
    hdiutil info | awk -v want="$1" '
        /^=+/ { hit = 0 }
        /^image-path/ { v = $0; sub(/^image-path[ \t]*:[ \t]*/, "", v); hit = (v == want) }
        hit && /^\/dev\/disk[0-9]+[ \t]/ { print $1; exit }'
}
out="$(hdiutil attach -imagekey diskimage-class=CRawDiskImage -nobrowse -nomount "$COPY")"
dev="$(printf '%s\n' "$out" | awk 'NR==1{print $1}')"
[[ "$dev" =~ ^/dev/disk[0-9]+$ ]] && IMG_DEV="$dev"   # from now on a failed check still detaches it
real="$(dev_of_image "$COPY")"
[[ "$real" =~ ^/dev/disk[0-9]+$ ]] || die "hdiutil does not list the copy as attached (attach said '$dev'); detach by hand"
if [ "$dev" != "$real" ]; then hdiutil detach "$real" -force -quiet 2>/dev/null || true; die "device mismatch ($dev vs $real)"; fi
diskutil info "$real" | grep -q "Protocol: *Disk Image" || { hdiutil detach "$real" -force -quiet 2>/dev/null || true; die "$real is not a disk image"; }
IMG_DEV="$real"
# last slice of the disk = the single FAT32 partition of a winram image (GPT/MBR); superfloppy has none
part="$(diskutil list "$IMG_DEV" | awk -v d="${IMG_DEV#/dev/}" '$NF ~ "^"d"s[0-9]+$" {p=$NF} END{print p}')"
[ -n "$part" ] || part="${IMG_DEV#/dev/}"      # superfloppy: the whole disk
diskutil mount -mountPoint "$MNT" "/dev/$part" >/dev/null || die "cannot mount /dev/$part"
[ -f "$MNT/sources/boot.wim" ] || die "the image has no sources/boot.wim: not a winram image"

# FAT32: names are case-insensitive; the ISO's BCD paths vary in case.
BCD_EFI=""
for c in efi/microsoft/boot/bcd EFI/Microsoft/Boot/BCD; do [ -f "$MNT/$c" ] && { BCD_EFI="$MNT/$c"; break; }; done
mkdir -p "$OUT/bcd-from-image"
[ -n "$BCD_EFI" ] && cp "$BCD_EFI" "$OUT/bcd-from-image/bcd-efi"
[ -f "$MNT/boot/bcd" ] && cp "$MNT/boot/bcd" "$OUT/bcd-from-image/bcd-boot"

mkdir -p "$MNT/$DRVDIR_ON_IMG"
for f in $PKG_FILES; do
    cp "$DRIVER/$f" "$MNT/$DRVDIR_ON_IMG/$f" || die "cannot copy $f onto the image (full?): do not use $COPY"
    cmp -s "$DRIVER/$f" "$MNT/$DRVDIR_ON_IMG/$f" || die "$f differs on the image after the copy: do not use $COPY"
done
mkload > "$MNT/watari-drivers/load.cmd" || die "cannot write load.cmd onto the image: do not use $COPY"
cp "$MNT/watari-drivers/load.cmd" "$OUT/load.cmd"
mkfrag > "$OUT/$DRVNAME-unattend-fragment.xml"
{   # a complete answer file that holds only the fragment (Setup looks for \autounattend.xml at the root of a drive)
    echo '<?xml version="1.0" encoding="utf-8"?>'
    echo '<!-- SPDX-License-Identifier: MIT. Watari Boot K-14: load the driver only; merge with tools/autounattend/autounattend.xml if both are wanted. -->'
    echo '<unattend xmlns="urn:schemas-microsoft-com:unattend">'
    sed 's/^/  /' "$OUT/$DRVNAME-unattend-fragment.xml"
    echo '</unattend>'
} > "$MNT/autounattend.xml"
cp "$MNT/autounattend.xml" "$OUT/autounattend.xml"

BCD_NOTE="BCD on the copy: unchanged (testsigning NOT set)"
if [ -n "$BCD" ]; then
    [ -n "$BCD_EFI" ] || die "the image has no \\efi\\microsoft\\boot\\bcd to replace"
    cp "$BCD" "$BCD_EFI"
    BCD_NOTE="BCD on the copy: replaced with $BCD (sha256 $(shasum -a 256 "$BCD" | cut -c1-16)...); check it has testsigning on"
fi
echo "== on the copy:"; ls -l "$MNT/$DRVDIR_ON_IMG" "$MNT/autounattend.xml"
df -h "$MNT" | tail -1
diskutil unmount "$MNT" >/dev/null
hdiutil detach "$IMG_DEV" -quiet; IMG_DEV=""
( cd "$OUT" && shasum -a 256 winram-spihid.img > winram-spihid.img.sha256 )

cat > "$OUT/NEXT-STEPS.txt" <<EOF
Watari K-14 setup media. $BCD_NOTE.
Image copy: $COPY (sha256 in winram-spihid.img.sha256). Original untouched: $IMAGE

1. BCD testsigning (macOS has no BCD editor): put a copy of bcd-from-image/bcd-efi as \bcd on the FAT32 output
   disk of drivers/windows/WatariSpiHid/build-pe.cmd (it turns testsigning on), then re-run this script with
   --bcd <edited file> and a new --out.
2. Rehearse in a VM before a day on the machine (tools/spi-kbd/README.md).
EOF
echo "== done. Output: $OUT"; ls -l "$OUT"
cat "$OUT/NEXT-STEPS.txt"
