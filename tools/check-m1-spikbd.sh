#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# watari-spi-kbd: module-list check of tools/build-edk2-m1.sh for the keyboard flavours (host-tested: tools/test-spikbd-flavour.sh).
#   tools/check-m1-spikbd.sh <built-modules.txt> <spikbd 0|1> <spikbd_win 0|1>
#   neither       no WatariSpiKbd* module or library
#   --spikbd      WatariSpiKbdSsdtDxe and WatariSpiKbdProbeDxe
#   --spikbd-win  WatariSpiKbdSsdtDxe and NOT WatariSpiKbdProbeDxe (our probe must not touch the hardware before Windows)
set -euo pipefail
[ $# -eq 3 ] || { echo "usage: $0 <built-modules.txt> <spikbd 0|1> <spikbd_win 0|1>" >&2; exit 2; }
LIST="$1"; KBD="$2"; WIN="$3"
[ -s "$LIST" ] || { echo "ERROR: module list $LIST is missing or empty" >&2; exit 1; }
case "$KBD$WIN" in 00|10|01) ;; *) echo "ERROR: spikbd=$KBD and spikbd_win=$WIN: each is 0 or 1, never both" >&2; exit 2 ;; esac
has() { grep -qE "(^|/)$1\$" "$LIST"; }
if [ "$KBD$WIN" = 00 ]; then
    if grep -E 'WatariSpiKbd' "$LIST" >&2; then echo "ERROR: keyboard module(s) listed above in a build without --spikbd / --spikbd-win" >&2; exit 1; fi
    exit 0
fi
has WatariSpiKbdSsdtDxe || { echo "ERROR: the keyboard build does not contain WatariSpiKbdSsdtDxe" >&2; exit 1; }
if [ "$KBD" = 1 ]; then
    has WatariSpiKbdProbeDxe || { echo "ERROR: --spikbd build does not contain WatariSpiKbdProbeDxe" >&2; exit 1; }
else
    if has WatariSpiKbdProbeDxe; then echo "ERROR: --spikbd-win build contains WatariSpiKbdProbeDxe" >&2; exit 1; fi
fi
