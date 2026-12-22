#!/bin/bash
# SPDX-License-Identifier: MIT
# F-39 on the bench (docs/FAILURES.md): bootmgr of the winram image on the M1-shaped bench with a QEMU CPU that has no PMU
# (-cpu max,pmu=off), so that the PMUv3 registers are UNDEFINED at EL1 as on the M1. Wrapper of run-winram.sh.
#
# Usage: el2/boot/run-f39.sh noemu|emu
#   noemu  firmware without the EL1 sysreg emulation (the day-4 behaviour). PASS = the guest reports ESR 0x02000000 to the layer
#          (WEL2_REPORT_EXC, "GUEST EXC" line). The last screenshot, taken >= 20 s later, must show it: LOOK AT IT (not checked here).
#   emu    firmware with the emulation (the default build): PASS = an "EL1EMU R|W <register> PC=..." line names the register.
# The two firmwares (never the bundled ones) are built with:
#   WATARI_M1_BUILD_TAG=b5emu tools/build-edk2-m1.sh --bgr8
#   WATARI_M1_BUILD_TAG=b5noemu WATARI_M1_BUILD_PCD="gWatariM1TokenSpaceGuid.PcdWatariEl1SysregEmulation=FALSE" tools/build-edk2-m1.sh --bgr8
# wel2.catch=pmu is the M1's default (the catch area on the panel holds the "GUEST EXCEPTION" row). Nothing on disk is written by the
# guest: the winram image is loaded into guest RAM and there is no disk device. TIMEOUT (default 420 s) bounds the run.
set -u
cd "$(dirname "$0")"
# shellcheck source=/dev/null
source ../../tools/env.sh || { echo "FAIL: data disk not mounted"; exit 2; }
case "${1:-}" in
    noemu) export STOP_ON="${STOP_ON:-GUEST EXC}" STOP_AFTER="${STOP_AFTER:-20}"; PAT='GUEST EXC .*ESR=0x02000000 ' ;;
    emu) export STOP_ON="${STOP_ON:-EL1EMU [RW] }" STOP_AFTER="${STOP_AFTER:-60}"; PAT='EL1EMU [RW] S3_[0-9]+_C[0-9]+_C[0-9]+_[0-9]+ PC=' ;;
    *) echo "usage: $0 noemu|emu" >&2; exit 2 ;;
esac
export WATARI_M1_BUILD_TAG="b5$1" QEMU_CPU="max,pmu=off" WEL2_ARGS="wel2.catch=pmu ${WEL2_ARGS:-}"
export TIMEOUT="${TIMEOUT:-420}" SHOT_EVERY="${SHOT_EVERY:-60}" TAG="${TAG:-f39-$1-$(date +%m%d-%H%M)}"
OUT="$WATARI_DATA/logs/winram/$TAG"
./run-winram.sh || exit $?
echo "---- F-39 check ($1)"
grep -aE "GUEST EXC|EL1EMU|ESR[ =]+0x|SYNCHRONOUS EXCEPTION|Synchronous Exception|ASSERT" "$OUT/serial.txt" | head -20
LAST="$(ls "$OUT"/shot-[0-9][0-9][0-9][0-9].png 2>/dev/null | tail -1)"
echo "last screenshot: ${LAST:-none}"
if grep -aqE "$PAT" "$OUT/serial.txt"; then echo "PASS (serial): $1"; exit 0; fi
echo "FAIL (serial): no line matches $PAT"; exit 1
