#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-m1like.sh: run ONE scenario of tools/m1bench/variants.conf on the M1-like QEMU machine and judge it.
#
#   tools/m1bench/run-m1like.sh <scenario-id> [--var HF-nn=name]... [--cpuif hw|trap|trap-notc] [--smp N]
#                                             [--icount | --no-icount] [--timeout SECONDS]
#
# kind=probe scenarios (part 3) run the USB probe against the DART/DWC3 model of patch 0010 (-M ...,wm1-usb=on).
# Needs the patched QEMU (tools/qemu-watari/build.sh; exit 77 when absent or when `-M virt,help` lacks m1-like), the layer and
# guest images (built here with the existing Makefiles), dtc/fdtput (dtb-fixup.sh) and the LLVM toolchain (park stub, conformance
# payload). It downloads and installs nothing. One QEMU at a time: a lock directory, plus a refusal to start when any
# qemu-system process runs (the Windows VM, a build window, another bench run).
#
# The run directory ${WM1_RUNS:-$WATARI_DATA/run/m1like}/<scenario>-<utc-stamp>/ gets: meta.txt (scenario, parameters, commit, the full
# command line), uart.txt (the S5L UART), qemu.err (WM1-HYP and WM1-TRACE lines), the compiled DTB and its dump.
# The verdict comes from report.py against the DECLARED outcomes of variants.conf. Exit 0 = every declared outcome held,
# 1 = a declared outcome did not hold (a finding), 2 = setup failure, 77 = skipped (no patched QEMU).
#
# Runs itself under `env -i` (no dependence on $HOME or the caller's shell): only QEMU and WATARI_DATA are passed through.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-/private/tmp/watari-qemu/build/qemu-system-aarch64}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    [ -n "${WEL2_ARGS:-}" ] && PASS+=(WEL2_ARGS="$WEL2_ARGS")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

SCEN="${1:-}"; [ -n "$SCEN" ] || { echo "usage: run-m1like.sh <scenario-id> [options]" >&2; exit 2; }
shift
EXTRA_VAR=(); OV_CPUIF=""; OV_SMP=""; ICOUNT=auto; TMO=180
while [ $# -gt 0 ]; do
    case "$1" in
        --var) EXTRA_VAR+=("$2"); shift 2 ;;
        --cpuif) OV_CPUIF="$2"; shift 2 ;;
        --smp) OV_SMP="$2"; shift 2 ;;
        --icount) ICOUNT=yes; shift ;;
        --no-icount) ICOUNT=no; shift ;;
        --timeout) TMO="$2"; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

[ -x "$QEMU" ] || { echo "SKIP: no Watari QEMU build at $QEMU (tools/qemu-watari/build.sh)"; exit 77; }
"$QEMU" -M virt,help 2>&1 | grep -q 'm1-like=' || { echo "SKIP: $QEMU has no m1-like option (stock QEMU or series 0001-0003 only)"; exit 77; }
[ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found (plug the data disk)" >&2; exit 2; }

# scenario parameters from variants.conf (validated against the ledger)
STEP=""; PROBE="bypass"
eval "$(python3 -I "$HERE/variants.py" --shell "$SCEN")" || { echo "ERROR: scenario $SCEN is not in variants.conf" >&2; exit 2; }
[ -n "$OV_CPUIF" ] && CPUIF="$OV_CPUIF"
[ -n "$OV_SMP" ] && SMP="$OV_SMP"
[ "$KIND" = layer ] || STEP=""
if [ "$KIND" = probe ]; then
    "$QEMU" -M virt,help 2>&1 | grep -q 'wm1-usb=' || { echo "SKIP: $QEMU has no wm1-usb option (built without patch 0010)"; exit 77; }
fi
for v in ${EXTRA_VAR[@]+"${EXTRA_VAR[@]}"}; do VAR="${VAR:+$VAR+}$v"; done
if [ "$ICOUNT" = auto ]; then
    if [ "$SMP" = 1 ] && [ "$KIND" = layer ]; then ICOUNT=yes; else ICOUNT=no; fi
fi

# one QEMU at a time (NFR-5)
pgrep -f qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time: Windows VM, build window, another bench run)" >&2; exit 2; }
RUNS="${WM1_RUNS:-$WATARI_DATA/run/m1like}"      # WM1_RUNS: another run root (e.g. $WATARI_DATA/run/m1bench-step3)
LOCK="$WATARI_DATA/run/m1like.lock"
mkdir -p "$RUNS"
mkdir "$LOCK" 2>/dev/null || { echo "ERROR: lock $LOCK exists (another bench run, or a stale lock: remove it by hand)" >&2; exit 2; }
trap 'rmdir "$LOCK" 2>/dev/null' EXIT

STAMP="$(date -u +%Y%m%dT%H%M%SZ)"
RUN="$RUNS/$SCEN-$STAMP"
mkdir -p "$RUN"
RAM_BASE=0x800000000
PARK=$(( RAM_BASE + 0x2000 ))
# The layer carves the first 0x2000000 bytes of RAM for itself (log: "carve-out size") and takes guest RAM from above it, so the
# guest image must sit above the carve-out (it was at +0x280000, inside it: "entry is not 4 KB aligned guest RAM").
GUEST=$(( RAM_BASE + 0x2000000 + 0x280000 ))

# images: built by the existing Makefiles from the commit under test
if [ "$KIND" = layer ]; then
    make -s -C "$ROOT/el2/boot" chain >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
    make -s -C "$ROOT/el2/guest" >>"$RUN/build.log" 2>&1 || { echo "ERROR: guest build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$ROOT/el2/boot/build-chain/wel2.bin"
    GUESTBIN="$ROOT/el2/guest/build/m1guest.bin"
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
elif [ "$KIND" = probe ]; then
    # part 3: the USB probe, a bare EL2 program against the DART/DWC3 model (wm1-usb=on), no layer
    "$ROOT/el2/guest/bench/build-usbprobe.sh" "$RUN" "$PROBE" >>"$RUN/build.log" 2>&1 || { echo "ERROR: usbprobe build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$RUN/usbprobe.bin"
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
else
    "$ROOT/el2/guest/bench/build.sh" "$RUN" >>"$RUN/build.log" 2>&1 || { echo "ERROR: conform build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$RUN/conform.bin"
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
fi
DTB="$(cat "$RUN/dtb.path")"
"$HERE/build-park.sh" "$RUN" >>"$RUN/build.log" 2>&1 || { echo "ERROR: park stub build failed, see $RUN/build.log" >&2; exit 2; }

USBOPT=""; [ "$KIND" = probe ] && USBOPT=",wm1-usb=on"
CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on${USBOPT}${VAR:+,wm1-var=$VAR},wm1-trace=on" -cpu watari-m1
     -accel "tcg$([ "$ICOUNT" = yes ] && echo ',thread=single')" -smp "$SMP" -m 1G -nographic -no-reboot -nic none
     -dtb "$DTB" -kernel "$KERNEL")
[ "$ICOUNT" = yes ] && CMD+=(-icount shift=0,sleep=off)
if [ "$KIND" = layer ]; then
    # One active core = rung L4 of the boot ladder (docs/sessions: step 4 runs G1-G8, step 5 adds G9/G10 which need the other cores:
    # without the step argument the guest starts the secondaries with PSCI CPU_ON and waits for cores that -smp 1 does not have).
    # The boot step is a scenario property (step= in variants.conf); unset = 4 with one core. It is passed as the ONLY wel2.step= argument.
    [ -z "$STEP" ] && [ "$SMP" = 1 ] && STEP=4
    STEP_ARG=""; [ -n "$STEP" ] && STEP_ARG=" wel2.step=$STEP"
    CMD+=(-append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=$CPUIF$STEP_ARG${WEL2_ARGS:+ $WEL2_ARGS}"
          -device "loader,file=$GUESTBIN,addr=$(printf '0x%x' "$GUEST"),force-raw=on")
fi
if [ "$SMP" -gt 1 ]; then
    CMD+=(-device "loader,file=$RUN/park.bin,addr=$(printf '0x%x' "$PARK"),force-raw=on")
    for n in $(seq 1 $(( SMP - 1 ))); do CMD+=(-device "loader,addr=$(printf '0x%x' "$PARK"),cpu-num=$n"); done
fi
CMD+=(-serial "file:$RUN/uart.txt" -monitor none)

COMMIT="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
{
    echo "scenario=$SCEN"; echo "kind=$KIND"; echo "probe=$PROBE"; echo "cpuif=$CPUIF"; echo "smp=$SMP"; echo "step=$STEP"; echo "var=$VAR"; echo "icount=$ICOUNT"
    echo "commit=$COMMIT"; echo "dtb_sha256=$(shasum -a 256 "$DTB" | cut -d' ' -f1)"
    echo "command=${CMD[*]}"
} >"$RUN/meta.txt"
: >"$RUN/uart.txt"

"${CMD[@]}" >"$RUN/qemu.out" 2>"$RUN/qemu.err" &
QPID=$!
TIMED_OUT=0
for _ in $(seq 1 $(( TMO * 10 ))); do
    kill -0 "$QPID" 2>/dev/null || break
    sleep 0.1
done
if kill -0 "$QPID" 2>/dev/null; then kill "$QPID" 2>/dev/null; sleep 1; kill -9 "$QPID" 2>/dev/null; TIMED_OUT=1; fi
wait "$QPID" 2>/dev/null
echo "qemu_rc=$?" >>"$RUN/meta.txt"
echo "timed_out=$TIMED_OUT" >>"$RUN/meta.txt"
tr -d '\r' <"$RUN/uart.txt" >"$RUN/uart.tmp" && mv "$RUN/uart.tmp" "$RUN/uart.txt"

echo "run: $RUN"
# judge THIS run directory only (older runs of the scenario are not pooled)
python3 -I "$HERE/report.py" --logs "$RUNS" --run "$RUN"
