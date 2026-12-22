#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-spi-kbd: host test of the --spikbd build flavour (no EDK2 build, no download, no device).
#   tools/test-spikbd-flavour.sh
# 1. tools/build-edk2-m1.sh refuses (exit 2, before any work) a --spikbd build without explicit, well-formed clock inputs;
# 2. the manifest records them and their source (spikbd_inputs=placeholder unless WATARI_M1_SPIKBD_INPUTS_MEASURED=1);
# 3. production is unchanged: every WatariSpiKbd driver line of the DSC and FDF sits under `!if $(WATARI_M1_SPIKBD) == TRUE`.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"; REPO="$(cd "$HERE/.." && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
PASS=0; FAIL=0
ok()  { PASS=$((PASS + 1)); echo "ok   $1"; }
bad() { FAIL=$((FAIL + 1)); echo "FAIL $1"; }
B="$HERE/build-edk2-m1.sh"
# The refusals exit before the script touches the EDK2 tree; a run that got further would not exit 2 with this message.
refuse() {   # $1 label, $2 REFCLK, $3 BUS
    env WATARI_M1_SPIKBD_REFCLK_HZ="$2" WATARI_M1_SPIKBD_BUS_HZ="$3" "$B" --spikbd >/dev/null 2>"$T/err"; local rc=$?
    { [ "$rc" = 2 ] && grep -q 'WATARI_M1_SPIKBD_' "$T/err"; } && ok "$1" || { bad "$1 (rc=$rc)"; cat "$T/err"; }
}
refuse "no clock inputs: refused" "" ""
refuse "only the reference clock: refused" 120000000 ""
refuse "only the bus rate: refused" "" 8000000
refuse "zero: refused" 0 8000000
refuse "not a number: refused" 120MHz 8000000
refuse "leading zero (octal in C): refused" 120000000 010
refuse "MHz instead of Hz: refused" 120 8
refuse "bus above the reference (swapped): refused" 8000000 120000000
refuse "over 32 bits: refused" 4294967296 8000000

line() { grep -qF "$1" "$B" && ok "$2" || bad "$2"; }
line 'echo "spikbd_refclk_hz=$([ "$SPIKBD" = 1 ] && echo "$WATARI_M1_SPIKBD_REFCLK_HZ")"' "manifest records the reference clock"
line 'echo "spikbd_bus_hz=$([ "$SPIKBD" = 1 ] && echo "$WATARI_M1_SPIKBD_BUS_HZ")"' "manifest records the bus rate"
line 'echo "spikbd_inputs=$([ "$SPIKBD" = 1 ] && { [ "${WATARI_M1_SPIKBD_INPUTS_MEASURED:-}" = 1 ] && echo measured || echo placeholder; })"' "manifest records the source"

for f in "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc" "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.fdf"; do
    n="$(basename "$f")"
    out="$(awk '/^!if/ { d++; if ($0 ~ /\(WATARI_M1_SPIKBD\) == TRUE/) s = d }
                /^!endif/ { if (d == s) s = 0; d-- }
                /WatariSpiKbd[A-Za-z]*Dxe\.inf/ && !/^[[:space:]]*#/ { total++; if (!s) print "outside: " $0 }
                END { if (!total) print "no WatariSpiKbd driver line" }' "$f")"
    [ -z "$out" ] && ok "$n: keyboard drivers only under WATARI_M1_SPIKBD" || { bad "$n"; echo "$out"; }
done

echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
