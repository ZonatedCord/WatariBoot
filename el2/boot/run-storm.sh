#!/bin/bash
# SPDX-License-Identifier: MIT
# P-6 / B-3: the pirq-guard storm case. The storm guest (el2/guest/storm.c) arms the QEMU PL031 RTC alarm (SPI 34, level) and
# never clears it, so the passed-through source fires again at every end of interrupt. Checks, on the chain build with wel2.guest=<entry>:
#   case "trip"  (guard on, the bench default): the layer prints "pirq-guard: STORM, source masked, layer continues, phys key 0x0000000000000022"
#                once, the guest sees the interrupts stop and keeps running, the cool-down (5 s) re-arms the source ("cool-down over,
#                sources re-armed, total 0x0000000000000001") and the interrupts come back, the guest then clears the device and no second trip follows.
#   case "off"   (negative control, wel2.guard=off): same guest, no trip line, the guest never sees the interrupts stop
#                (the storm then keeps the guest busy: it must not finish, no STORM line; killed after OFF_SECS, default 12 s, at least 8).
# Needs the 20000 events/s budget of the guard to be reachable under TCG; the guest prints how many it took before the trip.
# Env: CPUIF=hw|trap|trap-notc, WEL2_ARGS=extra boot arguments, QEMU=binary, CASES="trip off". Exit 0 = all cases pass. About 25 s.
set -u
cd "$(dirname "$0")"
GUEST_ADDR=0x40280000
CASES="${CASES:-trip off}"
make -s chain || { echo "FAIL: layer build"; exit 2; }
make -s -C ../guest storm || { echo "FAIL: storm guest build"; exit 2; }
GUEST=../guest/build/stormguest.bin
OUT=build-chain
rc=0
OFF_SECS="${OFF_SECS:-12}"
case $OFF_SECS in ''|*[!0-9]*) echo "FAIL: OFF_SECS must be a whole number of seconds"; exit 2 ;; esac
[ "$OFF_SECS" -ge 8 ] || { echo "FAIL: OFF_SECS must be at least 8 (a shorter run proves nothing)"; exit 2; }
QPID=""                              # only the QEMU this script started
cleanup() { [ -n "$QPID" ] && kill "$QPID" 2>/dev/null; QPID=""; }
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

run_case() {   # name, extra layer args, wait seconds
    local name="$1" extra="$2" secs="$3" log="$OUT/storm-$1.log"
    for p in $(pgrep -x qemu-system-aarch64); do
        echo "FAIL: another QEMU is running (pid $p); one at a time on this Mac"; return 2
    done
    : > "$log"
    local args="wel2.guest=$GUEST_ADDR"
    case "${CPUIF:-hw}" in trap) args="$args wel2.cpuif=trap";; trap-notc) args="$args wel2.cpuif=trap-notc";; esac
    args="$args $extra ${WEL2_ARGS:-}"
    "${QEMU:-qemu-system-aarch64}" -M virt,virtualization=on,gic-version=3 -cpu max -accel tcg \
        -nographic -m 512M -smp 1 -nic none -no-reboot -kernel $OUT/wel2.bin -append "$args" \
        -device loader,file="$GUEST",addr=$GUEST_ADDR,force-raw=on \
        -serial "file:$log" -monitor none >$OUT/storm-$name.out 2>&1 &
    QPID=$!
    local exited=0 i
    for ((i = 0; i < secs * 10; i++)); do
        kill -0 "$QPID" 2>/dev/null || { exited=1; break; }
        sleep 0.1
    done
    kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null
    QPID=""
    tr -d '\r' < "$log" > "$OUT/storm-$name.txt"
    grep -aE "STORM-GUEST|pirq-guard|wel2.guard|FATAL|UNEXPECTED" "$OUT/storm-$name.txt"
    return $((1 - exited))      # 0 = QEMU ended by itself (SYSTEM_OFF), 1 = still running when the time was up
}
has() { grep -aqF -- "$2" "$OUT/storm-$1.txt" || { echo "MISSING ($1): $2"; rc=1; }; }
hasnt() { grep -aqF -- "$2" "$OUT/storm-$1.txt" && { echo "UNEXPECTED ($1): $2"; rc=1; }; }

for c in $CASES; do
    case $c in
    trip)
        echo "---- case trip (guard on)"
        run_case trip "wel2.guard=on" 60; r=$?
        [ $r = 2 ] && exit 2
        [ $r = 0 ] || { echo "FAIL (trip): QEMU still running after 60 s"; rc=1; }
        has trip "wel2.guard = on"
        has trip "Watari EL2: pirq-guard: STORM, source masked, layer continues, phys key 0x0000000000000022"
        [ "$(grep -ac 'pirq-guard: STORM' $OUT/storm-trip.txt)" = 1 ] || { echo "FAIL (trip): STORM line not exactly once"; rc=1; }
        has trip "Watari EL2: pirq-guard: cool-down over, sources re-armed, total 0x0000000000000001"
        has trip "STORM-GUEST: guest keeps running"
        has trip "STORM-GUEST: interrupts stopped after 20000 taken"
        delay=$(sed -n 's/^STORM-GUEST: source re-armed, interrupt back after \([0-9][0-9]*\) ms.*/\1/p' $OUT/storm-trip.txt | head -1)
        [ "${delay:-0}" -ge 4000 ] || { echo "FAIL (trip): re-arm after '${delay:-none}' ms, expected at least 4000 (cool-down 5 s)"; rc=1; }
        grep -aqE '^STORM-GUEST: device quiet, [12] interrupts after the re-arm' $OUT/storm-trip.txt || { echo "MISSING (trip): device quiet with 1 or 2 interrupts after the re-arm"; rc=1; }
        has trip "STORM-GUEST: PASS"
        hasnt trip "STORM-GUEST: FAIL"
        hasnt trip "FATAL"
        hasnt trip "UNEXPECTED"
        ;;
    off)
        echo "---- case off (wel2.guard=off, negative control)"
        run_case off "wel2.guard=off" "$OFF_SECS"; r=$?
        [ $r = 2 ] && exit 2
        has off "wel2.guard = off"
        hasnt off "pirq-guard: STORM"
        hasnt off "STORM-GUEST: interrupts stopped"
        hasnt off "STORM-GUEST: PASS"
        [ $r = 1 ] || { echo "FAIL (off): the guest finished although nothing masked the storm"; rc=1; }   # without the guard the storm starves the guest: it never reaches its next line
        has off "STORM-GUEST: RTC alarm armed"
        hasnt off "FATAL"
        hasnt off "UNEXPECTED"
        ;;
    *) echo "unknown case $c"; rc=1 ;;
    esac
done
[ $rc = 0 ] && echo "PASS: pirq-guard storm case (CPUIF=${CPUIF:-hw}, cases: $CASES)"
exit $rc
