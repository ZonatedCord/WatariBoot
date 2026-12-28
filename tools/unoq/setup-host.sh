#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# setup-host.sh: prepare an Arduino UNO Q (Debian, ARM64) as the m1n1 host (docs/procedures/m3a-host-unoq.md). Runs ON THE BOARD.
#
#   setup-host.sh               check only: says what is there and what is missing, changes nothing
#   setup-host.sh --install     create ~/WatariBoot-host, and DOWNLOAD the pinned m1n1 source (about 2 MB) and four Python packages
#
# No sudo, nothing outside ~/WatariBoot-host, no device is opened. It never replaces an existing m1n1 folder, and a wrong hash stops it.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
H="$HOME/WatariBoot-host"
COMMIT=f41fa7b4837337f43ef89701f65cc59f5b104d5b                               # the pin of m3a-host-setup.md section 6
ZIP_SHA=c6a8f6115e08de74dc715dc72d777e72e578391c6896eafec4ec1d5a33ce7464
IMPORTS='import serial, construct; from m1n1.proxy import UartInterface; from m1n1.proxyutils import ProxyUtils'

[ "$(uname -s)" = Linux ] || { echo "This is for the board (Linux), not for the Mac." >&2; exit 2; }
case "${1:-}" in "") INSTALL=0 ;; --install) INSTALL=1 ;; *) sed -n 3,9p "$0"; exit 2 ;; esac

if [ "$INSTALL" = 1 ]; then
    mkdir -p "$H/work/photos" "$H/native" "$H/downloads"
    if [ -f "$H/env.sh" ] && ! cmp -s "$HERE/board-env.sh" "$H/env.sh"; then cp "$H/env.sh" "$H/env.sh.$(date +%Y%m%d-%H%M%S)"; fi
    cp "$HERE/board-env.sh" "$H/env.sh"
    [ -x "$H/venv/bin/python3" ] || python3 -m venv "$H/venv"
    if [ ! -d "$H/work/m1n1-main" ]; then
        curl -fL -o "$H/downloads/m1n1.zip" "https://github.com/AsahiLinux/m1n1/archive/$COMMIT.zip"
        echo "$ZIP_SHA  $H/downloads/m1n1.zip" | sha256sum -c -
        python3 -I -m zipfile -e "$H/downloads/m1n1.zip" "$H/downloads/unpacked"      # no unzip on the board
        mv -T "$H/downloads/unpacked/m1n1-$COMMIT" "$H/work/m1n1-main"
        echo "$COMMIT $ZIP_SHA" > "$H/work/m1n1-main.pin"
    fi
    "$H/venv/bin/python3" -m pip install --no-cache-dir --only-binary=:all: -r "$H/work/m1n1-main/requirements.txt"
fi

BAD=0
ok()  { echo "OK       $1"; }
bad() { echo "MISSING  $1"; BAD=1; }
for t in gcc make python3 sha256sum; do if command -v "$t" >/dev/null; then ok "$t"; else bad "$t"; fi; done
if [ -f "$H/env.sh" ]; then ok "env.sh"; else bad "env.sh"; fi
if [ "$(cat "$H/work/m1n1-main.pin" 2>/dev/null)" = "$COMMIT $ZIP_SHA" ]; then ok "m1n1 at the pinned commit"; else bad "m1n1 at the pinned commit"; fi
if PYTHONPATH="$H/work/m1n1-main/proxyclient" "$H/venv/bin/python3" -c "$IMPORTS" 2>/dev/null; then ok "proxyclient import"; else bad "proxyclient import"; fi
if id -nG | grep -qw dialout; then ok "group dialout"; else bad "group dialout (serial port access)"; fi
if [ "$(systemctl is-active ModemManager 2>/dev/null)" = active ]; then echo "WARNING  ModemManager is active: it may talk to the m1n1 port; tell Marco before plugging in"; fi
df -h "$HOME" | tail -1 | awk '{print "FREE     " $4 " in " $6}'
[ "$BAD" = 0 ] && echo "BOARD READY" || { echo "NOT READY"; exit 1; }
