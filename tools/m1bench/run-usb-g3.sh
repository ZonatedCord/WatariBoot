#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-usb-g3.sh: the watari-usb gate-G3 cases on the M1-like QEMU machine (-M virt,m1-like=on,wm1-usb=on,wm1-trace=on): the G3 TEST build
# of the layer (make -C el2/boot chain-usbg3), the real EDK2 test firmware of a --usbg3 build (WatariUsbRoReadDxe + XhciDxe + UsbBusDxe)
# and a virtual `usb-storage` stick on the modelled xHCI behind the two modelled DARTs. The stick is a new file made by usb-g3-stick.py
# under $WATARI_DATA/run-g3-u1, attached WRITABLE (so a write would show) on root port 1 (port=1: without it QEMU inserts a usb-hub of its
# own; hubs are tested on purpose by the g3-hubs case).
#
#   tools/m1bench/run-usb-g3.sh <case|all> [--timeout S]
#   cases:
#     g3-hubs        the stick behind TWO nested hubs (usb-hub at port 1, usb-hub at 1.1, stick at 1.1.1), then the checks of g3-ok.
#                    QEMU's usb-hub is a full-speed (USB 1.1) hub: a real dock's high-speed hubs are not modelled
#     g3-setbypass   HF-33=unlocked-translate-empty: the DART starts translating, so the driver must WRITE the bypass bits (verdict
#                    can-set-bypass), then the same checks as g3-ok
#     g3-ok          dma, coherent: DART bypass set, xHCI registered and run, block 0 and the first 64 MiB (3 runs) with SHA-256 and CRC-32
#                    equal to the host-computed ones, coherency probe PASS, rs_set>0, DART faults none, stick file unchanged, screenshot
#     g3-noncoherent the same with wel2.usb.dmatype=noncoherent
#     g3-host        the same firmware with wel2.usb=host (gate G2): the driver touches nothing, usbcmd_writes=0, rs_set=0
#     dart-locked    HF-33=locked-translate-empty: stops at the DART verdict, no xHCI registered, usbcmd_writes=0, rs_set=0
#     ac64-off       HF-53=ac64-off: stops at AC64, no xHCI registered, rs_set=0
#     trunc32        HF-32=trunc32 (bypass drops address bits above 32): no block is reported as read
#     refuse-dma     the PRODUCTION layer (make -C el2/boot chain) with the dma command line: FATAL at boot, rs_set=0
#   all            every case above; exit 0 only if all PASS
#
#   G3 LADDER firmware (--usbg3-ladder, docs/adr/draft-usb-host-ladder.md), controller 1: needs a QEMU with the wm1-usb-ctl1 option
#   (patch 0013; default binary /private/tmp/watari-qemu-ladder/build/qemu-system-aarch64), default firmware
#   $WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbg3-ladder.fd, runs under $WATARI_DATA/run-g3-ladder:
#     ladder-ok       stick on port 1: rung A wins, stick test as g3-ok
#     ladder-hubs     the stick behind two hubs: rung A wins, both hubs and the stick enumerated
#     ladder-kbd      a device that is not storage (usb-kbd, standing for a board as USB gadget): listed, no stick test, no 30 s wait
#     ladder-none     no device, no PHY token: A and B run, C not allowed, "not fixed by these sequences", no PHY write
#     ladder-none-phy no device, wel2.usb.phy=host: A, B, C run; the PHY writes are exactly the ADR's, in order
#     ladder-b        wel2.usb.rung=B alone with the stick
#     ladder-c        wel2.usb.rung=C alone with the stick (PHY cycle first)
#     ladder-ctl0     the ladder firmware given controller 0: refuses, the controller never runs
#   ladder          every ladder case
#   The bench cannot make a device appear on B or C only: its modelled port connects whatever the init sequence did (host-tested).
# Exit 0 = PASS, 1 = FAIL, 2 = setup, 77 = no patched QEMU. One QEMU at a time (lock directory). QEMU, FD and WATARI_DATA as in run-usb-g2.sh;
# the default firmware is $WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbg3.fd (tools/build-edk2-m1.sh --bgr8 --usbg3). Nothing is downloaded.
#
# Honest limits: QEMU TCG has no caches and its DWC3 / DART are our models of ledger rows: a PASS is "bench-consistent", it says nothing about
# coherency, the bypass width, the real PHY / VBUS or the DART lock of the M1.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    [ -n "${FD:-}" ] && PASS+=(FD="$FD")
    [ -n "${STICK_IMAGE:-}" ] && PASS+=(STICK_IMAGE="$STICK_IMAGE")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

CASE="${1:-}"; [ -n "$CASE" ] || { sed -n 2,23p "$0"; exit 2; }
shift
TMO=900
while [ $# -gt 0 ]; do
    case "$1" in
        --timeout) TMO="$2"; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

if [ "$CASE" = all ]; then
    RC=0
    for c in g3-ok g3-hubs g3-setbypass g3-noncoherent g3-host dart-locked ac64-off trunc32 refuse-dma; do
        bash "$0" "$c" --timeout "$TMO" || RC=1
    done
    [ "$RC" = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
    exit $RC
fi

if [ "$CASE" = ladder ]; then
    RC=0
    for c in ladder-ok ladder-hubs ladder-kbd ladder-none ladder-none-phy ladder-b ladder-c ladder-ctl0; do
        bash "$0" "$c" --timeout "$TMO" || RC=1
    done
    [ "$RC" = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
    exit $RC
fi

case "$CASE" in
    ladder-*) QEMU="${QEMU:-/private/tmp/watari-qemu-ladder/build/qemu-system-aarch64}" ;;
    *) QEMU="${QEMU:-/private/tmp/watari-qemu-g2/build/qemu-system-aarch64}" ;;
esac
[ -x "$QEMU" ] || { echo "SKIP: no G2 QEMU build at $QEMU (see the header of this script)"; exit 77; }
"$QEMU" -M virt,help 2>&1 | grep -q 'wm1-usb=' || { echo "SKIP: $QEMU has no wm1-usb option"; exit 77; }
[ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found" >&2; exit 2; }

DMAARGS="wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=0 wel2.usb.powered=0x7"
HUBS=0; DEV=stick; UCTL=""; LADARGS="wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=1 wel2.usb.powered=0x7"
VAR=""; ARGS="$DMAARGS"; LAYER=chain-usbg3; SHOT=0; VERDICT_RE="Watari EL2: halted|USB: g3 done|Synchronous Exception"
case "$CASE" in
    g3-ok)          SHOT=1 ;;
    g3-hubs)        SHOT=1; HUBS=1 ;;
    g3-setbypass)   VAR="HF-33=unlocked-translate-empty" ;;
    g3-noncoherent) ARGS="$DMAARGS wel2.usb.dmatype=noncoherent" ;;
    g3-host)        ARGS="wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=0 wel2.usb.powered=0x7"; VERDICT_RE="Watari EL2: halted|is not dma: nothing touched" ;;
    dart-locked)    VAR="HF-33=locked-translate-empty" ;;
    ac64-off)       VAR="HF-53=ac64-off" ;;
    trunc32)        VAR="HF-32=trunc32" ;;
    refuse-dma)     LAYER=chain; VERDICT_RE="Watari EL2: halted" ;;
    ladder-ok)       SHOT=1; ARGS="$LADARGS wel2.usb.rung=all" ;;
    ladder-hubs)     SHOT=1; HUBS=1; ARGS="$LADARGS wel2.usb.rung=all" ;;
    ladder-kbd)      SHOT=1; DEV=kbd; ARGS="$LADARGS wel2.usb.rung=all" ;;
    ladder-none)     SHOT=1; DEV=none; ARGS="$LADARGS wel2.usb.rung=all" ;;
    ladder-none-phy) SHOT=1; DEV=none; ARGS="$LADARGS wel2.usb.rung=all wel2.usb.phy=host" ;;
    ladder-b)        SHOT=1; ARGS="$LADARGS wel2.usb.rung=B" ;;
    ladder-c)        SHOT=1; ARGS="$LADARGS wel2.usb.rung=C wel2.usb.phy=host" ;;
    ladder-ctl0)     ARGS="$DMAARGS" ;;
    *) echo "unknown case $CASE" >&2; exit 2 ;;
esac
case "$CASE" in ladder-ctl0) ;; ladder-*) UCTL=",wm1-usb-ctl1=on" ;; esac
FBARG="wel2.fb=layer"; FBDTB=(); MONOPT=(-monitor none); SOCK=""
if [ "$SHOT" = 1 ]; then FBARG="wel2.fb=guest"; FBDTB=(--fb 1024x768); fi
case "$CASE" in ladder-*) DEFFD=WATARI_M1_EFI-bgr8-usbg3-ladder.fd ;; *) DEFFD=WATARI_M1_EFI-bgr8-usbg3.fd ;; esac
GUESTBIN="${FD:-$WATARI_DATA/build-m1/$DEFFD}"
[ -f "$GUESTBIN" ] || { echo "ERROR: $GUESTBIN missing: tools/build-edk2-m1.sh --bgr8 --usbg3" >&2; exit 2; }

pgrep qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time)" >&2; exit 2; }
case "$CASE" in ladder-*) DEFRUNS=run-g3-ladder ;; *) DEFRUNS=run-g3-u1 ;; esac
RUNS="${WM1_RUNS:-$WATARI_DATA/$DEFRUNS}"
LOCK="$WATARI_DATA/run/m1like.lock"
mkdir -p "$WATARI_DATA/run"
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

make -s -C "$ROOT/el2/boot" "$LAYER" >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
KERNEL="$ROOT/el2/boot/build-$([ "$LAYER" = chain ] && echo chain || echo usbg3-chain)/wel2.bin"
STICK="$RUN/stick.img"
# STICK_IMAGE=<file>: run on a copy of that image (e.g. the Setup stick image) instead of the generated stick; the file itself is not attached.
{ if [ -n "${STICK_IMAGE:-}" ]; then cp -c "$STICK_IMAGE" "$STICK" 2>/dev/null || cp "$STICK_IMAGE" "$STICK"; else /usr/bin/python3 -I "$HERE/usb-g3-stick.py" make "$STICK"; fi; } && /usr/bin/python3 -I "$HERE/usb-g3-stick.py" expect "$STICK" >"$RUN/expect.txt" || { echo "ERROR: stick image" >&2; exit 2; }
exp() { sed -n "s/^$1=//p" "$RUN/expect.txt"; }
"$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" ${FBDTB[@]+"${FBDTB[@]}"} >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
DTB="$(cat "$RUN/dtb.path")"

# The stick is WRITABLE (a throwaway file of this run), so that a write by the guest would change it; every SCSI command is traced too.
if [ "$HUBS" = 1 ]; then
    USBDEV=(-device usb-hub,port=1 -device usb-hub,port=1.1 -device usb-storage,drive=stick,port=1.1.1)
else
    USBDEV=(-device usb-storage,drive=stick,port=1)
fi
[ "$DEV" = kbd ] && USBDEV=(-device usb-kbd,port=1)
[ "$DEV" = none ] && USBDEV=()
# -global slots: the modelled controller would otherwise offer ONE device slot (HCSPARAMS1.MaxSlots = 1), enough for a stick alone, not
# for hubs [verified: bench 2026-12-21, "Enable Slot Failed" behind a hub]. The M1's own MaxSlots is not known [hypothesis: enough].
CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on,wm1-usb=on${UCTL}${VAR:+,wm1-var=$VAR},wm1-trace=on" -cpu watari-m1
     -accel "tcg,thread=single" -smp 1 -m 1G -nographic -no-reboot -nic none -dtb "$DTB" -kernel "$KERNEL"
     -append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=trap wel2.abi=fdt wel2.gfdt=build ${FBARG} ${ARGS}"
     -drive "if=none,id=stick,file=$STICK,format=raw" ${USBDEV[@]+"${USBDEV[@]}"}
     -trace scsi_req_parsed -D "$RUN/scsi.log"
     -global sysbus-xhci.slots=64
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
        if [ "$SHOT" = 1 ] && [ "$SHOTDONE" = 0 ] && grep -qaF "USB: g3 done" "$RUN/uart.txt" 2>/dev/null; then
            sleep 5   # the block is painted again after the last line: give the hold loop a moment
            U() { tr -d '\r' <"$RUN/uart.txt"; }
            FB=$(U | sed -n 's/^Watari EL2: framebuffer at \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
            FW=$(U | sed -n 's/^Watari EL2:   width  = \([0-9]*\).*/\1/p' | head -1)
            FH=$(U | sed -n 's/^Watari EL2:   height = \([0-9]*\).*/\1/p' | head -1)
            FS=$(U | sed -n 's/^Watari EL2:   stride = \([0-9]*\).*/\1/p' | head -1)
            RE=$(U | sed -n 's/^Watari EL2:   RAM end = \(0x[0-9a-fA-F]*\).*/\1/p' | head -1)
            if [ -z "$RE" ] || [ -z "$FB" ] || [ $(( RE )) -gt $(( FB )) ]; then
                echo "guest RAM end ${RE:-?} is not below the panel base ${FB:-?}: the panel would be guest memory, no screenshot" >"$RUN/shot.log"
            elif [ -n "$FB" ] && [ -n "$FW" ] && [ -n "$FH" ] && [ -n "$FS" ]; then
                /usr/bin/python3 -I "$HERE/fb2png.py" "$SOCK" "$FB" "$FW" "$FH" "$FS" x8r8g8b8 "$RUN/screen-hold.png" "$RUN/screen-block.png" 500 >"$RUN/shot.log" 2>&1 || echo "shot failed, see $RUN/shot.log" >&2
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
has() { grep -aqF -- "$1" "$LOG"; }
hasi() { grep -aqiF -- "$1" "$LOG"; }           # EDK2 prints %x in upper case
hasre() { grep -aqE -- "$1" "$LOG"; }
counter() { grep -a '^WM1-DWC3 xhci_reads=' "$ERR" | tail -1 | sed -n "s/.* $1=\([0-9]*\).*/\1/p"; }
norun() {
    [ "$(counter usbcmd_writes)" = 0 ] || verdict FAIL "usbcmd_writes=$(counter usbcmd_writes), expected 0"
    [ "$(counter rs_set)" = 0 ] || verdict FAIL "rs_set=$(counter rs_set), expected 0"
}
# the stick file is byte-identical after the run, whatever happened
[ "$(shasum -a 256 "$STICK" | cut -d' ' -f1)" = "$(exp all)" ] || verdict FAIL "the stick image changed"
[ -n "$(counter usbcmd_writes)" ] || verdict FAIL "no 'WM1-DWC3 xhci_reads=' counter line in qemu.err"
has "unhandled guest data abort" && verdict FAIL "a guest abort (an access the layer refused)"
has "Synchronous Exception" && verdict FAIL "the firmware crashed: $(grep -a 'GUEST EXC' "$LOG" | head -1)"
# every SCSI command the stick received: only the five read ones (TEST UNIT READY 0, REQUEST SENSE 3, INQUIRY 18, READ CAPACITY 37, READ(10) 40)
OPS="$(sed -n 's/.*scsi_req_parsed .* command \([0-9]*\) .*/\1/p' "$RUN/scsi.log" 2>/dev/null | sort -n | uniq | tr '\n' ' ')"
for o in $OPS; do case "$o" in 0|3|18|37|40) ;; *) verdict FAIL "SCSI opcode $o (decimal) was sent to the stick" ;; esac; done

case "$CASE" in
    g3-ok|g3-hubs|g3-setbypass|g3-noncoherent)
        case " $OPS" in *" 40 "*) ;; *) verdict FAIL "the SCSI trace holds no READ(10): the trace cannot prove anything ($OPS)" ;; esac
        [ "$CASE" = g3-hubs ] && { hasre "USB: enum interfaces=3 hubs=2 storage=1 " || verdict FAIL "not behind two hubs: $(grep -a 'USB: enum' "$LOG" | head -1)"; }
        hasre "USB: stop Success usbcmd=[0-9A-Fa-f]+ usbsts=[0-9A-Fa-f]+ halted" || verdict FAIL "the controller was not stopped: $(grep -a 'USB: stop' "$LOG" | head -1)"
        [ "$CASE" = g3-setbypass ] && { has "USB: dart verdict=can-set-bypass" || verdict FAIL "verdict is not can-set-bypass"; }
        has "Watari EL2: FATAL" && verdict FAIL "FATAL: $(grep -aF FATAL "$LOG" | head -1)"
        has "Watari EL2: WEL2-USB-G3-TEST-BUILD" || verdict FAIL "not the G3 layer build"
        has "USB: dart verdict=" || verdict FAIL "no DART verdict line"
        has "USB: bypass set, xhci registered Success" || verdict FAIL "xHCI not registered"
        hasi "USB: b0=$(exp b0)" || verdict FAIL "block 0 SHA-256 differs from the host's $(exp b0)"
        hasi "USB: block0 crc32=$(exp b0crc) " || verdict FAIL "block 0 CRC-32 differs from the host's $(exp b0crc)"
        for n in 1 2 3; do
            hasi "USB: h$n=$(exp region)" || verdict FAIL "run $n: region SHA-256 differs from the host's $(exp region)"
            hasi "USB: run$n crc32=$(exp regioncrc) bytes=67108864 " || verdict FAIL "run $n: CRC-32 / byte count differ"
        done
        hasre "USB: coherency [a-z]+ cached 55=512 aa=0 inval 55=512 aa=0 PASS" || verdict FAIL "coherency probe not PASS"
        W=coherent; [ "$CASE" = g3-noncoherent ] && W=noncoherent
        has "dma-type=$W" || verdict FAIL "dma-type is not $W"
        has "FAIL" && verdict FAIL "a FAIL line: $(grep -aF FAIL "$LOG" | head -1)"
        [ "$(counter rs_set)" -gt 0 ] || verdict FAIL "rs_set=$(counter rs_set): the controller never ran"
        [ "$(counter dma_fault)" = 0 ] || verdict FAIL "dma_fault=$(counter dma_fault)"
        [ "$SHOT" = 1 ] && { [ -s "$RUN/screen-hold.png" ] || verdict FAIL "no screenshot (see $RUN/shot.log)"; }
        verdict PASS "block 0 and 3 x 64 MiB equal to the host's (sha256 $(exp region | cut -c1-16)...), coherency PASS, rs_set=$(counter rs_set) dma_ok=$(counter dma_ok) dma_fault=0, stick unchanged (writable), SCSI opcodes: $OPS, controller halted" ;;
    g3-host)
        has "Watari EL2: FATAL" && verdict FAIL "FATAL: $(grep -aF FATAL "$LOG" | head -1)"
        has "is not dma: nothing touched" || verdict FAIL "no 'not dma' line"
        norun
        verdict PASS "mode host: nothing touched, usbcmd_writes=0 rs_set=0" ;;
    dart-locked|ac64-off)
        has "USB: g3 STOP" || verdict FAIL "no 'USB: g3 STOP' line"
        has "xhci registered" && verdict FAIL "an xHCI was registered"
        has "USB: stop " && verdict FAIL "a stop line although no xHCI was registered"
        has "dcbaap=" && verdict FAIL "ring lines although no xHCI was registered"
        [ "$CASE" = dart-locked ] && { has "USB: dart verdict=locked-translating" || verdict FAIL "verdict is not locked-translating"; }
        [ "$CASE" = ac64-off ] && { has "AC64=0" || verdict FAIL "not stopped at AC64"; }
        has "USB: b0=" && verdict FAIL "a block was read"
        norun
        verdict PASS "$(grep -aF 'USB: g3 STOP' "$LOG" | head -1 | sed 's/^.*USB: //'), rs_set=0" ;;
    trunc32)
        has "USB: b0=" && verdict FAIL "a block was reported read although the bus drops address bits"
        has "USB: g3 done" || verdict FAIL "the driver did not finish"
        verdict PASS "no block read: $(grep -a 'USB: stick' "$LOG" | head -1 | sed 's/^.*USB: //'), dma_fault=$(counter dma_fault)" ;;
    ladder-*)
        has "Watari EL2: FATAL" && verdict FAIL "FATAL: $(grep -aF FATAL "$LOG" | head -1)"
        has "USB: g3 done" || verdict FAIL "the driver did not finish"
        RES="$(grep -a 'USB: RESULT' "$LOG" | head -1 | sed 's/^.*USB: //')"
        phyw() { grep -aE '^WM1-USBPHY w (phy|pipe) ' "$ERR" | awk '{ print $3 "+" $4 "=" $5 }' | tr '\n' ' '; }
        if [ "$CASE" = ladder-ctl0 ]; then
            has "USB: ladder REFUSED: controller is not 1" || verdict FAIL "no refusal line"
            has "USB: RESULT no rung ran" || verdict FAIL "no result line: $RES"
            norun
            verdict PASS "controller 0 refused, usbcmd_writes=0 rs_set=0"
        fi
        has "NOT HALTED" && verdict FAIL "not halted: $(grep -a 'NOT HALTED' "$LOG" | head -1)"
        has "FAIL" && verdict FAIL "a FAIL line: $(grep -aF FAIL "$LOG" | head -1)"
        [ "$(counter rs_set)" -gt 0 ] || verdict FAIL "rs_set=$(counter rs_set): the controller never ran"
        [ "$(counter dma_fault)" = 0 ] || verdict FAIL "dma_fault=$(counter dma_fault)"
        WANTPHY="pipe+1c=00000000 pipe+1c=00000010 phy+00=00000004 phy+04=00000008 phy+04=0000000a phy+04=0000000b phy+04=0000000b phy+1c=60000000 phy+08=0000000f phy+04=00000003 phy+04=00000002 phy+04=00000000 phy+04=00000004 phy+1c=00000000 phy+00=00000002 phy+08=0000700f pipe+1c=00000000 pipe+1c=00000001 "
        case "$CASE" in
            ladder-none-phy|ladder-c) [ "$(phyw)" = "$WANTPHY" ] || verdict FAIL "PHY writes: $(phyw)" ;;
            *) [ -z "$(phyw)" ] || verdict FAIL "PHY written without rung C: $(phyw)" ;;
        esac
        stickok() {
            hasi "USB: b0=$(exp b0)" || verdict FAIL "block 0 SHA-256 differs"
            for n in 1 2 3; do hasi "USB: h$n=$(exp region)" || verdict FAIL "run $n: region SHA-256 differs"; done
        }
        case "$CASE" in
            ladder-ok|ladder-hubs)
                has "USB: RESULT rung A (u-boot order) shows a device" || verdict FAIL "result: $RES"
                hasre "USB: dev [0-9A-Fa-f]{4}:[0-9A-Fa-f]{4} speed=(fs|hs|ss) " || verdict FAIL "no device line with a speed: $(grep -a 'USB: dev' "$LOG" | head -1)"
                has "USB: B regs" && verdict FAIL "rung B ran after a win"
                [ "$CASE" = ladder-hubs ] && { hasre "USB: enum interfaces=3 hubs=2 storage=1 " || verdict FAIL "not behind two hubs"; }
                stickok ;;
            ladder-kbd)
                has "USB: RESULT rung A (u-boot order) shows a device" || verdict FAIL "result: $RES"
                hasre "USB: dev 0627:0001 speed=(fs|hs) " || verdict FAIL "the keyboard is not listed: $(grep -a 'USB: dev' "$LOG" | head -1)"
                has "USB: no mass storage: no stick test" || verdict FAIL "no 'no stick test' line"
                W=$(sed -n 's/.*USB: enum .* after \([0-9]*\) ms.*/\1/p' "$LOG" | head -1)
                [ -n "$W" ] && [ "$W" -lt 20000 ] || verdict FAIL "waited ${W:-?} ms for storage" ;;
            ladder-none)
                has "USB: RESULT not fixed by these sequences: no CCS on A B" || verdict FAIL "result: $RES"
                has "USB: rung C not allowed" || verdict FAIL "no 'rung C not allowed' line"
                [ "$(grep -ac 'CCS=no in 10 s, halted' "$LOG")" -ge 2 ] || verdict FAIL "not two rungs watched and halted" ;;
            ladder-none-phy)
                has "USB: RESULT not fixed by these sequences: no CCS on A B C" || verdict FAIL "result: $RES"
                has "USB: phy usbctl=" || verdict FAIL "the PHY words were not printed before the cycle" ;;
            ladder-b)
                has "USB: RESULT rung B alone shows a device" || verdict FAIL "result: $RES"
                has "USB: A regs" && verdict FAIL "rung A ran"
                stickok ;;
            ladder-c)
                has "USB: RESULT rung C alone shows a device" || verdict FAIL "result: $RES"
                has "USB: B regs" && verdict FAIL "rung B ran"
                stickok ;;
        esac
        verdict PASS "$RES; rs_set=$(counter rs_set) dma_ok=$(counter dma_ok) dma_fault=0, stick unchanged" ;;
    refuse-dma)
        has "Watari EL2: FATAL: " || verdict FAIL "no FATAL line"
        grep -aF "FATAL:" "$LOG" | grep -q "G3" || verdict FAIL "the FATAL line does not name G3"
        has "USB: g3" && verdict FAIL "the firmware ran after a FATAL"
        norun
        verdict PASS "production layer: $(grep -aF 'FATAL:' "$LOG" | head -1 | sed 's/^.*FATAL: //')" ;;
esac
verdict FAIL "no judge"
