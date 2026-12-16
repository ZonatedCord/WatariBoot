#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the SPI bench EL1 guest (spiguest.c) with the start code and linker script of el2/guest (Homebrew LLVM; nothing is downloaded).
#   el2/guest/bench/build-spiguest.sh OUT_DIR [-DW1=<pa> -DW2=<pa> -DW3=<pa> -DWAIT_MS=<n>]   -> OUT_DIR/spiguest.bin
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
G="$HERE/.."
OUT="${1:?usage: build-spiguest.sh OUT_DIR [defines]}"
shift
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
mkdir -p "$OUT"
CFLAGS="-I$G/../include --target=aarch64-none-elf -march=armv8.3-a -std=c11 -Wall -Wextra -Werror -O2 -ffreestanding -nostdlib -mgeneral-regs-only -mstrict-align -fno-builtin -fno-stack-protector -fpie -fvisibility=hidden -fdirect-access-external-data -mno-outline-atomics"
# shellcheck disable=SC2086
"$LLVM/clang" $CFLAGS "$@" -c "$HERE/spiguest.c" -o "$OUT/spiguest.o"
"$LLVM/clang" --target=aarch64-none-elf -march=armv8.3-a -DSTACK_SIZE=0x2000 -c "$G/start.S" -o "$OUT/spiguest-start.o"
ld.lld -T "$G/linker.ld" -static -nostdlib -z norelro --no-dynamic-linker -z max-page-size=4096 --no-rosegment -o "$OUT/spiguest.elf" "$OUT/spiguest-start.o" "$OUT/spiguest.o"
if "$LLVM/llvm-readelf" -r "$OUT/spiguest.elf" | grep -q 'R_AARCH64'; then echo "spiguest: relocations in a position-independent flat image" >&2; exit 1; fi
"$LLVM/llvm-objcopy" -O binary "$OUT/spiguest.elf" "$OUT/spiguest.bin"
echo "$OUT/spiguest.bin $(wc -c < "$OUT/spiguest.bin" | tr -d ' ')"
