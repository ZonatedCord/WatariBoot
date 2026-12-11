#!/bin/bash
# SPDX-License-Identifier: MIT
# Driver-page test 2a: the full Windows ISO booted read-only as a USB CD on the regular QEMU-virt path (stock EDK2, no layer,
# QEMU TCG). Optional empty scratch qcow2 as an NVMe target (snapshot=on). Nothing is ever installed: stop at disk selection.
# Env: ISO=<file>  DISK=<qcow2, default $WATARI_DATA/run/driver-page/scratch.qcow2, created if missing; DISK=none: no disk>
#      SMP=4 MEM=4G  TIMEOUT=3600  SHOT_EVERY=60  TAG=name  FWDIR=<dir>  KEYS=1 (press a key now and then for "press any key")
# Output: $WATARI_DATA/logs/winram/<TAG>/ (serial.log, shot-NNNN.png).
set -u
cd "$(dirname "$0")"
# shellcheck source=/dev/null
source ../../tools/env.sh || { echo "FAIL: data disk not mounted"; exit 2; }
FD="${FWDIR:-$WATARI_DATA/build-kernel}/QEMU_EFI-kernel.fd"
ISO="${ISO:-$WATARI_DATA/iso/Windows11_Client_arm64_it-it_26300_9457.iso}"
[ -f "$FD" ] && [ -f "$ISO" ] || { echo "FAIL: $FD or $ISO missing"; exit 2; }
pgrep -f qemu-system >/dev/null && { echo "FAIL: another QEMU is running"; exit 2; }
DISK="${DISK:-$WATARI_DATA/run/driver-page/scratch.qcow2}"
DISKARGS=()
if [ "$DISK" != none ]; then
    [ -f "$DISK" ] || { mkdir -p "$(dirname "$DISK")"; qemu-img create -f qcow2 "$DISK" 64G >/dev/null || exit 2; }
    DISKARGS=(-drive "if=none,id=hd0,format=qcow2,file=$DISK,snapshot=on" -device nvme,drive=hd0,serial=watari0)
fi
TAG="${TAG:-iso-$(date +%m%d-%H%M)}"
OUT="$WATARI_DATA/logs/winram/$TAG"; mkdir -p "$OUT"
TIMEOUT="${TIMEOUT:-3600}"; SHOT_EVERY="${SHOT_EVERY:-60}"
SOCKDIR="$(mktemp -d /tmp/wwf.XXXXXX)"
LOG="$OUT/serial.log"; : > "$LOG"
"${QEMU:-qemu-system-aarch64}" -M virt,gic-version=3,its=off,msi=gicv2m -cpu max -accel tcg \
    -m "${MEM:-4G}" -smp "${SMP:-4}" -display none -nic none -kernel "$FD" \
    -chardev "socket,id=ser0,path=$SOCKDIR/ser.sock,server=on,wait=off,logfile=$LOG" -serial chardev:ser0 \
    -monitor "unix:$SOCKDIR/mon.sock,server,nowait" \
    -device ramfb -device qemu-xhci,id=xhci -device usb-kbd,bus=xhci.0 \
    -drive if=none,id=cd0,format=raw,media=cdrom,readonly=on,file="$ISO" \
    -device usb-storage,bus=xhci.0,drive=cd0,bootindex=0 \
    ${DISKARGS[@]+"${DISKARGS[@]}"} \
    >"$OUT/qemu.out" 2>&1 < /dev/null &
QPID=$!
echo "QEMU pid $QPID, out $OUT"
key() { printf 'sendkey %s\n' "$1" | nc -U "$SOCKDIR/mon.sock" -w 1 >/dev/null 2>&1; }
shot() {
    key ctrl; sleep 1
    printf 'screendump %s/s.ppm\n' "$SOCKDIR" | nc -U "$SOCKDIR/mon.sock" -w 1 >/dev/null 2>&1; sleep 1
    [ -s "$SOCKDIR/s.ppm" ] && sips -s format png "$SOCKDIR/s.ppm" --out "$OUT/shot-$(printf %04d "$1").png" >/dev/null 2>&1
}
T0=$(date +%s); N=0; NEXT=0
while kill -0 "$QPID" 2>/dev/null; do
    NOW=$(( $(date +%s) - T0 ))
    if [ "$NOW" -ge "$TIMEOUT" ]; then echo "TIMEOUT after ${NOW}s"; break; fi
    # "Press any key to boot from CD or DVD": tap space during the first 90 s
    if [ "${KEYS:-1}" = 1 ] && [ "$NOW" -lt 90 ]; then key spc; fi
    if [ "$NOW" -ge "$NEXT" ]; then N=$((N + 1)); NEXT=$((NOW + SHOT_EVERY)); shot "$N"; echo "[$NOW s] shot $N"; fi
    sleep 3
done
kill -0 "$QPID" 2>/dev/null && kill "$QPID" 2>/dev/null
wait "$QPID" 2>/dev/null
echo "run directory: $OUT"
