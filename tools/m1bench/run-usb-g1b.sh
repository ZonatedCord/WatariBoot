#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-usb-g1b.sh: the watari-usb gate-G1b cases on the M1-like QEMU machine (-M virt,m1-like=on,wm1-usb=on): the layer with
# `wel2.usb=probe` and the EL1 USB reader guest (el2/guest/bench/usbreader.c, same core as the EDK2 reader). TEST-STRATEGY U1, U2, U3 (host side
# only), U9 (four-granule configuration), and the boot-time refusals.
#
#   tools/m1bench/run-usb-g1b.sh <case> [--layer wel2.bin] [--timeout S] [--var HF-nn=name]
#   cases: read off write-dart0 write-dwc3 u9-gctl beyond neighbour ctl1 mask3 refuse-host refuse-dma refuse-nopowered refuse-bad refuse-gate refuse-ctl
#          edk2 edk2-off   (the real EDK2 driver WatariUsbProbeDxe: the --usbprobe firmware FD=<file> (default $WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd),
#                           with and without wel2.usb=probe; slow under TCG: the timeout of these cases is 900 s)
# Each case prints "CASE <name> PASS|FAIL <why>" and the run directory (meta.txt, uart.txt, qemu.err). Exit 0 = PASS, 1 = FAIL, 2 = setup, 77 = no patched QEMU.
# Nothing is downloaded or installed; one QEMU at a time (a lock directory and a refusal while any qemu-system runs).
# --layer: use a prebuilt layer (e.g. the build of the commit BEFORE the usb change) for the "unset is byte-identical" comparison.
#
# Honest limits: QEMU TCG has no caches and models the DART/DWC3 from the ledger rows, so a PASS here is "bench-consistent": the layer
# maps and permits what it should and the reader's lines work against the model; it says nothing about the real hardware's values.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-/private/tmp/watari-qemu/build/qemu-system-aarch64}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

CASE="${1:-}"; [ -n "$CASE" ] || { sed -n 2,14p "$0"; exit 2; }
shift
LAYER_BIN=""; TMO=""; VAR=""
while [ $# -gt 0 ]; do
    case "$1" in
        --layer) LAYER_BIN="$2"; shift 2 ;;
        --timeout) TMO="$2"; shift 2 ;;
        --var) VAR="${VAR:+$VAR+}$2"; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

[ -x "$QEMU" ] || { echo "SKIP: no Watari QEMU build at $QEMU"; exit 77; }
"$QEMU" -M virt,help 2>&1 | grep -q 'wm1-usb=' || { echo "SKIP: $QEMU has no wm1-usb option"; exit 77; }
[ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found" >&2; exit 2; }

# case -> guest test number, present mask, layer arguments, judge
TEST=0; MASK=7; ARGS="wel2.usb=probe wel2.usb.powered=0x7"; JUDGE=read; EDK=0
case "$CASE" in
    read)             TEST=0; JUDGE=read ;;
    off)              TEST=7; ARGS=""; JUDGE=halt:0x382280000 ;;
    write-dart0)      TEST=1; JUDGE=halt:0x382f00100 ;;
    write-dwc3)       TEST=2; JUDGE=halt:0x38228c110 ;;
    u9-gctl)          TEST=8; JUDGE=u9 ;;
    beyond)           TEST=3; JUDGE=halt:0x382290000 ;;
    neighbour)        TEST=4; JUDGE=halt:0x382a84000 ;;
    ctl1)             TEST=5; JUDGE=halt:0x502280000 ;;
    mask3)            TEST=6; MASK=3; ARGS="wel2.usb=probe wel2.usb.powered=0x3"; JUDGE=mask3 ;;
    refuse-host)      ARGS="wel2.usb=host wel2.usb.powered=0x7"; JUDGE=fatal:wel2.usb.gate=G2 ;;
    refuse-dma)       ARGS="wel2.usb=dma wel2.usb.powered=0x7"; JUDGE=fatal:G3 ;;
    refuse-nopowered) ARGS="wel2.usb=probe"; JUDGE=fatal:wel2.usb.powered ;;
    refuse-bad)       ARGS="wel2.usb=bogus"; JUDGE=fatal:bad.value ;;
    refuse-gate)      ARGS="wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.gate=G2"; JUDGE=fatal:gate ;;
    refuse-ctl)       ARGS="wel2.usb=probe wel2.usb.ctl=2 wel2.usb.powered=0x7"; JUDGE=fatal:ctl ;;
    edk2)             EDK=1; ARGS="wel2.usb=probe wel2.usb.powered=0x7 wel2.abi=fdt wel2.gfdt=build wel2.fb=layer"; JUDGE=edk2; TMO=${TMO:-900} ;;
    edk2-off)         EDK=1; ARGS="wel2.abi=fdt wel2.gfdt=build wel2.fb=layer"; JUDGE=edk2off; TMO=${TMO:-900} ;;
    *) echo "unknown case $CASE" >&2; exit 2 ;;
esac

TMO=${TMO:-120}
pgrep -f qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time)" >&2; exit 2; }
RUNS="${WM1_RUNS:-$WATARI_DATA/run/usb-g1b}"
LOCK="$WATARI_DATA/run/m1like.lock"
mkdir -p "$RUNS"
mkdir "$LOCK" 2>/dev/null || { echo "ERROR: lock $LOCK exists (another bench run, or a stale lock: remove it by hand)" >&2; exit 2; }
trap 'rmdir "$LOCK" 2>/dev/null' EXIT
RUN="$RUNS/$CASE-$(date -u +%Y%m%dT%H%M%SZ)"
mkdir -p "$RUN"
RAM_BASE=0x800000000
GUEST=$(( RAM_BASE + 0x2000000 + 0x280000 ))

if [ -n "$LAYER_BIN" ]; then
    KERNEL="$LAYER_BIN"
else
    make -s -C "$ROOT/el2/boot" chain >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$ROOT/el2/boot/build-chain/wel2.bin"
fi
if [ "$EDK" = 1 ]; then
    GUESTBIN="${FD:-$WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd}"
    [ -f "$GUESTBIN" ] || { echo "ERROR: $GUESTBIN missing: tools/build-edk2-m1.sh --usbprobe" >&2; exit 2; }
else
    "$ROOT/el2/guest/bench/build-usbreader.sh" "$RUN" "$TEST" "$MASK" >>"$RUN/build.log" 2>&1 || { echo "ERROR: usbreader build failed, see $RUN/build.log" >&2; exit 2; }
    GUESTBIN="$RUN/usbreader-$TEST.bin"
fi
"$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
DTB="$(cat "$RUN/dtb.path")"

CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on,wm1-usb=on${VAR:+,wm1-var=$VAR},wm1-trace=on" -cpu watari-m1
     -accel "tcg,thread=single" -smp 1 -m 1G -nographic -no-reboot -nic none -dtb "$DTB" -kernel "$KERNEL"
     -append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=trap$([ "$EDK" = 1 ] || echo ' wel2.step=4')${ARGS:+ $ARGS}"
     -device "loader,file=$GUESTBIN,addr=$(printf '0x%x' "$GUEST"),force-raw=on"
     -serial "file:$RUN/uart.txt" -monitor none)
[ "$EDK" = 1 ] || CMD+=(-icount shift=0,sleep=off)
{
    echo "case=$CASE"; echo "usb_test=$TEST"; echo "present_mask=$MASK"; echo "layer_args=$ARGS"; echo "layer=$KERNEL"
    echo "layer_sha256=$(shasum -a 256 "$KERNEL" | cut -d' ' -f1)"
    echo "commit=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
    echo "command=${CMD[*]}"
} >"$RUN/meta.txt"
: >"$RUN/uart.txt"
"${CMD[@]}" >"$RUN/qemu.out" 2>"$RUN/qemu.err" &
QPID=$!
TIMED_OUT=0
for i in $(seq 1 $(( TMO * 10 ))); do
    kill -0 "$QPID" 2>/dev/null || break
    # the layer halts in a wfe loop after a FATAL or a guest abort and QEMU would run on until the timeout: stop once the halt line is in the log
    if [ $(( i % 10 )) = 0 ] && grep -q "Watari EL2: halted" "$RUN/uart.txt" 2>/dev/null; then sleep 1; break; fi
    sleep 0.1
done
if kill -0 "$QPID" 2>/dev/null; then kill "$QPID" 2>/dev/null; sleep 1; kill -9 "$QPID" 2>/dev/null; TIMED_OUT=1; fi
wait "$QPID" 2>/dev/null
echo "qemu_rc=$?" >>"$RUN/meta.txt"; echo "timed_out=$TIMED_OUT" >>"$RUN/meta.txt"
tr -d '\r' <"$RUN/uart.txt" >"$RUN/uart.tmp" && mv "$RUN/uart.tmp" "$RUN/uart.txt"
LOG="$RUN/uart.txt"

verdict() { echo "CASE $CASE $1 $2"; echo "run: $RUN"; [ "$1" = PASS ]; exit $(( $? )); }
has() { grep -qF -- "$1" "$LOG"; }
hasre() { grep -qE -- "$1" "$LOG"; }

NOFAULT_TEXT="unhandled guest data abort"
case "$JUDGE" in
    read)
        hasre "Watari EL2: USB win dwc3 0x0*382280000 0x0*10000 RO" || verdict FAIL "no 'USB win dwc3 ... RO' line"
        hasre "Watari EL2: USB win dart0 0x0*382f00000 0x0*4000 RO" || verdict FAIL "no dart0 RO line"
        hasre "Watari EL2: USB win dart1 0x0*382f80000 0x0*4000 RO" || verdict FAIL "no dart1 RO line"
        has "USB: dart verdict " || verdict FAIL "the reader printed no DART verdict"
        has "USB: dwc3 id=" || verdict FAIL "the reader printed no DWC3 id line"
        has "USB-READER DONE read" || verdict FAIL "the reader did not finish"
        has "FATAL" && verdict FAIL "a FATAL line in the layer log"
        has "$NOFAULT_TEXT" && verdict FAIL "an unexpected guest abort"
        verdict PASS "windows RO, reader verdict: $(grep -F 'USB: dart verdict' "$LOG" | head -1 | sed 's/^.*USB: //')" ;;
    u9)
        has "USB-READER u9 gctl read ok" || verdict FAIL "the read at +0xc110 did not work"
        has "FATAL" && verdict FAIL "FATAL"
        verdict PASS "GCTL readable in the 4th granule (four-granule configuration; the release call that hides it for Windows is not implemented at G1b)" ;;
    mask3)
        has "Watari EL2: USB win dart1 NOT MAPPED" || verdict FAIL "the layer did not report dart1 as not mapped"
        hasre "Watari EL2: USB win dart1 0x0*382f80000" && verdict FAIL "dart1 was mapped although its bit is clear"
        has "USB: dart1 FAIL not-mapped" || verdict FAIL "the reader did not report dart1 as not mapped"
        has "USB-READER DONE window-only" || verdict FAIL "the reader did not finish"
        has "$NOFAULT_TEXT" && verdict FAIL "the reader touched the unmapped window"
        verdict PASS "dart1 not mapped, not read" ;;
    edk2)
        has "Watari EL2: FATAL" && verdict FAIL "a FATAL line in the layer log"
        has "unhandled guest data abort" && verdict FAIL "a guest abort (a window access the layer refused)"
        has "USB: dart verdict " || verdict FAIL "the EDK2 reader printed no DART verdict (see $LOG)"
        has "USB: dwc3 id=" || verdict FAIL "the EDK2 reader printed no DWC3 id line"
        has "USB: probe ctl=0 powered=7 read-only" || verdict FAIL "no probe header line"
        verdict PASS "EDK2 driver: $(grep -aF 'USB: dart verdict' "$LOG" | head -1 | sed 's/^.*USB: //'); $(grep -aF 'USB: dwc3' "$LOG" | head -1 | sed 's/^.*USB: //')" ;;
    edk2off)
        has "unhandled guest data abort" && verdict FAIL "a guest abort"
        has "USB: no-node" || verdict FAIL "the driver did not report the missing node (is this the --usbprobe firmware?)"
        has "USB: dart" && verdict FAIL "the driver read USB although wel2.usb is off"
        verdict PASS "wel2.usb off: the driver found no node and read nothing" ;;
    halt:*)
        IPA="${JUDGE#halt:}"
        ESR="$(grep -E 'ESR_EL2 +=' "$LOG" | head -1 | sed 's/.*= //')"
        DFSC=$(( ESR & 0x3f )); WNR=$(( (ESR >> 6) & 1 ))
        KIND="translation fault"
        case "$CASE" in
            write-*) KIND="permission fault on a write"
                     { [ "$DFSC" = 15 ] && [ "$WNR" = 1 ]; } || verdict FAIL "expected a stage-2 PERMISSION fault on a write (DFSC 0x0f, WnR 1), got ESR $ESR" ;;
            *) [ $(( DFSC >> 2 )) = 1 ] || verdict FAIL "expected a stage-2 TRANSLATION fault (DFSC 0b0001xx), got ESR $ESR" ;;
        esac
        has "$NOFAULT_TEXT" || verdict FAIL "no 'unhandled guest data abort' dump"
        grep -qiE "IPA += ${IPA}\$|IPA += 0x0*${IPA#0x}\$" "$LOG" || verdict FAIL "the dump does not carry IPA $IPA: $(grep -E 'IPA +=' "$LOG" | head -1)"
        has "SURVIVED" && verdict FAIL "the guest survived the access"
        has "halted" || has "HALT" || verdict FAIL "the layer did not halt"
        verdict PASS "layer halted with its dump, IPA $IPA, ESR $ESR ($KIND)" ;;
    fatal:*)
        W="${JUDGE#fatal:}"
        has "Watari EL2: FATAL: " || verdict FAIL "no FATAL line"
        grep -F "FATAL:" "$LOG" | grep -qE "${W//./ }|${W}" || verdict FAIL "the FATAL line does not name '$W': $(grep -F 'FATAL:' "$LOG" | head -1)"
        has "USB-READER start" && verdict FAIL "the guest started after a FATAL"
        verdict PASS "refused at boot: $(grep -F 'FATAL:' "$LOG" | head -1 | sed 's/^.*FATAL: //')" ;;
esac
verdict FAIL "no judge"
