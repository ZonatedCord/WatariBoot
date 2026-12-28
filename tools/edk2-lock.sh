# shellcheck shell=bash
# SPDX-License-Identifier: MIT
# One EDK2 build at a time: every worktree shares $WATARI_EDK2 (its Conf/ and BaseTools). Source this, then
# `watari_edk2_lock <dir>`: the lock is <dir>/.watari-build.lock (mkdir, holder's pid inside), released at exit. A build waits for a
# live holder (every WATARI_LOCK_POLL s, at most WATARI_LOCK_TRIES times, default 2 h) and takes over the lock of a dead one.

watari_edk2_lock() {
    local lock="$1/.watari-build.lock" poll="${WATARI_LOCK_POLL:-10}" tries="${WATARI_LOCK_TRIES:-720}" pid said=0
    while ! mkdir "$lock" 2>/dev/null; do
        pid="$(cat "$lock/pid" 2>/dev/null || true)"
        if [ -n "$pid" ] && ! kill -0 "$pid" 2>/dev/null; then
            mv "$lock" "$lock.dead.$$" 2>/dev/null && rm -rf "$lock.dead.$$"
            continue
        fi
        [ "$said" = 1 ] || echo "another EDK2 build holds $lock (pid ${pid:-?}): waiting" >&2
        said=1
        tries=$(( tries - 1 ))
        [ "$tries" -gt 0 ] || { echo "ERROR: gave up waiting for $lock; remove it if no build is running" >&2; exit 1; }
        sleep "$poll"
    done
    echo $$ >"$lock/pid"
    WATARI_EDK2_LOCK="$lock"
    trap 'rm -rf "$WATARI_EDK2_LOCK"' EXIT
}
