#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the conformance payload of the M1-like bench (Homebrew LLVM, already installed; nothing is downloaded).
#   el2/guest/bench/build.sh OUT_DIR     -> OUT_DIR/conform.bin
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:?usage: build.sh OUT_DIR}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
mkdir -p "$OUT"
"$LLVM/clang" --target=aarch64-none-elf -march=armv8.4-a -c -o "$OUT/conform.o" "$HERE/conform.S"
"${LD:-ld.lld}" -nostdlib -Ttext=0x200000 -e _start -o "$OUT/conform.elf" "$OUT/conform.o"
"$LLVM/llvm-objcopy" -O binary "$OUT/conform.elf" "$OUT/conform.bin"
echo "$OUT/conform.bin $(wc -c < "$OUT/conform.bin" | tr -d ' ')"
