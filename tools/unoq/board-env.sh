# SPDX-License-Identifier: MIT
# Sourced in every terminal that runs a command of this page or of the brief (bash).
export HOSTDIR="$HOME/WatariBoot-host"
export MONDAY_OUT="$HOSTDIR/work/monday-board"      # outside the bundles, so that removing a bundle keeps the logs
export WATARI_HOST_TOOLS="$HOSTDIR/native/day7"
export M1N1_DIR="$HOSTDIR/work/m1n1-main"
export PYTHONPATH="$M1N1_DIR/proxyclient"
export PYTHONUNBUFFERED=1                           # lines reach the screen and the log at once
mkdir -p "$HOSTDIR/work/photos" "$MONDAY_OUT"
if [ -f "$HOSTDIR/venv/bin/activate" ]; then . "$HOSTDIR/venv/bin/activate"; fi
logged() {   # logged <step> <command...>: output, errors and exit code, on screen and in a timestamped file
    local log="$HOSTDIR/work/photos/$(date +%Y%m%d-%H%M%S)-$1.txt"; shift
    "$@" 2>&1 | tee "$log"
    echo "exit=${PIPESTATUS[0]}" | tee -a "$log"
}
