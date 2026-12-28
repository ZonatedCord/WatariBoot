#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Pack the driver and the libraries it builds from into the source CD for the build VM (BUILD-ENV.md).
# Output: $WATARI_DATA/ewdk/watari-src.iso (through tools/spi-kbd/make-src-iso.sh). The ISO replaces the sample one.
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../.." && pwd)"
STAGE="$(mktemp -d "${TMPDIR:-/tmp}/watari-spihid-src.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
mkdir -p "$STAGE/drivers/windows/WatariSpiHid" "$STAGE/drivers/spi-hid"
cp "$HERE"/*.c "$HERE"/*.h "$HERE"/WatariSpiHid.inf "$HERE"/WatariSpiHid.vcxproj "$STAGE/drivers/windows/WatariSpiHid/"
cp -R "$ROOT/drivers/spi-hid/include" "$ROOT/drivers/spi-hid/src" "$STAGE/drivers/spi-hid/"
cp "$HERE/build.cmd" "$HERE/build-pe.cmd" "$STAGE/"
"$ROOT/tools/spi-kbd/make-src-iso.sh" "$STAGE" "${1:-}"
