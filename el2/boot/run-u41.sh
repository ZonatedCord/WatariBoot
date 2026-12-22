#!/bin/bash
# SPDX-License-Identifier: MIT
# U-41: interrupt rate of the xHCI line with Windows on the layer, booted from a USB disk, guard on. A measurement, not a
# pass/fail test: runs until TIMEOUT seconds or until QEMU exits. A proxy only (QEMU TCG, PCIe line).
#   BASE=<qcow2|img>  backing image of the run's own overlay (never written), BASEFMT=qcow2|raw
#   TIMEOUT=3600  SHOT_EVERY=30  TAG=name   MEM=4G SMP=4
# The layer is the measurement build (make chain-guardpeak). The xHCI has msi=off,msix=off, so that it uses its wired INTx
# line (PCI slot 1 pin A = INTID 36 on the virt machine); MSI-X would arrive as LPIs, which the guard does not count.
# Output: $WATARI_DATA/run-u41/<TAG>/ serial.log (layer + guest COM1), trace.log (QEMU INTx level changes of the xHCI),
# shot-NNNN.png, qemu.pid, sockdir.txt (mon.sock = QEMU monitor).
set -u
cd "$(dirname "$0")"
# shellcheck source=/dev/null
source ../../tools/env.sh || { echo "FAIL: data disk not mounted"; exit 2; }
FD="${FWDIR:-$WATARI_DATA/build-kernel}/QEMU_EFI-kernel.fd"
BASE="${BASE:?set BASE to the backing image}"
[ -f "$FD" ] || { echo "FAIL: $FD missing"; exit 2; }
[ -f "$BASE" ] || { echo "FAIL: $BASE missing"; exit 2; }
[ -z "$(pgrep qemu-system)" ] || { echo "FAIL: a QEMU is already running (one at a time)"; exit 2; }
make -s chain-guardpeak || { echo "FAIL: build"; exit 2; }
OUT="$WATARI_DATA/run-u41/${TAG:-$(date +%m%d-%H%M)}"; mkdir -p "$OUT"
[ -e "$OUT/overlay.qcow2" ] && { echo "FAIL: $OUT/overlay.qcow2 exists"; exit 2; }
qemu-img create -q -f qcow2 -b "$BASE" -F "${BASEFMT:-qcow2}" "$OUT/overlay.qcow2" || exit 2
SOCKDIR="$(mktemp -d /tmp/wu41.XXXXXX)"
LOG="$OUT/serial.log"; : > "$LOG"
echo "$SOCKDIR" > "$OUT/sockdir.txt"
TIMEOUT="${TIMEOUT:-3600}"; SHOT_EVERY="${SHOT_EVERY:-30}"
"${QEMU:-qemu-system-aarch64}" -M virt,virtualization=on,gic-version=3,its=on -cpu max -accel tcg \
    -m "${MEM:-4G}" -smp "${SMP:-4}" -display none -nic none \
    -kernel build-peak-chain/wel2.bin -device loader,file="$FD",addr=0x40280000,force-raw=on \
    -chardev "socket,id=ser0,path=$SOCKDIR/ser.sock,server=on,wait=off,logfile=$LOG" -serial chardev:ser0 \
    -monitor "unix:$SOCKDIR/mon.sock,server,nowait" \
    -device ramfb -device qemu-xhci,id=xhci,msi=off,msix=off \
    -blockdev "driver=qcow2,node-name=hd,cache.no-flush=on,file.driver=file,file.filename=$OUT/overlay.qcow2" \
    -device usb-storage,bus=xhci.0,drive=hd,serial=WATARITARGET,removable=false,bootindex=0 \
    -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0 \
    -msg timestamp=on -D "$OUT/trace.log" -trace usb_xhci_irq_intx \
    >"$OUT/qemu.out" 2>&1 < /dev/null &
QPID=$!
echo "$QPID" > "$OUT/qemu.pid"; date +%s > "$OUT/start.txt"
echo "QEMU pid $QPID, output $OUT, sockets $SOCKDIR"
START=$(date +%s); N=0; NEXT=0
while kill -0 "$QPID" 2>/dev/null; do
    NOW=$(( $(date +%s) - START ))
    [ "$NOW" -ge "$TIMEOUT" ] && { echo "timeout after ${NOW}s"; break; }
    if [ "$NOW" -ge "$NEXT" ]; then
        N=$((N + 1)); NEXT=$((NOW + SHOT_EVERY))
        printf 'screendump %s/s.ppm\n' "$SOCKDIR" | nc -U "$SOCKDIR/mon.sock" -w 1 >/dev/null 2>&1; sleep 1
        [ -s "$SOCKDIR/s.ppm" ] && sips -s format png "$SOCKDIR/s.ppm" --out "$OUT/shot-$(printf %04d "$N").png" >/dev/null 2>&1
    fi
    sleep 3
done
kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null
rm -rf "$SOCKDIR"
grep -a "guard-peak\|pirq-guard\|FATAL\|UNEXPECTED" "$LOG" | tail -20
