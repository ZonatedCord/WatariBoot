#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Checks that the whole patch series (patches/*.patch, in name order) applies to the PRISTINE 11.1.2 tarball with no fuzz
# and no reject, WITHOUT building anything and without touching /private/tmp/watari-qemu. Only the files the patches
# modify are extracted, into a temporary directory that is removed at the end. Nothing is downloaded (the tarball is already
# on the data disk, its sha256 is checked).
#   tools/qemu-watari/check-patches.sh        exit 0 = the series applies, 1 = a patch does not apply, 2 = setup error
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
# shellcheck disable=SC1091
source "$HERE/../env.sh"
VER=11.1.2
TARBALL="$WATARI_DATA/qemu-watari/dl/qemu-$VER.tar.xz"
SHA256=731b5681e4bb18be313231579b8efd0296c5b015fa36dc533874b639ba838016
[ -f "$TARBALL" ] || { echo "ERROR: $TARBALL missing" >&2; exit 2; }
echo "$SHA256  $TARBALL" | shasum -a 256 -c - >&2 || exit 2

TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
# files the series edits (files it adds do not exist in the tarball and are simply not extracted)
members=()
while IFS= read -r f; do members+=("qemu-$VER/$f"); done < <(grep -h '^--- a/' "$HERE"/patches/*.patch | sed 's#^--- a/##; s#[[:space:]].*##' | sort -u)
tar -xf "$TARBALL" -C "$TMP" --strip-components=1 "${members[@]}" 2>/dev/null || true

n=0
for p in "$HERE"/patches/*.patch; do
    out="$(patch -d "$TMP" -p1 -F0 --no-backup-if-mismatch --batch < "$p" 2>&1)" || { echo "FAIL $(basename "$p"):"; echo "$out"; exit 1; }
    if echo "$out" | grep -Eqi 'fuzz|rej|failed'; then echo "FAIL $(basename "$p"): fuzz or reject"; echo "$out"; exit 1; fi
    n=$(( n + 1 ))
    echo "applied $(basename "$p")"
done
echo "check-patches: ok ($n patches apply to the pristine $VER tarball with no fuzz and no reject)"
