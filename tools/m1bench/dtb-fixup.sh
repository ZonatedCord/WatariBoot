#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# dtb-fixup.sh: the job m1n1's kboot_prepare_dt() does on the real machine, as data (TASKS 2.1).
#
#   tools/m1bench/dtb-fixup.sh --out DIR [--ram-base 0x800000000] [--ram-size 0x40000000]
#                              [--dts tools/m3a/j293-minimal.dts] [--layer wel2.bin] [--spin-offset 0x1000]
#                              [--fb WxH]
#
# 1. compiles the DTS (dtc) and prints the sha256 of the compiled blob;
# 2. sets /memory@800000000 reg to (ram-base, ram-size) = the RAM QEMU really has;
# 3. keeps framebuffer@0 disabled; adds reserved-memory children for the spin-table area and (with --layer) the layer image;
# 4. writes cpu-release-addr = SPIN_BASE + 8 * idx into cpu@... of the secondaries (idx = MPIDR index of HF-02: reg & 0xff,
#    plus 4 when Aff1 (reg bit 8) is set); SPIN_BASE = ram-base + spin-offset, the constant park.S derives from its own address;
# 4b. with --fb WxH: enables framebuffer@0 as an x8r8g8b8 panel (stride 4*W) in the top of the RAM, a no-map reserved-memory child (bench
#     panel: a screenshot of the guest framebuffer, run-usb-g2.sh); the base is printed on stderr as "fb base=0x... ...". Without it the node stays disabled.
# 5. writes the dump of the result (OUT/j293-bench.dts) to compare with what the layer's parser reads (R11).
# Needs dtc, fdtput, fdtget (Homebrew dtc, already installed). Prints the DTB path on stdout, the rest on stderr.
# Exit 0 ok, 2 usage or environment error.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT=""; RAM_BASE=0x800000000; RAM_SIZE=0x40000000; DTS="$ROOT/tools/m3a/j293-minimal.dts"; LAYER=""; SPIN_OFF=0x1000; FB=""
while [ $# -gt 0 ]; do
    case "$1" in
        --out) OUT="$2"; shift 2 ;;
        --ram-base) RAM_BASE="$2"; shift 2 ;;
        --ram-size) RAM_SIZE="$2"; shift 2 ;;
        --dts) DTS="$2"; shift 2 ;;
        --layer) LAYER="$2"; shift 2 ;;
        --spin-offset) SPIN_OFF="$2"; shift 2 ;;
        --fb) FB="$2"; shift 2 ;;
        *) echo "usage: dtb-fixup.sh --out DIR [--ram-base N] [--ram-size N] [--dts FILE] [--layer BIN] [--spin-offset N] [--fb WxH]" >&2; exit 2 ;;
    esac
done
[ -n "$OUT" ] || { echo "ERROR: --out DIR is required" >&2; exit 2; }
for t in dtc fdtput fdtget; do command -v "$t" >/dev/null || { echo "ERROR: $t not found (Homebrew dtc)" >&2; exit 2; }; done
[ -f "$DTS" ] || { echo "ERROR: $DTS not found" >&2; exit 2; }
(( RAM_BASE % 0x40000000 == 0 )) || { echo "ERROR: --ram-base must be a multiple of 1 GiB (QEMU rule)" >&2; exit 2; }
(( RAM_SIZE > 0 && RAM_SIZE % 0x100000 == 0 )) || { echo "ERROR: --ram-size must be a non-zero multiple of 1 MiB" >&2; exit 2; }

mkdir -p "$OUT"
DTB="$OUT/j293-bench.dtb"
dtc -q -I dts -O dtb -o "$DTB" "$DTS"
echo "source dtb sha256: $(shasum -a 256 "$DTB" | cut -d' ' -f1)" >&2

hi() { printf '%x' $(( $1 >> 32 )); }
lo() { printf '%x' $(( $1 & 0xffffffff )); }
SPIN_BASE=$(( RAM_BASE + SPIN_OFF ))
SPIN_SIZE=0x2000   # the spin table (+0x1000) and the parking stub (+0x2000) the bench loads right after it

# 2. memory: the node keeps its name (memory@800000000); QEMU rewrites /memory@... itself (R11)
fdtput -t x "$DTB" /memory@800000000 reg "$(hi "$RAM_BASE")" "$(lo "$RAM_BASE")" "$(hi "$RAM_SIZE")" "$(lo "$RAM_SIZE")"

# 3. framebuffer stays disabled (the bench console is the S5L UART); reserved-memory children
[ "$(fdtget "$DTB" /chosen/framebuffer@0 status)" = "disabled" ] || { echo "ERROR: framebuffer@0 is not disabled in $DTS" >&2; exit 2; }
fdtput -c "$DTB" "/reserved-memory/spin-table@$(printf '%x' "$SPIN_BASE")"
fdtput -t x "$DTB" "/reserved-memory/spin-table@$(printf '%x' "$SPIN_BASE")" reg "$(hi "$SPIN_BASE")" "$(lo "$SPIN_BASE")" "$(hi "$SPIN_SIZE")" "$(lo "$SPIN_SIZE")"
fdtput "$DTB" "/reserved-memory/spin-table@$(printf '%x' "$SPIN_BASE")" no-map
if [ -n "$LAYER" ]; then
    [ -f "$LAYER" ] || { echo "ERROR: $LAYER not found" >&2; exit 2; }
    LBASE=$(( RAM_BASE + 0x80000 ))   # QEMU -kernel: RAM base + text_offset 0x80000 (el2/boot/linker.ld)
    LSIZE=$(( ( $(wc -c < "$LAYER") + 0x3fff ) / 0x4000 * 0x4000 ))
    fdtput -c "$DTB" "/reserved-memory/watari-layer@$(printf '%x' "$LBASE")"
    fdtput -t x "$DTB" "/reserved-memory/watari-layer@$(printf '%x' "$LBASE")" reg "$(hi "$LBASE")" "$(lo "$LBASE")" "$(hi "$LSIZE")" "$(lo "$LSIZE")"
    fdtput "$DTB" "/reserved-memory/watari-layer@$(printf '%x' "$LBASE")" no-map
fi

# 4. cpu-release-addr of the secondaries (cpu@0 is the boot core)
for node in $(fdtget -l "$DTB" /cpus); do
    reg=$(fdtget -t x "$DTB" "/cpus/$node" reg | awk '{print $NF}')
    idx=$(( 0x$reg & 0xff ))
    (( (0x$reg >> 8) & 0xff )) && idx=$(( idx + 4 )) || true
    [ "$idx" -eq 0 ] && continue
    slot=$(( SPIN_BASE + 8 * idx ))
    fdtput -t x "$DTB" "/cpus/$node" cpu-release-addr "$(hi "$slot")" "$(lo "$slot")"
done

# 4b. the bench panel (optional): the top of the RAM, 16 KB aligned, reserved so that it is not guest memory
if [ -n "$FB" ]; then
    FW=${FB%x*}; FH=${FB#*x}
    [[ "$FW" =~ ^[0-9]+$ && "$FH" =~ ^[0-9]+$ ]] || { echo "ERROR: --fb needs WxH" >&2; exit 2; }
    FSTRIDE=$(( 4 * FW )); FBYTES=$(( (FSTRIDE * FH + 0x3fff) / 0x4000 * 0x4000 ))
    FBASE=$(( RAM_BASE + RAM_SIZE - FBYTES ))
    FN="/chosen/framebuffer@0"
    fdtput -t x "$DTB" "$FN" reg "$(hi "$FBASE")" "$(lo "$FBASE")" "$(hi "$FBYTES")" "$(lo "$FBYTES")"
    fdtput -t i "$DTB" "$FN" width "$FW"
    fdtput -t i "$DTB" "$FN" height "$FH"
    fdtput -t i "$DTB" "$FN" stride "$FSTRIDE"
    fdtput -t s "$DTB" "$FN" format x8r8g8b8
    fdtput -t s "$DTB" "$FN" status okay
    # The panel must not be guest RAM: the guest (EDK2) allocates from /memory, so /memory is also shrunk to end below the panel, on a
    # 32 MB boundary (the layer rounds guest RAM inward to 32 MB anyway), and the no-map reservation below is the second fence.
    # run-usb-g2.sh checks the layer's "RAM end" line against the panel base.
    fdtput -t x "$DTB" /memory@800000000 reg "$(hi "$RAM_BASE")" "$(lo "$RAM_BASE")" "$(hi $(( (FBASE & ~0x1ffffff) - RAM_BASE )))" "$(lo $(( (FBASE & ~0x1ffffff) - RAM_BASE )))"
    fdtput -c "$DTB" "/reserved-memory/bench-fb@$(printf '%x' "$FBASE")"
    fdtput -t x "$DTB" "/reserved-memory/bench-fb@$(printf '%x' "$FBASE")" reg "$(hi "$FBASE")" "$(lo "$FBASE")" "$(hi "$FBYTES")" "$(lo "$FBYTES")"
    fdtput "$DTB" "/reserved-memory/bench-fb@$(printf '%x' "$FBASE")" no-map
    echo "fb base=$(printf '0x%x' "$FBASE") size=$FBYTES ${FW}x${FH} stride=$FSTRIDE x8r8g8b8" >&2
fi

# 5. the dump to compare with the layer's reading of the FDT
dtc -q -I dtb -O dts -o "$OUT/j293-bench.dts" "$DTB"
echo "final dtb sha256:  $(shasum -a 256 "$DTB" | cut -d' ' -f1)" >&2
echo "$DTB"
