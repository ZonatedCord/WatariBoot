#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the USB probe of the M1-like bench (Homebrew LLVM, already installed; nothing is downloaded).
#   el2/guest/bench/build-usbprobe.sh OUT_DIR [bypass|translate]   -> OUT_DIR/usbprobe.bin
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:?usage: build-usbprobe.sh OUT_DIR [bypass|translate]}"
MODE="${2:-bypass}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
DEF=""
case "$MODE" in
    bypass) ;;
    translate) DEF="-DWM1_PROBE_TRANSLATE" ;;
    *) echo "mode must be bypass or translate" >&2; exit 2 ;;
esac
mkdir -p "$OUT"
CFLAGS="--target=aarch64-none-elf -march=armv8.4-a -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -O1 -mstrict-align -mgeneral-regs-only -Wall -Wextra"
# shellcheck disable=SC2086
"$LLVM/clang" $CFLAGS $DEF -c -o "$OUT/usbprobe.o" "$HERE/usbprobe.c"
"$LLVM/clang" --target=aarch64-none-elf -march=armv8.4-a -c -o "$OUT/usbprobe-start.o" "$HERE/usbprobe-start.S"
# linked where QEMU loads an arm64 Image with the machine's ram-base 0x800000000: ram-base + text_offset 0x80000
"${LD:-ld.lld}" -nostdlib -Ttext=0x800080000 -z max-page-size=4096 --no-rosegment -e _start -o "$OUT/usbprobe.elf" "$OUT/usbprobe-start.o" "$OUT/usbprobe.o"
"$LLVM/llvm-objcopy" -O binary "$OUT/usbprobe.elf" "$OUT/usbprobe.bin"
echo "$OUT/usbprobe.bin $(wc -c < "$OUT/usbprobe.bin" | tr -d ' ')"
