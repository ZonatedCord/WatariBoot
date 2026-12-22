#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Pack a source folder into an ISO (Joliet) for the build VM; output on the data disk.
# Usage: tools/spi-kbd/make-src-iso.sh [SRC_DIR [OUT_ISO]]
#   defaults: SRC_DIR=tools/spi-kbd/sample-kmdf  OUT_ISO=$WATARI_DATA/ewdk/watari-src.iso
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=../env.sh
source "$HERE/../env.sh"
SRC="${1:-$HERE/sample-kmdf}"
OUT="${2:-$WATARI_DATA/ewdk/watari-src.iso}"
[ -d "$SRC" ] || { echo "no such folder: $SRC" >&2; exit 1; }
case "$OUT" in "$WATARI_DATA"/*) ;; *) echo "output must be under \$WATARI_DATA" >&2; exit 1 ;; esac
mkdir -p "$(dirname "$OUT")"
rm -f "$OUT"
hdiutil makehybrid -iso -joliet -default-volume-name WATARISRC -o "$OUT" "$SRC" >/dev/null
ls -l "$OUT"
