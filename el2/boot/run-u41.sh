#!/bin/bash
# SPDX-License-Identifier: MIT
# U-41: interrupt rate of the xHCI line with Windows on the layer, booted from a USB disk, guard on. A proxy only (QEMU TCG,
# PCIe line). Runs until TIMEOUT seconds, `stop`, or QEMU exits.
#   BASE=<qcow2|img> run-u41.sh          BASE = backing image of the run's own overlay (never written), BASEFMT=qcow2|raw
#                    TIMEOUT=3600  SHOT_EVERY=30  TAG=name   MEM=4G SMP=4
#   run-u41.sh mark <outdir> start|end   record the start / end of the copy in the guest
#   run-u41.sh stop <outdir>             end a run (its own QEMU is stopped, then the summary)
#   run-u41.sh summary <outdir>          summary again from the files of a finished run
# The layer is the measurement build (make chain-guardpeak). The xHCI is pinned to PCI slot 1 with msi=off,msix=off, so that
# it uses its wired INTx line (slot 1 pin A = INTID 36 on the virt machine); MSI-X would arrive as LPIs, which the guard
# does not count. Exit status 1: QEMU died early, no `key=36` count above 0, or that count far from the INTx assertions
# QEMU traced. Arrivals after the last periodic report (10 s) are lost when QEMU is killed.
# Output: $WATARI_DATA/run-u41/<TAG>/ serial.log (layer + guest COM1), trace.log (QEMU SPI level changes at the GIC),
# shot-NNNN.png, copy.txt (marks), qemu.pid, sockdir.txt (mon.sock = QEMU monitor).
set -u
KEY=36

last_ts() { tr -d '\r' < "$1/serial.log" | sed -n 's/.*guard-peak: t_s=\([0-9]*\) .*/\1/p' | tail -1; }

summary() {     # <outdir>: print the numbers; status 1 when they cannot be trusted
    local out="$1" rc=0 total edges cs ce
    total=$(tr -d '\r' < "$out/serial.log" | sed -n "s/.*guard-peak: t_s=[0-9]* key=$KEY total=\([0-9]*\) .*/\1/p" | tail -1)
    # 0 -> 1 transitions of SPI INTID $KEY at QEMU's GIC distributor; the xHCI is the only PCI function, so they are its own
    # (usb_xhci_irq_intx does not fire for INTx raised by an event). A level line can arrive again at the layer
    # without a new transition, and a pulse can be gone before it is taken, so the match with the counter is rough.
    edges=$(awk -v k="$KEY" '/gicv3_dist_set_irq/ { for (i = 1; i <= NF; i++) if ($i == "interrupt") break; if ($(i + 1) + 0 == k) { v = $NF + 0; if (v && !p) n++; p = v } } END { print n + 0 }' "$out/trace.log" 2>/dev/null)
    cs=$(awk '$1 == "start" { print $2 }' "$out/copy.txt" 2>/dev/null | tail -1)
    ce=$(awk '$1 == "end" { print $2 }' "$out/copy.txt" 2>/dev/null | tail -1)
    grep -a "pirq-guard: STORM\|FATAL\|UNEXPECTED" "$out/serial.log" | tail -10
    tr -d '\r' < "$out/serial.log" | grep -a "guard-peak: .* key=$KEY " | awk -v cs="$cs" -v ce="$ce" '
        { for (i = 1; i <= NF; i++) { n = split($i, a, "="); if (n == 2) f[a[1]] = a[2] + 0 }
          ph = (cs == "" || ce == "" || f["t_s"] <= cs + 0) ? "before" : (f["t_s"] <= ce + 0 ? "copy" : "after")
          if (!(ph in first)) first[ph] = f["t_s"]
          last[ph] = f["t_s"]; sum[ph] += f["ival_total"]; if (f["ival_peak"] > pk[ph]) pk[ph] = f["ival_peak"]
          tot = f["total"]; peak = f["peak"]; trips = f["trips"]; max = f["max"] }
        END { for (ph in sum) printf "phase %s (copy marks %s..%s): reports t_s %d..%d, arrivals %d, peak per window %d\n", ph, cs, ce, first[ph], last[ph], sum[ph], pk[ph]
              if (NR) printf "all: total %d, peak per window %d, trips %d, max_events %d\n", tot, peak, trips, max }'
    echo "INTx assertions traced by QEMU: $edges; arrivals of key $KEY at the last report: ${total:-none}"
    if [ -z "$total" ] || [ "$total" -eq 0 ]; then
        echo "FAIL: no guard-peak line with key=$KEY and total > 0"; rc=1
    elif [ "$edges" -eq 0 ] || [ "$total" -gt $((edges * 2)) ] || [ $((total * 2)) -lt "$edges" ]; then
        echo "FAIL: the counter and the traced xHCI interrupts differ by more than a factor of 2"; rc=1
    fi
    if [ -n "$cs" ] && [ -n "$ce" ]; then
        echo "copy marked from t_s=$cs to t_s=$ce (to within one 10 s report)"
    else
        echo "copy not verified"
    fi
    return $rc
}

case "${1:-}" in
    mark)
        [ -d "${2:-}" ] && { [ "${3:-}" = start ] || [ "${3:-}" = end ]; } || { echo "usage: $0 mark <outdir> start|end"; exit 2; }
        t=$(last_ts "$2"); [ -n "$t" ] || { echo "FAIL: no guard-peak report yet"; exit 1; }
        echo "$3 $t $(date +%s)" | tee -a "$2/copy.txt"; exit 0 ;;
    stop) [ -d "${2:-}" ] || { echo "usage: $0 stop <outdir>"; exit 2; }; touch "$2/stop"; exit 0 ;;
    summary) [ -d "${2:-}" ] || { echo "usage: $0 summary <outdir>"; exit 2; }; summary "$2"; exit $? ;;
    "") ;;
    *) echo "usage: see the head of $0"; exit 2 ;;
esac

BASE="${BASE:?set BASE to the backing image}"
[ -f "$BASE" ] || { echo "FAIL: $BASE missing"; exit 2; }
BASE="$(cd "$(dirname "$BASE")" && pwd)/$(basename "$BASE")"     # qemu-img resolves a relative backing path from the overlay
cd "$(dirname "$0")"
# shellcheck source=/dev/null
source ../../tools/env.sh || { echo "FAIL: data disk not mounted"; exit 2; }
FD="${FWDIR:-$WATARI_DATA/build-kernel}/QEMU_EFI-kernel.fd"
[ -f "$FD" ] || { echo "FAIL: $FD missing"; exit 2; }
[ -z "$(pgrep qemu-system)" ] || { echo "FAIL: a QEMU is already running (one at a time)"; exit 2; }
make -s chain-guardpeak || { echo "FAIL: build"; exit 2; }
OUT="$WATARI_DATA/run-u41/${TAG:-$(date +%m%d-%H%M)}"; mkdir -p "$OUT"
[ -e "$OUT/overlay.qcow2" ] && { echo "FAIL: $OUT/overlay.qcow2 exists"; exit 2; }
qemu-img create -q -f qcow2 -b "$BASE" -F "${BASEFMT:-qcow2}" "$OUT/overlay.qcow2" || exit 2
SOCKDIR="$(mktemp -d /tmp/wu41.XXXXXX)"
LOG="$OUT/serial.log"; : > "$LOG"
echo "$SOCKDIR" > "$OUT/sockdir.txt"
TIMEOUT="${TIMEOUT:-3600}"; SHOT_EVERY="${SHOT_EVERY:-30}"
QPID=""
cleanup() { [ -n "$QPID" ] && kill "$QPID" 2>/dev/null && wait "$QPID" 2>/dev/null; rm -rf "$SOCKDIR"; }   # only our own QEMU
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
"${QEMU:-qemu-system-aarch64}" -M virt,virtualization=on,gic-version=3,its=on -cpu max -accel tcg \
    -m "${MEM:-4G}" -smp "${SMP:-4}" -display none -nic none \
    -kernel build-peak-chain/wel2.bin -device loader,file="$FD",addr=0x40280000,force-raw=on \
    -chardev "socket,id=ser0,path=$SOCKDIR/ser.sock,server=on,wait=off,logfile=$LOG" -serial chardev:ser0 \
    -monitor "unix:$SOCKDIR/mon.sock,server,nowait" \
    -device ramfb -device qemu-xhci,id=xhci,addr=1.0,msi=off,msix=off \
    -blockdev "driver=qcow2,node-name=hd,cache.no-flush=on,file.driver=file,file.filename=$OUT/overlay.qcow2" \
    -device usb-storage,bus=xhci.0,drive=hd,serial=WATARITARGET,removable=false,bootindex=0 \
    -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0 \
    -msg timestamp=on -D "$OUT/trace.log" -trace gicv3_dist_set_irq \
    >"$OUT/qemu.out" 2>&1 < /dev/null &
QPID=$!
echo "$QPID" > "$OUT/qemu.pid"; date +%s > "$OUT/start.txt"
echo "QEMU pid $QPID, output $OUT, sockets $SOCKDIR"
START=$(date +%s); N=0; NEXT=0; EARLY=1
while kill -0 "$QPID" 2>/dev/null; do
    NOW=$(( $(date +%s) - START ))
    [ "$NOW" -ge "$TIMEOUT" ] && { echo "timeout after ${NOW}s"; EARLY=0; break; }
    [ -e "$OUT/stop" ] && { echo "stop requested after ${NOW}s"; EARLY=0; break; }
    if [ "$NOW" -ge "$NEXT" ]; then
        N=$((N + 1)); NEXT=$((NOW + SHOT_EVERY))
        printf 'screendump %s/s.ppm\n' "$SOCKDIR" | nc -U "$SOCKDIR/mon.sock" -w 1 >/dev/null 2>&1; sleep 1
        [ -s "$SOCKDIR/s.ppm" ] && sips -s format png "$SOCKDIR/s.ppm" --out "$OUT/shot-$(printf %04d "$N").png" >/dev/null 2>&1
    fi
    sleep 3
done
cleanup; QPID=""
RC=0
# A guest shutdown ends QEMU by itself and is not a failure; anything else before the timeout is.
if [ "$EARLY" = 1 ] && ! grep -aq "PSCI SYSTEM_OFF" "$LOG"; then
    echo "FAIL: QEMU exited by itself before the timeout (see $OUT/qemu.out)"; RC=1
fi
summary "$OUT" || RC=1
exit $RC
