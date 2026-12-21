#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Windows ARM64 driver build VM (N-6, K-12): a persistent qcow2 overlay of the
# bench base win11.qcow2. The base and its firmware files are never written.
# Usage: tools/spi-kbd/build-vm.sh create|start|stop|status
# start: headless (BUILD_VM_DISPLAY=cocoa opens a window), HVF, user-mode network, monitor on $WATARI_DATA/run/build-vm-mon.sock
# Env: BUILD_VM_MEM (default 4G), BUILD_VM_ISO, BUILD_VM_ISO2 (optional CD images to attach).
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=../env.sh
source "$HERE/../env.sh"
VM="$WATARI_DATA/vm"; RUN="$WATARI_DATA/run"
BASE="$VM/win11.qcow2"
DISK="$VM/build-vm.qcow2"
EFI="$VM/build-vm-efi.img"; VARS="$VM/build-vm-vars.img"
MON="$RUN/build-vm-mon.sock"; PIDF="$RUN/build-vm.pid"
mkdir -p "$RUN" "$WATARI_LOGS/screens"

running() { [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null; }

case "${1:-}" in
create)
    [ -f "$DISK" ] && { echo "already exists: $DISK"; exit 0; }
    # relative backing name: the overlay stays valid if the data folder moves
    (cd "$VM" && qemu-img create -f qcow2 -b win11.qcow2 -F qcow2 build-vm.qcow2 >/dev/null)
    cp "$VM/win11-efi.img" "$EFI"
    cp "$VM/win11-vars.img" "$VARS"
    echo "created: $DISK (backing $BASE)"
    ;;
start)
    running && { echo "already running, pid $(cat "$PIDF")"; exit 0; }
    pgrep -f qemu-system >/dev/null && { echo "another QEMU is running: one at a time" >&2; exit 1; }
    [ -f "$DISK" ] || { echo "run 'create' first" >&2; exit 1; }
    rm -f "$MON"
    CD=()
    n=0
    for iso in "${BUILD_VM_ISO:-}" "${BUILD_VM_ISO2:-}"; do
        n=$((n + 1))
        [ -n "$iso" ] || continue
        [ -f "$iso" ] || { echo "no such image: $iso" >&2; exit 1; }
        CD+=(-drive if=none,id=cd$n,format=raw,media=cdrom,readonly=on,file="$iso"
             -device usb-storage,bus=xhci.0,drive=cd$n)
    done
    # NIC: which model Windows ARM64 drives with an inbox driver; see BUILD-ENV.md
    NIC="${BUILD_VM_NIC:--netdev user,id=n0 -device usb-net,netdev=n0,bus=xhci.0}"
    # shellcheck disable=SC2086
    qemu-system-aarch64 -M virt,gic-version=3 -accel hvf -cpu host -smp 4 -m "${BUILD_VM_MEM:-4G}" \
        -drive if=pflash,format=raw,file="$EFI",readonly=on \
        -drive if=pflash,format=raw,file="$VARS" \
        -device ramfb -device qemu-xhci,id=xhci \
        -device usb-kbd,bus=xhci.0 -device usb-tablet,bus=xhci.0 \
        ${CD[@]+"${CD[@]}"} \
        -drive if=none,id=hd0,format=qcow2,file="$DISK",discard=unmap \
        -device nvme,drive=hd0,serial=watari0,bootindex=1 \
        $NIC -display "${BUILD_VM_DISPLAY:-none}" -monitor "unix:$MON,server,nowait" \
        > "$WATARI_LOGS/build-vm-qemu.log" 2>&1 < /dev/null &
    echo "$!" > "$PIDF"
    sleep 2
    running || { cat "$WATARI_LOGS/build-vm-qemu.log" >&2; exit 1; }
    echo "build VM pid $(cat "$PIDF"), monitor $MON"
    ;;
stop)
    running || { echo "not running"; exit 0; }
    python3 -I "$HERE/vm.py" "$MON" mon system_powerdown >/dev/null
    for _ in $(seq 1 90); do running || break; sleep 2; done
    if running; then echo "guest did not power off; quitting QEMU"; python3 -I "$HERE/vm.py" "$MON" mon quit >/dev/null || true; fi
    rm -f "$PIDF"; echo stopped
    ;;
status)
    if running; then echo "running, pid $(cat "$PIDF")"; else echo "not running"; fi
    ;;
*) sed -n '3,7p' "${BASH_SOURCE[0]}"; exit 2 ;;
esac
