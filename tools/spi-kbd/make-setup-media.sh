#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# K-14 (docs/design/watari-spi-kbd/TASKS.md): put the WatariSpiHid driver folder and an answer-file fragment
# (windowsPE pass, Microsoft-Windows-PnpCustomizationsWinPE DriverPaths) onto a COPY of the winram image, so that
# Windows PE / Setup loads our keyboard driver. The original image is only read. macOS built-ins only (hdiutil,
# diskutil, cp, shasum): nothing is installed. Details: tools/spi-kbd/README.md.
set -euo pipefail

usage() {
    cat <<USAGE
Usage: $0 --driver DIR --out DIR [--image IMG] [--bcd FILE] [--force] [--dry-run]
  --driver DIR  driver package folder: at least one .sys, one .inf and one .cat (the build VM output, K-13)
  --out DIR     output folder (new or empty; must be under \$WATARI_DATA, e.g. \$WATARI_DATA/setup-media-n8/)
  --image IMG   winram image to COPY (default: \$WATARI_DATA/winram/winram.img); it is never modified
  --bcd FILE    a BCD store you edited inside the build VM (testsigning on); replaces \efi\microsoft\boot\bcd on the copy
  --force       reuse a non-empty output folder (existing files are overwritten)
  --dry-run     check the inputs and print the plan; write nothing
Output: <out>/winram-spihid.img (+ .sha256), <out>/WatariSpiHid-unattend-fragment.xml, <out>/bcd-from-image/,
        <out>/dism-fallback.cmd, <out>/NEXT-STEPS.txt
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
missing=""
for ext in sys inf cat; do
    n="$(find "$DRIVER" -maxdepth 1 -type f -iname "*.$ext" | wc -l | tr -d ' ')"
    [ "$n" -ge 1 ] || missing="$missing .$ext"
done
[ -z "$missing" ] || die "driver folder $DRIVER lacks:$missing (expected the built package: .sys + .inf + .cat; K-13 builds it in the VM)"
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
    echo "dry-run: would copy the image, add \\$DRVDIR_ON_IMG\\ and \\autounattend.xml to the copy, write the fragment, DISM script, BCD copies"
    exit 0
fi

# ---- the answer-file fragment and the DISM fallback script (text we write ourselves) -----------------------------
# The drive letter of the RAM disk inside WinPE is not known in advance [hypothesis]: list the usual candidates.
mkfrag() {  # no arguments; prints the windowsPE fragment
    local letters p
    echo '<settings pass="windowsPE">'
    echo '  <component name="Microsoft-Windows-PnpCustomizationsWinPE" processorArchitecture="arm64"'
    echo '             publicKeyToken="31bf3856ad364e35" language="neutral" versionScope="nonSxS"'
    echo '             xmlns:wcm="http://schemas.microsoft.com/WMIConfig/2002/State">'
    echo '    <DriverPaths>'
    p=1
    for letters in C D E F G H; do
        echo "      <PathAndCredentials wcm:action=\"add\" wcm:keyValue=\"$p\"><Path>$letters:\\${DRVDIR_ON_IMG//\//\\}</Path></PathAndCredentials>"
        p=$((p+1))
    done
    echo '    </DriverPaths>'
    echo '  </component>'
    echo '</settings>'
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
find "$DRIVER" -maxdepth 1 -type f -exec cp {} "$MNT/$DRVDIR_ON_IMG/" \;
mkfrag > "$OUT/$DRVNAME-unattend-fragment.xml"
{   # a complete answer file that holds only the fragment (Setup looks for \autounattend.xml at the root of a drive)
    echo '<?xml version="1.0" encoding="utf-8"?>'
    echo '<!-- SPDX-License-Identifier: MIT. Watari Boot K-14: driver path only; merge with tools/autounattend/autounattend.xml if both are wanted. -->'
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

# DISM fallback: runs INSIDE the Windows build VM, never on the Mac. boot.wim indices 1 = WinPE, 2 = Setup [hypothesis].
cat > "$OUT/dism-fallback.cmd" <<'DISMEOF'
@echo off
rem SPDX-License-Identifier: MIT
rem Fallback (run inside the Windows build VM, elevated): inject the driver into boot.wim of the image COPY.
rem Usage: dism-fallback.cmd <boot.wim copy> <driver folder>   e.g. dism-fallback.cmd D:\boot.wim E:\WatariSpiHid
rem Work on a COPY of boot.wim; then put it back as \sources\boot.wim of a COPY of the image.
if "%~2"=="" (echo usage: %0 boot.wim driver-folder & exit /b 2)
set WIM=%~1
set DRV=%~2
set MNT=%TEMP%\wim-mnt
mkdir "%MNT%" 2>nul
for %%I in (1 2) do (
  dism /Mount-Wim /WimFile:"%WIM%" /Index:%%I /MountDir:"%MNT%" || exit /b 1
  dism /Image:"%MNT%" /Add-Driver /Driver:"%DRV%" /ForceUnsigned || (dism /Unmount-Wim /MountDir:"%MNT%" /Discard & exit /b 1)
  dism /Unmount-Wim /MountDir:"%MNT%" /Commit || exit /b 1
)
echo done: %WIM% now holds the driver in index 1 (WinPE) and 2 (Setup)
DISMEOF

cat > "$OUT/NEXT-STEPS.txt" <<EOF
Watari K-14 setup media. $BCD_NOTE.
Image copy: $COPY (sha256 in winram-spihid.img.sha256). Original untouched: $IMAGE

1. BCD testsigning (macOS has no BCD editor). Inside the build VM, on a COPY of the BCD (bcd-from-image/bcd-efi):
     bcdedit /store <path>\\bcd-efi /set {default} testsigning on
     bcdedit /store <path>\\bcd-efi /enum all          (check "testsigning Yes")
   Bring the edited file back to the Mac, then re-run this script with --bcd <edited file> --force
   (it replaces \\efi\\microsoft\\boot\\bcd on the copy). If {default} does not exist in the store, bcdedit /enum all
   shows the loader identifier; use that instead.
2. If Setup does not load the driver from the answer file: dism-fallback.cmd (inside the VM) on a copy of
   \\sources\\boot.wim, then put that copy into a copy of the image.
3. Bench S10-S12 (TEST-STRATEGY.md) then G4: not part of this script.
EOF
echo "== done. Output: $OUT"; ls -l "$OUT"
cat "$OUT/NEXT-STEPS.txt"
