#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# copy-to-board.sh: copy the repository tools and the day-7b bundles from the Mac to the UNO Q over ssh (docs/procedures/m3a-host-unoq.md).
#
#   tools/unoq/copy-to-board.sh <user@board> usbladder usbprobe usbhost spikbd-g1b-words      small bundles, about 5 MB each
#   tools/unoq/copy-to-board.sh <user@board> j293                                             the Windows one, about 670 MB
#
# Asks for the board's password once. Copies the committed files only (git archive HEAD) into ~/WatariBoot-host/repo and each bundle into
# ~/WatariBoot-host/work/day7b-<name>, then checks every hash on the board. It never overwrites a bundle that is already there and
# never deletes. Does not touch the M1.
set -euo pipefail
cd "$(dirname "$0")/../.."
[ $# -ge 2 ] || { sed -n 3,10p "$0"; exit 2; }
BOARD="$1"; shift
DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}"
NEED=300                                                              # MB: repository, venv, room to work
for n in "$@"; do
    case "$n" in *[!a-z0-9-]*|"") echo "bad bundle name: $n" >&2; exit 2 ;; esac
    [ -f "$DATA/day7b-$n/bundle/SHA256SUMS" ] || { echo "no bundle $DATA/day7b-$n (is the data disk plugged in?)" >&2; exit 1; }
    NEED=$((NEED + $(du -sm "$DATA/day7b-$n/bundle" | cut -f1)))
done
S="$(mktemp -d /tmp/wbcopy.XXXXXX)"
C=(-o ControlMaster=auto -o "ControlPath=$S/s" -o ControlPersist=10m)
trap 'ssh "${C[@]}" -O exit "$BOARD" 2>/dev/null || true; rm -f "$S/s"; rmdir "$S" 2>/dev/null || true' EXIT
FREE=$(ssh "${C[@]}" "$BOARD" 'mkdir -p ~/WatariBoot-host/repo ~/WatariBoot-host/work; df -Pm ~ | tail -1 | tr -s " " | cut -d" " -f4')
echo "needed: $NEED MB, free on the board: $FREE MB"
[ "$FREE" -gt "$NEED" ] || { echo "not enough room on the board: nothing copied" >&2; exit 1; }
git archive HEAD tools el2 docs edk2-apple | ssh "${C[@]}" "$BOARD" 'tar -x -C ~/WatariBoot-host/repo'
git rev-parse HEAD | ssh "${C[@]}" "$BOARD" 'cat > ~/WatariBoot-host/repo/COMMIT'
for n in "$@"; do
    if ssh "${C[@]}" "$BOARD" "test -e ~/WatariBoot-host/work/day7b-$n"; then echo "day7b-$n is already there: checked only"
    else COPYFILE_DISABLE=1 tar -c --no-xattrs --exclude ./out -C "$DATA/day7b-$n/bundle" . |
        ssh "${C[@]}" "$BOARD" "mkdir ~/WatariBoot-host/work/day7b-$n && tar -x -C ~/WatariBoot-host/work/day7b-$n"; fi
    ssh "${C[@]}" "$BOARD" "cd ~/WatariBoot-host/work/day7b-$n && sha256sum --quiet -c SHA256SUMS && { [ ! -f winram/winram.img.sha256 ] || (cd winram && sha256sum --quiet -c winram.img.sha256); }"
    WANT=$(shasum -a 256 "$DATA/day7b-$n/bundle/SHA256SUMS" | cut -d' ' -f1)
    GOT=$(ssh "${C[@]}" "$BOARD" "sha256sum ~/WatariBoot-host/work/day7b-$n/SHA256SUMS" | cut -d' ' -f1)
    [ "$WANT" = "$GOT" ] || { echo "day7b-$n on the board is NOT the one on the data disk" >&2; exit 1; }
    echo "OK day7b-$n"
done
echo "COPIED AND CHECKED. Next, on the board: bash ~/WatariBoot-host/repo/tools/unoq/setup-host.sh --install"
