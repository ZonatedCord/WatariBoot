#!/bin/bash
# SPDX-License-Identifier: MIT
# U-22 layer canary on the QEMU bench: EDK2 (ArmVirtQemuKernel) at EL1 on top of Watari EL2, QEMU TCG, -smp 4, -m 2G,
# fake panel (wel2.fakefb8) with the layer's band (wel2.fb=band).
#   bad : (EL1 test guest, wel2.hold=1; the bench build polls the canary in the hold loop) build `make chain-canary` (test hook), wel2.canary=1 wel2.canary.test=flip. The hook flips one rodata byte ~3 s after
#         the canary starts; the canary must show "LAYER CRC BAD RODATA" on the band (and on UART). The script then captures
#         the panel through the QEMU monitor (pmemsave, tools/m1bench/fb2png.py) to screen-canary.png (+ screen-canary-band.png,
#         the band rows only). Checks: "canary TEST: flipped", "LAYER CRC BAD RODATA", the layer did not halt.
#   ok  : normal `make chain` build, wel2.canary=1 only. Expects "first full pass OK" and no "CRC BAD" within 30 s; prints the
#         "worst slice" ticks line.
# Usage: run-canary.sh [bad|ok|all]   (default all)
# Env: SIZE=WxH panel (default 1280x800, a whole number of 16 KB pages: the band text is scaled by W/400, so it is legible),
#      QEMU, WAIT_FREE=1 (wait until no other QEMU / run-all.sh runs, up to 40 min, as the bench allows ONE QEMU at a time).
# Output: $WATARI_DATA/run/canary/<case>-<UTC time>/ . No download, no installation. Exit 0 = every selected case passes.
set -u
cd "$(dirname "$0")"
HERE=$PWD
# shellcheck source=/dev/null
source ../../tools/env.sh || { echo "FAIL: data disk not mounted"; exit 2; }
FD="$WATARI_DATA/build-kernel/QEMU_EFI-kernel.fd"
[ -f "$FD" ] || { echo "FAIL: $FD missing: run tools/build-edk2-kernel.sh first"; exit 2; }
FB2PNG="$HERE/../../tools/m1bench/fb2png.py"
SIZE="${SIZE:-1280x800}"; [[ "$SIZE" =~ ^[0-9]+x[0-9]+$ ]] || { echo "SIZE must be WxH"; exit 2; }; W=${SIZE%x*}; H=${SIZE#*x}
WHICH="${1:-all}"
case "$WHICH" in bad|ok|all) ;; *) echo "usage: $0 [bad|ok|all]"; exit 2 ;; esac

other_running() { pgrep -x qemu-system-aarch64 >/dev/null || pgrep -fl 'run-all\.sh' | grep -qv 'zsh\|pgrep'; }
if [ "${WAIT_FREE:-0}" = 1 ]; then
    quiet=0
    for _ in $(seq 1 80); do          # 80 x 30 s = 40 min
        if other_running; then quiet=0; else quiet=$((quiet + 30)); [ $quiet -ge 60 ] && break; fi
        sleep 30
    done
    [ $quiet -ge 60 ] || { echo "FAIL: the machine never became free (another QEMU / run-all.sh); not run"; exit 2; }
fi
other_running && { echo "ERROR: another QEMU or run-all.sh is running (one QEMU at a time; WAIT_FREE=1 waits)"; exit 2; }

QPID=""
cleanup() {
    if [ -n "$QPID" ]; then
        kill "$QPID" 2>/dev/null
        for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 "$QPID" 2>/dev/null || break; sleep 0.5; done
        kill -9 "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null
    fi
    QPID=""
}
trap cleanup EXIT
trap 'cleanup; exit 130' INT TERM

total_rc=0
# run_case <bad|ok>
run_case() {
    local name="$1" rc=0 bin args wait_for tmo
    local RUN="$WATARI_DATA/run/canary/$name-$(date -u +%Y%m%dT%H%M%SZ)"
    mkdir -p "$RUN" && chmod 700 "$RUN" || { echo "FAIL: cannot create $RUN"; total_rc=1; return; }
    local LOG="$RUN/uart.log" SOCK="$RUN/mon.sock" T="$RUN/uart.txt"
    if [ "$name" = bad ]; then
        make -s chain-canary || { echo "FAIL: build chain-canary"; total_rc=1; return; }
        bin="$HERE/build-canary-chain/wel2.bin"
        make -s -C ../guest || { echo "FAIL: guest build"; total_rc=1; return; }
        GUEST="$HERE/../guest/build/m1guest.bin"   # the EL1 test guest ends fast; the bench build keeps polling the canary in the HOLD loop
        args="wel2.canary=1 wel2.canary.test=flip wel2.fakefb8=${W}x${H} wel2.fb=band wel2.guest=0x40280000 wel2.hold=1"
        wait_for="LAYER CRC BAD"; tmo=900          # 90 s
    else
        make -s chain || { echo "FAIL: build chain"; total_rc=1; return; }
        bin="$HERE/build-chain/wel2.bin"
        args="wel2.canary=1"; GUEST="$FD"          # EDK2 keeps the layer busy (guest exits) long enough for a full pass
        wait_for="@@never@@"; tmo=300             # 30 s
    fi
    echo "---- $name: $args  (output $RUN)"
    : > "$LOG"
    "${QEMU:-qemu-system-aarch64}" -M virt,virtualization=on,gic-version=3 -cpu max -accel tcg \
        -nographic -m 2G -smp 4 -nic none -no-reboot -kernel "$bin" -append "$args" \
        -device loader,file="$GUEST",addr=0x40280000,force-raw=on \
        -serial "file:$LOG" -monitor "unix:$SOCK,server,nowait" >"$RUN/qemu.out" 2>&1 &
    QPID=$!
    local seen=0
    for _ in $(seq 1 "$tmo"); do
        kill -0 "$QPID" 2>/dev/null || break
        tr -d '\r' < "$LOG" | grep -aqF "$wait_for" && { seen=1; break; }
        tr -d '\r' < "$LOG" | grep -aq "Watari EL2: halted" && break
        sleep 0.1
    done
    [ "$name" = bad ] && [ $seen = 1 ] && sleep 2
    tr -d '\r' < "$LOG" > "$T"
    local BASE STRIDE BAND
    BASE=$(grep -a "Watari EL2: framebuffer at " "$T" | head -1 | sed 's/.*at //')
    STRIDE=$(grep -a "  stride = " "$T" | head -1 | sed 's/.*= \([0-9]*\).*/\1/')
    BAND=$(grep -a "  band rows = " "$T" | head -1 | sed 's/.*= \([0-9]*\).*/\1/')
    if [ -n "$BASE" ] && [ -n "$STRIDE" ] && kill -0 "$QPID" 2>/dev/null; then
        python3 -I "$FB2PNG" "$SOCK" "$BASE" "$W" "$H" "$STRIDE" x8r8g8b8 "$RUN/screen-canary-$name.png" || echo "WARN: capture failed"
        [ "$name" = bad ] && cp "$RUN/screen-canary-$name.png" "$RUN/screen-canary.png" 2>/dev/null
        if [ -n "$BAND" ] && [ -s "$RUN/screen-canary-$name.png" ]; then
            python3 -I - "$RUN/screen-canary-$name.png" "$RUN/screen-canary-$name-band.png" "$BAND" <<'PYEOF'
import struct, sys, zlib
src, dst, rows = sys.argv[1], sys.argv[2], int(sys.argv[3])
b = open(src, "rb").read(); p = 8; idat = b""; w = h = 0
while p < len(b):
    n, t = struct.unpack(">I4s", b[p:p + 8]); d = b[p + 8:p + 8 + n]; p += 12 + n
    if t == b"IHDR": w, h = struct.unpack(">II", d[:8])
    elif t == b"IDAT": idat += d
raw = zlib.decompress(idat); row = 1 + 3 * w; rows = min(rows, h)
raw = raw[:rows * row]                       # fb2png writes filter 0 on every row: a plain crop of the top rows
def ch(t, d):
    c = struct.pack(">I", len(d)) + t + d
    return c + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
open(dst, "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", w, rows, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(raw, 6)) + ch(b"IEND", b""))
print("%s: %dx%d" % (dst, w, rows))
PYEOF
        fi
    else
        [ "$name" = bad ] && echo "WARN: no panel capture (framebuffer line missing or QEMU gone)"
        [ "$name" = bad ] && rc=1
    fi
    cleanup
    tr -d '\r' < "$LOG" > "$T"
    grep -a "^Watari EL2" "$T" | grep -aiE "canary|framebuffer|band|halted|UNEXPECTED|FATAL" | head -12
    expect() { grep -aqF -- "$1" "$T" || { echo "MISSING: $1"; rc=1; }; }
    grep -aE "Watari EL2: halted|UNEXPECTED|FATAL|unhandled guest" "$T" >/dev/null && { echo "FAIL: the layer halted or reported an unexpected event"; rc=1; }
    if [ "$name" = bad ]; then
        expect "canary TEST: flipped"
        expect "LAYER CRC BAD RODATA"
        [ -s "$RUN/screen-canary.png" ] || { echo "FAIL: no screenshot"; rc=1; }
    else
        expect "first full pass OK"
        grep -aq "CRC BAD" "$T" && { echo "FAIL: CRC BAD on a clean layer"; rc=1; }
        echo "worst slice: $(grep -a 'worst slice' "$T" | tail -1)"
    fi
    [ $rc = 0 ] && echo "PASS: canary $name" || { echo "FAIL: canary $name"; total_rc=1; }
}

[ "$WHICH" = bad ] || [ "$WHICH" = all ] && run_case bad
[ "$WHICH" = ok ] || [ "$WHICH" = all ] && run_case ok
[ $total_rc = 0 ] && echo "PASS: layer canary (U-22) on the QEMU bench" || echo "FAIL: layer canary (U-22)"
exit $total_rc
