#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-usb-g2.sh: the watari-usb gate-G2 cases on the M1-like QEMU machine (-M virt,m1-like=on,wm1-usb=on,wm1-trace=on): the layer with
# `wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=0 wel2.usb.powered=0x7` and the real EDK2 test firmware WatariDwc3HostDxe (a --usbhost build, TEST ONLY).
# TEST-STRATEGY G2, USB-H, USB-J (host init against the DWC3 model of patches 0010 and 0011).
#
#   tools/m1bench/run-usb-g2.sh <case|all> [--layer wel2.bin] [--timeout S]
#   cases:
#     host-ok       HF-63=usb2-hs: expects "USB: dwc3 host ok", the lines "USB: dwc3 gfladj=... sbus0=... sbus1=..." and "USB: dwc3 u2=... u3=...",
#                   HCH=1, a port line with CCS=1, usbcmd_writes=0 and rs_set=0, no USBCMD-WRITE line, and only the three allowed DWC3 writes
#                   (DCTL 0xc704, GCTL 0xc110, GUSB2PHYCFG 0xc200) in the write log
#     host-late     F-56: no device at host init; `device_add usb-mouse` through the monitor during the hold: expects first PORTSC without CCS,
#                   then a port line "change@<ms>ms" and "CCS=1 ... ccs-seen=1", same write checks as host-ok
#     susphy-trial  only with a --usbhost-susphy-trial firmware (FD=): no device; after the SUSPHY clear a mouse is hot-added. Expects exactly
#                   two GUSB2PHYCFG writes (the second = the first without bit 6), "cleared at", then CCS=1. QEMU does NOT model SUSPHY:
#                   this proves our sequence only.
#     susphy-ccs    same firmware, a device from the start (HF-63=usb2-hs): expects "skipped, CCS seen" and the three writes of host-ok
#     reset-stuck   HF-55=core-reset-stuck (DCTL.CSFTRST never clears): expects "timeout dwc3-reset dctl=<v>" and usbcmd_writes=0
#     bad-id        HF-51=unsupported-id: expects "FAIL unsupported" and dwc3_writes=0 (nothing written)
#     refuse-dma    wel2.usb=dma: the layer refuses at boot (FATAL ... G3), no USB line
#     host-nogate   wel2.usb=host without wel2.usb.gate=G2: the layer refuses at boot (FATAL ... gate)
#   all           every case above, one QEMU after the other; exit 0 only if all PASS
# Each case prints "CASE <name> PASS|FAIL <why>" and the run directory (meta.txt, uart.txt, qemu.err). Exit 0 = PASS, 1 = FAIL, 2 = setup, 77 = no patched QEMU.
#
# The QEMU is the G2 build by default: QEMU=/private/tmp/watari-qemu-g2/build/qemu-system-aarch64 (attach its image first:
#   WATARI_QEMU_IMG="$WATARI_DATA/qemu-watari/work-g2.sparseimage" WATARI_QEMU_WORK=/private/tmp/watari-qemu-g2 tools/qemu-watari/build.sh).
# The firmware: FD=<file>, default $WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbhost-g2.fd. It is a --usbhost build of the normal firmware (not --bench:
# g1b runs its --usbprobe firmware the same way, with wel2.abi=fdt wel2.gfdt=build wel2.fb=layer). Build command if it is missing:
#   tools/build-edk2-m1.sh --bgr8 --usbhost      # -> $WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbhost.fd (copy or rename it, or pass FD=)
# The judge is the serial log and the model's own log. host-ok (and any case with --shot) also gives the guest a bench x8r8g8b8 panel
# (dtb-fixup.sh --fb 1024x768 + wel2.fb=guest: the F-46 result block lands in the bottom rows) and, during the 20 s hold, dumps it through the QEMU
# monitor (pmemsave) and converts it with tools/m1bench/fb2png.py (stdlib only): <run>/screen-hold.png (whole panel) and
# <run>/screen-block.png (the bottom 440 rows). --noshot turns this off (the old -nographic, no panel layout).
# Nothing is downloaded or installed; one QEMU at a time (a lock directory and a refusal while any qemu-system runs).
#
# Honest limits: QEMU TCG models the DWC3 from the ledger rows (HF-48..HF-63): a PASS is "bench-consistent", not a statement about the real M1.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-/private/tmp/watari-qemu-g2/build/qemu-system-aarch64}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    [ -n "${FD:-}" ] && PASS+=(FD="$FD")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

CASE="${1:-}"; [ -n "$CASE" ] || { sed -n 2,25p "$0"; exit 2; }
shift
LAYER_BIN=""; TMO=""; SHOT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --layer) LAYER_BIN="$2"; shift 2 ;;
        --timeout) TMO="$2"; shift 2 ;;
        --shot) SHOT=1; shift ;;
        --noshot) SHOT=0; shift ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

if [ "$CASE" = all ]; then
    RC=0
    for c in host-ok host-late reset-stuck bad-id refuse-dma host-nogate; do
        bash "$0" "$c" ${LAYER_BIN:+--layer "$LAYER_BIN"} ${TMO:+--timeout "$TMO"} ${SHOT:+--$([ "$SHOT" = 1 ] && echo shot || echo noshot)} || RC=1
    done
    [ "$RC" = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
    exit $RC
fi

[ -x "$QEMU" ] || { echo "SKIP: no G2 QEMU build at $QEMU (see the header of this script)"; exit 77; }
"$QEMU" -M virt,help 2>&1 | grep -q 'wm1-usb=' || { echo "SKIP: $QEMU has no wm1-usb option"; exit 77; }
[ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found" >&2; exit 2; }

HOSTARGS="wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=0 wel2.usb.powered=0x7"
VAR=""; ARGS="$HOSTARGS"; JUDGE=""
case "$CASE" in
    host-ok)     VAR="HF-63=usb2-hs"; JUDGE=hostok ;;
    host-late)   VAR="HF-63=none"; JUDGE=hostlate ;;
    susphy-trial) VAR="HF-63=none"; JUDGE=susphyclear ;;
    susphy-ccs)  VAR="HF-63=usb2-hs"; JUDGE=susphyskip ;;
    reset-stuck) VAR="HF-55=core-reset-stuck"; JUDGE=stuck ;;
    bad-id)      VAR="HF-51=unsupported-id"; JUDGE=badid ;;
    refuse-dma)  ARGS="wel2.usb=dma wel2.usb.powered=0x7"; JUDGE=fatal:G3 ;;
    host-nogate) ARGS="wel2.usb=host wel2.usb.powered=0x7"; JUDGE=fatal:wel2.usb.gate=G2 ;;
    *) echo "unknown case $CASE" >&2; exit 2 ;;
esac
TMO=${TMO:-900}
[ -z "$SHOT" ] && { [ "$CASE" = host-ok ] && SHOT=1 || SHOT=0; }
case "$CASE" in host-late|susphy-*) SHOT=1 ;; esac      # they need the monitor (hot add, shot after the hold started)
FBARG="wel2.fb=layer"; FBDTB=(); MONOPT=(-monitor none); SOCK=""
VERDICT_RE="Watari EL2: halted|USB: dwc3 host ok|USB: dwc3 host FAIL"
if [ "$SHOT" = 1 ]; then
    FBARG="wel2.fb=guest"; FBDTB=(--fb 1024x768)   # SOCK and MONOPT are set once $RUN exists (below)
    VERDICT_RE="Watari EL2: halted|USB: dwc3 host FAIL"   # host ok is not the end: wait for the hold line and the screenshot
fi
GUESTBIN="${FD:-$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbhost.fd}"
[ -f "$GUESTBIN" ] || { echo "ERROR: $GUESTBIN missing: tools/build-edk2-m1.sh --bgr8 --usbhost (then FD=<the .fd>)" >&2; exit 2; }

pgrep qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time)" >&2; exit 2; }
RUNS="${WM1_RUNS:-$WATARI_DATA/run/usb-g2}"
LOCK="$WATARI_DATA/run/m1like.lock"
mkdir -p "$RUNS"
mkdir "$LOCK" 2>/dev/null || { echo "ERROR: lock $LOCK exists (another bench run, or a stale lock: remove it by hand)" >&2; exit 2; }
QPID=""
cleanup() { [ -n "$QPID" ] && kill -0 "$QPID" 2>/dev/null && kill -9 "$QPID" 2>/dev/null; [ -n "$SOCK" ] && rm -f "$SOCK"; rmdir "$LOCK" 2>/dev/null; }
trap cleanup EXIT
trap 'exit 130' INT TERM
RUN="$RUNS/$CASE-$(date -u +%Y%m%dT%H%M%SZ)"
if [ "$SHOT" = 1 ]; then SOCK="$RUN/mon.sock"; MONOPT=(-monitor "unix:$SOCK,server,nowait"); fi
mkdir -p "$RUN"
RAM_BASE=0x800000000
GUEST=$(( RAM_BASE + 0x2000000 + 0x280000 ))

if [ -n "$LAYER_BIN" ]; then
    KERNEL="$LAYER_BIN"
else
    make -s -C "$ROOT/el2/boot" chain >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$ROOT/el2/boot/build-chain/wel2.bin"
fi
"$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" ${FBDTB[@]+"${FBDTB[@]}"} >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
DTB="$(cat "$RUN/dtb.path")"

CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on,wm1-usb=on${VAR:+,wm1-var=$VAR},wm1-trace=on" -cpu watari-m1
     -accel "tcg,thread=single" -smp 1 -m 1G -nographic -no-reboot -nic none -dtb "$DTB" -kernel "$KERNEL"
     -append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=trap wel2.abi=fdt wel2.gfdt=build ${FBARG} ${ARGS}"
     -device "loader,file=$GUESTBIN,addr=$(printf '0x%x' "$GUEST"),force-raw=on"
     -serial "file:$RUN/uart.txt" "${MONOPT[@]}")
{
    echo "case=$CASE"; echo "var=$VAR"; echo "layer_args=$ARGS"; echo "layer=$KERNEL"; echo "firmware=$GUESTBIN"
    echo "layer_sha256=$(shasum -a 256 "$KERNEL" | cut -d' ' -f1)"
    echo "firmware_sha256=$(shasum -a 256 "$GUESTBIN" | cut -d' ' -f1)"
    echo "commit=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
    echo "command=${CMD[*]}"
} >"$RUN/meta.txt"
: >"$RUN/uart.txt"
"${CMD[@]}" >"$RUN/qemu.out" 2>"$RUN/qemu.err" &
QPID=$!
TIMED_OUT=0; SHOTDONE=0
for i in $(seq 1 $(( TMO * 10 ))); do
    kill -0 "$QPID" 2>/dev/null || break
    if [ $(( i % 10 )) = 0 ]; then
        # the layer halts after a FATAL; the host driver prints its verdict and EDK2 would boot on: stop once the verdict (or the halt) is in the log
        if [ "$SHOT" = 1 ] && [ "$SHOTDONE" = 0 ] && grep -qaF "USB: host init done, holding" "$RUN/uart.txt" 2>/dev/null; then
            sleep 2   # the block is painted before the hold line; give the panel a moment anyway
            if [ "$CASE" = susphy-trial ] || [ "$CASE" = susphy-ccs ]; then
                # the trial acts 10 s into the hold
                for _ in $(seq 1 120); do grep -qaE "susphy trial: (U2 |skipped)" "$RUN/uart.txt" && break; sleep 0.5; done
                sleep 1
            fi
            if [ "$CASE" = host-late ] || [ "$CASE" = susphy-trial ]; then
                /usr/bin/python3 -I "$HERE/qmon.py" "$SOCK" "device_add usb-mouse" "info usb" >"$RUN/monitor.log" 2>&1
                for _ in $(seq 1 30); do grep -qaF "change@" "$RUN/uart.txt" && break; sleep 0.5; done
                sleep 3
            fi
            U() { tr -d '\r' <"$RUN/uart.txt"; }
            FB=$(U | sed -n 's/^Watari EL2: framebuffer at \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
            FW=$(U | sed -n 's/^Watari EL2:   width  = \([0-9]*\).*/\1/p' | head -1)
            FH=$(U | sed -n 's/^Watari EL2:   height = \([0-9]*\).*/\1/p' | head -1)
            FS=$(U | sed -n 's/^Watari EL2:   stride = \([0-9]*\).*/\1/p' | head -1)
            RE=$(U | sed -n 's/^Watari EL2:   RAM end = \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
            if [ -z "$RE" ] || [ -z "$FB" ] || [ $(( RE )) -gt $(( FB )) ]; then
                echo "guest RAM end ${RE:-?} is not below the panel base ${FB:-?}: the panel would be guest memory, no screenshot" >"$RUN/shot.log"
            elif [ -n "$FB" ] && [ -n "$FW" ] && [ -n "$FH" ] && [ -n "$FS" ]; then
                /usr/bin/python3 -I "$HERE/fb2png.py" "$SOCK" "$FB" "$FW" "$FH" "$FS" x8r8g8b8 "$RUN/screen-hold.png" "$RUN/screen-block.png" 440 >"$RUN/shot.log" 2>&1 || echo "shot failed, see $RUN/shot.log" >&2
            else
                echo "no framebuffer line in the layer log: no screenshot" >"$RUN/shot.log"
            fi
            SHOTDONE=1
        fi
        if [ "$SHOTDONE" = 1 ] || grep -qaE "$VERDICT_RE" "$RUN/uart.txt" 2>/dev/null; then sleep 2; break; fi
    fi
    sleep 0.1
done
# SIGTERM first: QEMU then exits normally and the model prints its counter line (atexit); SIGKILL only if it does not go
if kill -0 "$QPID" 2>/dev/null; then
    kill "$QPID" 2>/dev/null
    for i in $(seq 1 50); do kill -0 "$QPID" 2>/dev/null || break; sleep 0.1; done
    kill -0 "$QPID" 2>/dev/null && { kill -9 "$QPID" 2>/dev/null; TIMED_OUT=1; }
fi
wait "$QPID" 2>/dev/null
QRC=$?
[ -n "$SOCK" ] && rm -f "$SOCK"
echo "qemu_rc=$QRC" >>"$RUN/meta.txt"; echo "timed_out=$TIMED_OUT" >>"$RUN/meta.txt"
tr -d '\r' <"$RUN/uart.txt" >"$RUN/uart.tmp" && mv "$RUN/uart.tmp" "$RUN/uart.txt"
LOG="$RUN/uart.txt"; ERR="$RUN/qemu.err"

verdict() { echo "CASE $CASE $1 $2"; echo "run: $RUN"; [ "$1" = PASS ]; exit $(( $? )); }
dwc3_offsets_ok() {
    local bad
    bad="$(grep -a '^WM1-DWC3 W off=' "$ERR" | sed -n 's/^WM1-DWC3 W off=0x\([0-9a-fA-F]*\) .*/\1/p' | tr 'A-F' 'a-f' | sort -u | grep -vxE '(0)*c704|(0)*c110|(0)*c200' | tr '\n' ' ')"
    [ -z "$bad" ] || verdict FAIL "writes at offsets other than 0xc704, 0xc110, 0xc200: $bad"
    grep -aq '^WM1-DWC3 W off=0x' "$ERR" || verdict FAIL "no write log line in qemu.err (wm1-trace)"
}
has() { grep -aqF -- "$1" "$LOG"; }
hasre() { grep -aqE -- "$1" "$LOG"; }
# value of a counter of the model's exit line (WM1-DWC3 xhci_reads=... usbcmd_writes=N ...); empty when the line is missing
counter() { grep -a '^WM1-DWC3 xhci_reads=' "$ERR" | tail -1 | sed -n "s/.* $1=\([0-9]*\).*/\1/p"; }

# common to the cases where the layer boots the firmware: no FATAL, no guest abort, the counter line exists and USBCMD was never written
common() {
    has "Watari EL2: FATAL" && verdict FAIL "a FATAL line in the layer log: $(grep -aF 'FATAL' "$LOG" | head -1)"
    has "unhandled guest data abort" && verdict FAIL "a guest abort (an access the layer refused)"
    [ -n "$(counter usbcmd_writes)" ] || verdict FAIL "no 'WM1-DWC3 xhci_reads=' counter line in qemu.err (QEMU killed hard, or an old QEMU build without patch 0011)"
    grep -aq "USBCMD-WRITE" "$ERR" && verdict FAIL "USBCMD was written: $(grep -a 'USBCMD-WRITE' "$ERR" | head -1)"
    [ "$(counter usbcmd_writes)" = 0 ] || verdict FAIL "usbcmd_writes=$(counter usbcmd_writes), expected 0"
    [ "$(counter rs_set)" = 0 ] || verdict FAIL "rs_set=$(counter rs_set), expected 0"
}

case "$JUDGE" in
    hostok)
        common
        has "USB: dwc3 host ok" || verdict FAIL "no 'USB: dwc3 host ok' line (see $LOG)"
        has "USB: dwc3 reset ok" || verdict FAIL "no 'dwc3 reset ok' line"
        has "prtcapdir=host" || verdict FAIL "no 'prtcapdir=host' line"
        hasre "USB: dwc3 gfladj=[^ ]+ sbus0=[^ ]+ sbus1=[^ ]+" || verdict FAIL "no 'USB: dwc3 gfladj=... sbus0=... sbus1=...' line"
        hasre "USB: dwc3 u2=[^ ]+ u3=[^ ]+" || verdict FAIL "no 'USB: dwc3 u2=... u3=...' line"
        has "HCH=1" || verdict FAIL "no 'HCH=1' in the xhci line"
        hasre "port[0-9]+ CCS=1" || verdict FAIL "no port line with CCS=1 (HF-63=usb2-hs should show a device)"
        has "FAIL" && verdict FAIL "a FAIL line: $(grep -aF 'FAIL' "$LOG" | head -1)"
        dwc3_offsets_ok
        [ "$SHOT" = 1 ] && { [ -s "$RUN/screen-hold.png" ] || verdict FAIL "no screenshot (see $RUN/shot.log)"; }
        verdict PASS "host ok, HCH=1, CCS=1 on a port, usbcmd_writes=0, rs_set=0, DWC3 writes only at c704/c110/c200 (dwc3_writes=$(counter dwc3_writes), core_resets=$(counter core_resets), phy_resets=$(counter phy_resets))" ;;
    hostlate)
        common
        has "USB: dwc3 host ok" || verdict FAIL "no 'USB: dwc3 host ok' line (see $LOG)"
        hasre "port[0-9]+ usb2 first=[0-9a-f]{8} latest=[0-9a-f]{8} no change" || verdict FAIL "no first 'usb2 ... no change' line"
        hasre "port[0-9]+ usb2 first=[0-9a-f]{8} latest=[0-9a-f]{8} change@[0-9]+ms" || verdict FAIL "the hot-added device was not reported (see $RUN/monitor.log)"
        hasre "port[0-9]+ CCS=1 .*ccs-seen=1 csc-seen=1 nodata-seen=0" || verdict FAIL "no 'CCS=1 ... ccs-seen=1 csc-seen=1' line"
        has "longest not sampled" || verdict FAIL "no 'ports read ... longest not sampled' line"
        has "FAIL" && verdict FAIL "a FAIL line: $(grep -aF 'FAIL' "$LOG" | head -1)"
        dwc3_offsets_ok
        [ -s "$RUN/screen-hold.png" ] || verdict FAIL "no screenshot (see $RUN/shot.log)"
        verdict PASS "late connect seen: $(grep -aE 'change@[0-9]+ms' "$LOG" | head -1 | sed 's/^.*USB: //')" ;;
    susphyclear)
        common
        has "USB: dwc3 host ok" || verdict FAIL "no 'USB: dwc3 host ok' line (see $LOG)"
        hasre "susphy trial: U2 00002440 -> 00002400, cleared at [0-9]+ms" || verdict FAIL "no 'U2 00002440 -> 00002400, cleared at' line"
        hasre "susphy trial: PP at-clear=11 now=11" || verdict FAIL "no PP line"
        hasre "port[0-9]+ CCS=1 .*ccs-seen=1" || verdict FAIL "the device added after the clear was not seen"
        dwc3_offsets_ok
        W="$(grep -a '^WM1-DWC3 W off=0x0*c200 ' "$ERR" | sed 's/.*val=0x0*//' | tr '\n' ' ')"
        [ "$W" = "2440 2400 " ] || verdict FAIL "GUSB2PHYCFG writes are '$W', expected '2440 2400'"
        [ "$(counter dwc3_writes)" = 4 ] || verdict FAIL "dwc3_writes=$(counter dwc3_writes), expected 4"
        verdict PASS "one extra write (c200: 2440 -> 2400), then CCS=1 on the hot-added device; QEMU does not model SUSPHY" ;;
    susphyskip)
        common
        has "susphy trial: skipped, CCS seen in phase 1, no write" || verdict FAIL "no 'skipped' line (see $LOG)"
        dwc3_offsets_ok
        [ "$(counter dwc3_writes)" = 3 ] || verdict FAIL "dwc3_writes=$(counter dwc3_writes), expected 3"
        verdict PASS "CCS in phase 1: no extra write (dwc3_writes=3)" ;;
    stuck)
        common
        has "timeout dwc3-reset dctl=" || verdict FAIL "no 'timeout dwc3-reset dctl=' line (see $LOG)"
        has "USB: dwc3 host ok" && verdict FAIL "host ok although the reset bits were stuck"
        verdict PASS "timeout dwc3-reset reported, usbcmd_writes=0: $(grep -aF 'timeout dwc3-reset dctl=' "$LOG" | head -1 | sed 's/^.*USB: //')" ;;
    badid)
        common
        has "FAIL unsupported" || verdict FAIL "no 'FAIL unsupported' line (see $LOG)"
        has "USB: dwc3 host ok" && verdict FAIL "host ok with an unsupported id"
        [ "$(counter dwc3_writes)" = 0 ] || verdict FAIL "dwc3_writes=$(counter dwc3_writes), expected 0 (nothing may be written before the id check)"
        verdict PASS "unsupported id refused, dwc3_writes=0: $(grep -aF 'FAIL unsupported' "$LOG" | head -1 | sed 's/^.*USB: //')" ;;
    fatal:*)
        W="${JUDGE#fatal:}"
        has "Watari EL2: FATAL: " || verdict FAIL "no FATAL line (see $LOG)"
        grep -aF "FATAL:" "$LOG" | grep -qE "${W//./ }|${W}" || verdict FAIL "the FATAL line does not name '$W': $(grep -aF 'FATAL:' "$LOG" | head -1)"
        has "USB: dwc3" && verdict FAIL "the firmware ran its USB init after a FATAL"
        verdict PASS "refused at boot: $(grep -aF 'FATAL:' "$LOG" | head -1 | sed 's/^.*FATAL: //')" ;;
esac
verdict FAIL "no judge"
