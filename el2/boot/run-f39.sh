#!/bin/bash
# SPDX-License-Identifier: MIT
# F-39 on the bench (docs/FAILURES.md): bootmgr of the winram image on the M1-shaped bench with -cpu max,pmu=off. Wrapper of
# run-winram.sh. RESULT 2026-12-22: does NOT reproduce F-39 (both modes FAIL): this QEMU keeps the PMUv3 registers, so no
# UNDEFINED is taken; bootmgr stops at its own BRK #0xF004. See F-39.
#
# Usage: el2/boot/run-f39.sh noemu|emu
#   noemu  firmware without the EL1 sysreg emulation (the day-4 behaviour). PASS = the guest reports ESR 0x02000000 to the layer
#          (WEL2_REPORT_EXC, "GUEST EXC" line). The last screenshot, taken >= 20 s later, must show it: LOOK AT IT (not checked here).
#   emu    firmware with the emulation (the default build): PASS = an "EL1EMU R|W <register> PC=..." line names the register
#          (this says nothing about a later fault: read the log).
# The two firmwares (never the bundled ones) are built with:
#   WATARI_M1_BUILD_TAG=b5emu tools/build-edk2-m1.sh --bgr8
#   WATARI_M1_BUILD_TAG=b5noemu WATARI_M1_BUILD_PCD="gWatariM1TokenSpaceGuid.PcdWatariEl1SysregEmulation=FALSE" tools/build-edk2-m1.sh --bgr8
# wel2.catch=actlr keeps the catch area (the "GUEST EXCEPTION" row) on without trapping the PMU: with the M1 default (pmu) QEMU's
# MDCR_EL2.TPM bits stick and the layer answers the accesses itself, which the M1 cannot do (RES0, F-42).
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
export RDPAD=1 WATARI_M1_BUILD_TAG="b5$1" QEMU_CPU="max,pmu=off" WEL2_ARGS="wel2.catch=actlr ${WEL2_ARGS:-}"
export TIMEOUT="${TIMEOUT:-420}" SHOT_EVERY="${SHOT_EVERY:-60}" TAG="${TAG:-f39-$1-$(date +%m%d-%H%M)}"
OUT="$WATARI_DATA/logs/winram/$TAG"
./run-winram.sh || exit $?
echo "---- F-39 check ($1)"
grep -aE "GUEST EXC|EL1EMU|ESR[ =]+0x|SYNCHRONOUS EXCEPTION|Synchronous Exception|ASSERT" "$OUT/serial.txt" | head -20
LAST="$(ls "$OUT"/shot-[0-9][0-9][0-9][0-9].png 2>/dev/null | tail -1)"
echo "last screenshot: ${LAST:-none}"
if grep -aqE "$PAT" "$OUT/serial.txt"; then echo "PASS (serial): $1"; exit 0; fi
echo "FAIL (serial): no line matches $PAT"; exit 1
