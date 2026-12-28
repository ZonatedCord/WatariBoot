#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of tools/edk2-lock.sh (no build): one holder at a time, a waiter gets the lock when the holder ends, a dead holder's lock
# is taken over. Run: tools/test-edk2-lock.sh
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
pass=0; fail=0
check() { if eval "$1"; then pass=$((pass + 1)); echo "ok   $2"; else fail=$((fail + 1)); echo "FAIL $2"; fi; }
holder() { bash -c 'set -euo pipefail; source "$1/edk2-lock.sh"; watari_edk2_lock "$2"; echo "$3 in" >>"$2/log"; sleep "$4"; echo "$3 out" >>"$2/log"' _ "$HERE" "$T" "$1" "$2"; }

holder a 3 2>/dev/null & A=$!
sleep 1
WATARI_LOCK_POLL=1 holder b 0 >"$T/b.out" 2>&1; rc=$?
wait "$A"
check '[ "$rc" = 0 ] && [ "$(tr "\n" , <"$T/log")" = "a in,a out,b in,b out," ]' "the second build waits for the first"
check 'grep -q "waiting" "$T/b.out"' "the waiter says so"
check '[ ! -e "$T/.watari-build.lock" ]' "the lock is released at exit"

mkdir "$T/.watari-build.lock"; sh -c 'echo $$' >"$T/.watari-build.lock/pid"     # a pid that has already ended
: >"$T/log"
WATARI_LOCK_POLL=1 holder c 0 >"$T/c.out" 2>&1; rc=$?
check '[ "$rc" = 0 ] && grep -q "c out" "$T/log"' "the lock of a dead build is taken over"

mkdir "$T/.watari-build.lock"; echo $$ >"$T/.watari-build.lock/pid"
WATARI_LOCK_POLL=1 WATARI_LOCK_TRIES=2 holder d 0 >"$T/d.out" 2>&1; rc=$?
check '[ "$rc" != 0 ] && ! grep -q "d in" "$T/log" && [ -d "$T/.watari-build.lock" ]' "it gives up after its tries and leaves a live holder alone"
check 'grep -q "edk2-lock.sh\"$\|edk2-lock.sh$\|source \"\$HERE/edk2-lock.sh\"" "$HERE/build-edk2-m1.sh" && grep -q "^watari_edk2_lock " "$HERE/build-edk2-m1.sh"' "build-edk2-m1.sh takes the lock"

echo "$pass passed, $fail failed"
[ "$fail" = 0 ]
