#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Assembles park.S into a flat binary (Homebrew LLVM, already installed; nothing is downloaded).
#   tools/m1bench/build-park.sh OUT_DIR      -> OUT_DIR/park.bin, prints its path and size
# The stub is position independent (adr); it expects to be loaded at ram-base + 0x2000.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:?usage: build-park.sh OUT_DIR}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
mkdir -p "$OUT"
"$LLVM/clang" --target=aarch64-none-elf -c -o "$OUT/park.o" "$HERE/park.S"
# any link address works: only adr (PC-relative) and no data
"${LD:-ld.lld}" -nostdlib -Ttext=0x200000 -e _park -o "$OUT/park.elf" "$OUT/park.o"
"$LLVM/llvm-objcopy" -O binary "$OUT/park.elf" "$OUT/park.bin"
size=$(wc -c < "$OUT/park.bin" | tr -d ' ')
if [ "$size" -gt 256 ] || [ "$size" -lt 16 ]; then
    echo "ERROR: park.bin is $size bytes, expected 16..256" >&2
    exit 2
fi
echo "$OUT/park.bin $size"
