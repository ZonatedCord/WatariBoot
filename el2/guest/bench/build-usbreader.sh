#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the EL1 USB reader guest of the watari-usb G1b bench (Homebrew LLVM, already installed; nothing is downloaded).
#   el2/guest/bench/build-usbreader.sh OUT_DIR TEST [PRESENT_MASK]   -> OUT_DIR/usbreader-<TEST>.bin
# TEST = the -DUSB_TEST value of usbreader.c (0 read, 1 write-dart0, 2 write-dwc3, 3 beyond, 4 neighbour, 5 ctl1, 6 window-only, 7 off, 8 u9-gctl).
# -fno-jump-tables also stops the switch-to-lookup-table conversion (a table of string pointers needs relocations that this flat image does not have).
# Same toolchain flags and the same start.S / linker.ld as el2/guest (a flat position-independent arm64 Image, no relocations, no libc).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
GUEST="$(cd "$HERE/.." && pwd)"
ROOT="$(cd "$GUEST/../.." && pwd)"
OUT="${1:?usage: build-usbreader.sh OUT_DIR TEST [PRESENT_MASK]}"
TEST="${2:?usage: build-usbreader.sh OUT_DIR TEST [PRESENT_MASK]}"
MASK="${3:-7}"
LLVM="${LLVM:-/opt/homebrew/opt/llvm/bin}"
CORE="$ROOT/edk2-apple/WatariM1Pkg/Drivers/WatariUsbProbeDxe"
mkdir -p "$OUT"
CFLAGS="-I$GUEST -I$ROOT/el2/include -I$CORE --target=aarch64-none-elf -march=armv8.3-a -std=c11 -Wall -Wextra -Werror -O2 -g -ffreestanding -nostdlib -mgeneral-regs-only -mstrict-align -fno-builtin -fno-stack-protector -fpie -fvisibility=hidden -fdirect-access-external-data -mno-outline-atomics -fno-jump-tables -DWUP_HOST"
# shellcheck disable=SC2086
"$LLVM/clang" $CFLAGS -DUSB_TEST="$TEST" -DPRESENT_MASK="$MASK" -c "$HERE/usbreader.c" -o "$OUT/usbreader-$TEST.o"
# shellcheck disable=SC2086
"$LLVM/clang" $CFLAGS -c "$CORE/WatariUsbProbeCore.c" -o "$OUT/usbcore.o"
"$LLVM/clang" --target=aarch64-none-elf -march=armv8.3-a -g -DSTACK_SIZE=0x2000 -c "$GUEST/start.S" -o "$OUT/usbreader-start.o"
"${LD:-ld.lld}" -T "$GUEST/linker.ld" -static -nostdlib -z norelro --no-dynamic-linker -z max-page-size=4096 --no-rosegment \
    -o "$OUT/usbreader-$TEST.elf" "$OUT/usbreader-start.o" "$OUT/usbreader-$TEST.o" "$OUT/usbcore.o"
if "$LLVM/llvm-readelf" -r "$OUT/usbreader-$TEST.elf" | grep -q 'R_AARCH64'; then echo "usbreader: relocations in a position-independent flat image" >&2; exit 1; fi
if "$LLVM/llvm-readelf" -S "$OUT/usbreader-$TEST.elf" | grep -qE '\.got|\.rela|\.dynamic'; then echo "usbreader: GOT/dynamic sections present" >&2; exit 1; fi
if "$LLVM/llvm-nm" "$OUT/usbreader-$TEST.elf" | grep -E ' U (memcpy|memset|memcmp|strlen)$'; then echo "usbreader: needs libc" >&2; exit 1; fi
"$LLVM/llvm-objcopy" -O binary "$OUT/usbreader-$TEST.elf" "$OUT/usbreader-$TEST.bin"
echo "$OUT/usbreader-$TEST.bin $(wc -c < "$OUT/usbreader-$TEST.bin" | tr -d ' ')"
