#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the SPI probe of the M1-like bench (Homebrew LLVM, already installed; nothing is downloaded).
#   el2/guest/bench/build-spiprobe.sh OUT_DIR   -> OUT_DIR/spiprobe.bin  (the entry is usbprobe-start.S: it calls probe_main and reports a sync abort)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:?usage: build-spiprobe.sh OUT_DIR}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
mkdir -p "$OUT"
CFLAGS="--target=aarch64-none-elf -march=armv8.4-a -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O1 -mstrict-align -mgeneral-regs-only -Wall -Wextra"
# shellcheck disable=SC2086
"$LLVM/clang" $CFLAGS -c -o "$OUT/spiprobe.o" "$HERE/spiprobe.c"
"$LLVM/clang" --target=aarch64-none-elf -march=armv8.4-a -c -o "$OUT/spiprobe-start.o" "$HERE/usbprobe-start.S"
"${LD:-ld.lld}" -nostdlib -Ttext=0x800080000 -z max-page-size=4096 --no-rosegment -e _start -o "$OUT/spiprobe.elf" "$OUT/spiprobe-start.o" "$OUT/spiprobe.o"
"$LLVM/llvm-objcopy" -O binary "$OUT/spiprobe.elf" "$OUT/spiprobe.bin"
echo "$OUT/spiprobe.bin $(wc -c < "$OUT/spiprobe.bin" | tr -d ' ')"
