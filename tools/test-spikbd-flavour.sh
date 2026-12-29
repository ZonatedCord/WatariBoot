#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-spi-kbd: host test of the --spikbd build flavour (no EDK2 build, no download, no device).
#   tools/test-spikbd-flavour.sh
# Also the --spikbd-win flavour (gate G4): exclusivity, the module-list check tools/check-m1-spikbd.sh and the DSC/FDF guards.
# 1. tools/build-edk2-m1.sh refuses (exit 2, before any work) a --spikbd build without explicit, well-formed clock inputs;
# 2. the manifest records them and their source (spikbd_inputs=placeholder unless ..._INPUTS_MEASURED=1, or g2-proven with ..._INPUTS_G2_PROVEN=1 and exactly 120000000 / 8000000);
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

# g2-proven: only the exact pair of the G2 run, and never together with "measured". The invalid build tag stops the script right
# after the input checks in every case, so no run here can start an EDK2 build.
g2() {   # $1 label, $2 REFCLK, $3 BUS, $4 MEASURED, $5 word the error must hold
    env WATARI_M1_BUILD_TAG='!' WATARI_M1_SPIKBD_REFCLK_HZ="$2" WATARI_M1_SPIKBD_BUS_HZ="$3" WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1 \
        WATARI_M1_SPIKBD_INPUTS_MEASURED="$4" "$B" --spikbd-win >/dev/null 2>"$T/err"; local rc=$?
    { [ "$rc" = 2 ] && grep -q "$5" "$T/err"; } && ok "$1" || { bad "$1 (rc=$rc)"; cat "$T/err"; }
}
g2 "g2-proven with another reference clock: refused" 24000000 8000000 "" WATARI_M1_SPIKBD_INPUTS_G2_PROVEN
g2 "g2-proven with another bus rate: refused" 120000000 4000000 "" WATARI_M1_SPIKBD_INPUTS_G2_PROVEN
g2 "g2-proven with a bus rate one off: refused" 120000000 8000001 "" WATARI_M1_SPIKBD_INPUTS_G2_PROVEN
g2 "g2-proven together with measured: refused" 120000000 8000000 1 WATARI_M1_SPIKBD_INPUTS_G2_PROVEN
g2 "g2-proven with the pair of the G2 run: inputs accepted" 120000000 8000000 "" WATARI_M1_BUILD_TAG

# --spikbd-win: same clock inputs, and exclusive with every other test flag (all refused before the EDK2 tree is touched)
env WATARI_M1_SPIKBD_REFCLK_HZ= WATARI_M1_SPIKBD_BUS_HZ= "$B" --spikbd-win >/dev/null 2>"$T/err"; rc=$?
{ [ "$rc" = 2 ] && grep -q 'WATARI_M1_SPIKBD_REFCLK_HZ' "$T/err"; } && ok "--spikbd-win without clock inputs: refused" || { bad "--spikbd-win without clocks (rc=$rc)"; cat "$T/err"; }
for other in --spikbd --spikbd-g2 --spikbd-words --usbprobe --usbhost --usbg3 --usbboot "--usbboot --usbwrite"; do
    # shellcheck disable=SC2086
    env WATARI_M1_SPIKBD_REFCLK_HZ=120000000 WATARI_M1_SPIKBD_BUS_HZ=8000000 "$B" --spikbd-win $other >/dev/null 2>"$T/err"; rc=$?
    { [ "$rc" = 2 ] && grep -q 'cannot be combined' "$T/err"; } && ok "--spikbd-win with $other: refused" || { bad "--spikbd-win with $other (rc=$rc)"; cat "$T/err"; }
done

# the module-list check, both directions
C="$HERE/check-m1-spikbd.sh"
S=WatariM1Pkg/Drivers/WatariSpiKbdSsdtDxe/WatariSpiKbdSsdtDxe
R=WatariM1Pkg/Drivers/WatariSpiKbdProbeDxe/WatariSpiKbdProbeDxe
D=MdeModulePkg/Core/Dxe/DxeMain
printf '%s\n' "$D" > "$T/none"
printf '%s\n' "$D" "$S" > "$T/win"
printf '%s\n' "$D" "$S" "$R" > "$T/probe"
printf '%s\n' "$D" "$R" > "$T/probeonly"
printf '%s\n' "$D" WatariM1Pkg/Library/WatariSpiKbdPlatformLib/WatariSpiKbdPlatformLib > "$T/lib"
mods() {   # $1 want (accept|refuse), $2 list, $3 spikbd, $4 spikbd_win, $5 label
    local got=refuse
    "$C" "$T/$2" "$3" "$4" >/dev/null 2>&1 && got=accept
    [ "$got" = "$1" ] && ok "modules: $5" || bad "modules: $5 (got $got)"
}
mods accept none 0 0 "no keyboard flag, no keyboard module"
mods refuse win 0 0 "no keyboard flag, SSDT driver present"
mods refuse lib 0 0 "no keyboard flag, keyboard library present"
mods accept probe 1 0 "--spikbd with both drivers"
mods refuse win 1 0 "--spikbd without the probe"
mods refuse probeonly 1 0 "--spikbd without the SSDT driver"
mods accept win 0 1 "--spikbd-win with the SSDT driver only"
mods refuse probe 0 1 "--spikbd-win with the probe"
mods refuse none 0 1 "--spikbd-win without the SSDT driver"
mods refuse probe 1 1 "both flavours at once"

line() { grep -qF "$1" "$B" && ok "$2" || bad "$2"; }
line '"$HERE/check-m1-spikbd.sh" "$WORKSPACE/built-modules.txt" "$SPIKBD" "$SPIKBD_WIN"' "the build runs the module-list check"
line 'echo "spikbd_win=$SPIKBD_WIN"' "manifest records the flavour"
line '[ "$SPIKBD_WIN" = 1 ] && SUFFIX="${SUFFIX}-spikbd-win"' "its own output suffix"
line '[ "$SPIKBD_WIN" = 1 ] && DEFS+=(-D WATARI_M1_SPIKBD_WIN=TRUE)' "passes WATARI_M1_SPIKBD_WIN"
line 'echo "spikbd_refclk_hz=$([ "$KBD" = 1 ] && echo "$WATARI_M1_SPIKBD_REFCLK_HZ")"' "manifest records the reference clock"
line 'echo "spikbd_bus_hz=$([ "$KBD" = 1 ] && echo "$WATARI_M1_SPIKBD_BUS_HZ")"' "manifest records the bus rate"
line 'echo "spikbd_inputs=$([ "$KBD" = 1 ] && { [ "${WATARI_M1_SPIKBD_INPUTS_MEASURED:-}" = 1 ] && echo measured || { [ "${WATARI_M1_SPIKBD_INPUTS_G2_PROVEN:-}" = 1 ] && echo g2-proven || echo placeholder; }; })"' "manifest records the source"

for f in "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc" "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.fdf"; do
    n="$(basename "$f")"
    out="$(awk '/^!if/ { d++; if ($0 ~ /\(WATARI_M1_SPIKBD\) == TRUE/) s = d }
                /^!endif/ { if (d == s) s = 0; d-- }
                /WatariSpiKbd[A-Za-z]*Dxe\.inf/ && !/^[[:space:]]*#/ { total++; if (!s) print "outside: " $0 }
                END { if (!total) print "no WatariSpiKbd driver line" }' "$f")"
    [ -z "$out" ] && ok "$n: keyboard drivers only under WATARI_M1_SPIKBD" || { bad "$n"; echo "$out"; }
done

for f in "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc" "$REPO/edk2-apple/WatariM1Pkg/WatariM1Pkg.fdf"; do
    n="$(basename "$f")"
    out="$(awk '/^!if/ { d++; if ($0 ~ /\(WATARI_M1_SPIKBD_WIN\) != TRUE/) s = d }
                /^!endif/ { if (d == s) s = 0; d-- }
                /WatariSpiKbdProbeDxe\.inf/ && !/^[[:space:]]*#/ { total++; if (!s) print "outside: " $0 }
                /WatariSpiKbdSsdtDxe\.inf/ && !/^[[:space:]]*#/ { if (s) print "SSDT driver excluded from --spikbd-win: " $0 }
                END { if (!total) print "no probe driver line" }' "$f")"
    [ -z "$out" ] && ok "$n: --spikbd-win leaves out the probe and keeps the SSDT driver" || { bad "$n (--spikbd-win)"; echo "$out"; }
done

echo "$PASS passed, $FAIL failed"
[ "$FAIL" = 0 ]
