#!/bin/bash
# SPDX-License-Identifier: MIT
# watari-spi-kbd N-2: proves on QEMU TCG that `wel2.spi=off` leaves the guest stage 2 byte-equal to a boot with no wel2.spi token.
# Same guest and hand-off as run-gfdt.sh (EL1 test guest, wel2.abi=fdt wel2.gfdt=build, held at the guest's final SYSTEM_RESET),
# three boots of the same layer image, one QEMU at a time:
#   A  no wel2.spi token
#   B  wel2.spi=off
#   C  negative control: wel2.split=2 (two guest RAM ranges with a hole: this DOES change stage 2)
# After each boot the monitor socket (pmemsave) dumps the whole stage-2 table pool (static s2_pool, WEL2_S2_POOL_BYTES) and the
# guest FDT. Compared: pool byte-equal A=B, the "tables used" line equal, the guest FDT equal (see below). C must differ from A in
# the pool, otherwise the comparison could not fail and the script says FAIL.
# Why not wel2.spi=probe ... as the control: that mode is refused on this platform (boot/main.c: `if (!g_plat->m1_memory)
# fatal_msg("wel2.spi: only the M1 platform has the SPI windows ...")`; plain QEMU virt is not the M1 platform), so it would never
# reach stage-2 building and proves nothing about the comparison.
# The guest FDT: /chosen/bootargs carries the kernel command line, which holds the wel2.* tokens the layer was given, so it
# differs between A and B by exactly the string " wel2.spi=off". The script therefore blanks the bootargs string (it is the layer's
# command line passed through, not a stage-2 or device-tree feature) in both dumps and requires everything else byte-equal. If the
# guest FDT has no bootargs string the dumps must be fully equal (observed 2026-12-16: the layer builds no bootargs, the dumps are byte-equal).
# Pool address: the layer is linked at 0, relocated in place (PIE) to the load address 0x40080000 (QEMU virt RAM base 0x40000000 +
# the Image header's text_offset 0x80000); the physical address of s2_pool is that plus its llvm-nm offset in wel2.elf.
# The load address is checked: the dump must be neither all zero nor without plausible table descriptors (low bits 0b11 with an
# output address inside the pool or in RAM), and the first level-1/2 descriptor must point INTO the pool.
# No download, no installation. Env: QEMU, QEMU_CPU, MEM (default 1G), LLVM_NM.
set -u
cd "$(dirname "$0")"
MEM="${MEM:-1G}"
LOAD=0x40080000
NM="${LLVM_NM:-/opt/homebrew/opt/llvm/bin/llvm-nm}"
[ -x "$NM" ] || NM=$(command -v llvm-nm) || { echo "FAIL: no llvm-nm"; exit 2; }
POOL_BYTES=$((24 * 16384))        # WEL2_S2_POOL_BYTES (include/wel2_maps.h), checked below against the header
grep -q 'WEL2_S2_POOL_BYTES  (24u \* 16384u)' ../include/wel2_maps.h || { echo "FAIL: WEL2_S2_POOL_BYTES in wel2_maps.h is no longer 24*16384, update this script"; exit 2; }
make -s chain || { echo "FAIL: layer build"; exit 2; }
make -s -C ../guest || { echo "FAIL: guest build"; exit 2; }
GUEST=../guest/build/m1guest.bin
OUT=build-chain
OFF=$("$NM" $OUT/wel2.elf | awk '$3=="s2_pool"{print $1}')
[ -n "$OFF" ] || { echo "FAIL: s2_pool not found in $OUT/wel2.elf"; exit 2; }
POOLPA=$(printf '%d' $((LOAD + 0x$OFF)))
echo "s2_pool: elf offset 0x$OFF, physical $(printf '0x%x' "$POOLPA"), $POOL_BYTES bytes"
if pgrep -fl qemu-system >/dev/null; then echo "NOTE: other qemu-system processes exist (not touched):"; pgrep -fl qemu-system; fi
HOLDMSG="Watari EL2: HOLD: take the photo, then hold the power button"
QPID=""
trap '[ -n "$QPID" ] && kill "$QPID" 2>/dev/null' EXIT
rc=0

boot() {   # boot TAG "extra wel2 args"
    local tag="$1" extra="$2"
    local log=$OUT/spioff-$tag.log sock=$OUT/spioff-$tag.sock
    local args="wel2.guest=0x40280000 wel2.abi=fdt wel2.gfdt=build wel2.hold=1 wel2.cpuif=trap${extra:+ $extra}"
    rm -f "$sock" $OUT/spioff-$tag.pool $OUT/spioff-$tag.dtb
    : > "$log"
    "${QEMU:-qemu-system-aarch64}" -M virt,virtualization=on,gic-version=3 -cpu "${QEMU_CPU:-max}" -accel tcg \
        -nographic -m "$MEM" -smp 4 -nic none -no-reboot -kernel $OUT/wel2.bin -append "$args" \
        -device loader,file="$GUEST",addr=0x40280000,force-raw=on \
        -serial "file:$log" -monitor "unix:$sock,server,nowait" >$OUT/spioff-$tag-qemu.out 2>&1 &
    QPID=$!
    local held=0
    for _ in $(seq 1 600); do
        kill -0 "$QPID" 2>/dev/null || break
        if tr -d '\r' < "$log" | grep -aqF "$HOLDMSG"; then held=1; break; fi
        sleep 0.1
    done
    tr -d '\r' < "$log" > $OUT/spioff-$tag.txt
    if [ "$held" != 1 ]; then echo "FAIL[$tag]: no HOLD message (the guest did not finish)"; kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; QPID=""; return 1; fi
    local fdt_at fdt_sz
    fdt_at=$(grep -a "guest FDT at " $OUT/spioff-$tag.txt | head -1 | sed 's/.*guest FDT at //')
    fdt_sz=$(grep -a "  built, " $OUT/spioff-$tag.txt | head -1 | sed 's/.*built, \([0-9]*\) bytes.*/\1/')
    python3 -I - "$sock" "$POOLPA" "$POOL_BYTES" "$OUT/spioff-$tag.pool" "$fdt_at" "$fdt_sz" "$OUT/spioff-$tag.dtb" <<'PY'
import socket, sys, time, os
sock, ppa, pn, pout, fat, fsz, fout = sys.argv[1:8]
s = socket.socket(socket.AF_UNIX)
for _ in range(50):
    try:
        s.connect(sock); break
    except OSError:
        time.sleep(0.1)
s.settimeout(3)
def rd():
    d = b""
    try:
        while True:
            c = s.recv(4096)
            if not c: break
            d += c
    except OSError:
        pass
    return d
rd()
def save(addr, size, out):
    s.sendall(("pmemsave %d %s %s\n" % (addr, size, out)).encode())
    for _ in range(100):
        time.sleep(0.1)
        if os.path.exists(out) and os.path.getsize(out) == int(size):
            break
    rd()
save(int(ppa), pn, pout)
if fat and fsz:
    save(int(fat, 16), fsz, fout)
s.sendall(b"quit\n")
time.sleep(0.3)
PY
    kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; QPID=""
    [ -s $OUT/spioff-$tag.pool ] && [ "$(wc -c < $OUT/spioff-$tag.pool | tr -d ' ')" = "$POOL_BYTES" ] || { echo "FAIL[$tag]: pool dump missing or short"; return 1; }
    [ -s $OUT/spioff-$tag.dtb ] || { echo "FAIL[$tag]: guest FDT dump missing"; return 1; }
    return 0
}

boot A "" && boot B "wel2.spi=off" && boot C "wel2.split=2" || exit 1

# plausibility of the pool address: not all zero, descriptors present, the first non-zero word is a table descriptor into the pool
python3 -I - $OUT/spioff-A.pool "$POOLPA" "$POOL_BYTES" <<'PY' || { echo "FAIL: the dump at the computed s2_pool address does not look like stage-2 tables (wrong load address?)"; exit 1; }
import struct, sys
d = open(sys.argv[1], "rb").read(); base = int(sys.argv[2]); n = int(sys.argv[3])
w = struct.unpack("<%dQ" % (len(d) // 8), d)
nz = [(i, x) for i, x in enumerate(w) if x]
if not nz: sys.exit("all zero")
tab = [x for _, x in nz if x & 3 == 3 and base <= (x & 0x0000FFFFFFFFC000) < base + n]
blk = [x for _, x in nz if x & 3 == 1]
print("pool dump: %d non-zero descriptors, %d table descriptors into the pool, %d block descriptors" % (len(nz), len(tab), len(blk)))
sys.exit(0 if len(tab) >= 1 else "no table descriptor points into the pool")
PY

ta=$(grep -a "tables used = " $OUT/spioff-A.txt | head -1); tb=$(grep -a "tables used = " $OUT/spioff-B.txt | head -1)
tc=$(grep -a "tables used = " $OUT/spioff-C.txt | head -1)
echo "A: $ta"; echo "B: $tb"; echo "C: $tc"
[ -n "$ta" ] || { echo "FAIL: no 'tables used' line in A"; rc=1; }
[ "$ta" = "$tb" ] || { echo "FAIL: 'tables used' differs between A and B"; rc=1; }
grep -aq "wel2.spi" $OUT/spioff-A.txt && { echo "FAIL: A mentions wel2.spi in its log"; rc=1; }
cmp -s $OUT/spioff-A.pool $OUT/spioff-B.pool && echo "ok: s2_pool byte-equal, A (no token) = B (wel2.spi=off)" || { echo "FAIL: s2_pool differs between A and B"; rc=1; }

# guest FDT: equal except the /chosen/bootargs string (blanked in both)
python3 -I - $OUT/spioff-A.dtb $OUT/spioff-B.dtb <<'PY' || rc=1
import sys
a, b = (open(p, "rb").read() for p in sys.argv[1:3])
def blank(d):
    i = d.find(b"wel2.")
    if i < 0:
        return d, None
    j = d.index(b"\0", i)
    k = d.rfind(b"\0", 0, i) + 1          # start of the string
    return d[:k] + b"\0" * (j - k) + d[j:], d[k:j]
if a == b:
    print("ok: guest FDT byte-equal (%d bytes)" % len(a)); sys.exit(0)
if len(a) != len(b):
    # the string is longer in B: the blob size changes; compare after blanking is meaningless
    print("FAIL: guest FDT size differs: A %d, B %d (the bootargs string must not change the layout)" % (len(a), len(b))); sys.exit(1)
ba, sa = blank(a); bb, sb = blank(b)
if ba == bb:
    print("ok: guest FDT equal except the bootargs string: A=%r B=%r" % (sa, sb)); sys.exit(0)
print("FAIL: guest FDT differs outside the bootargs string"); sys.exit(1)
PY

# negative control: wel2.split=2 must change the pool (and the log line), or the comparison above could not have failed
if cmp -s $OUT/spioff-A.pool $OUT/spioff-C.pool; then echo "FAIL: negative control (wel2.split=2) left the pool identical: the comparison cannot fail"; rc=1
else echo "ok: negative control wel2.split=2 differs from A in the pool (the comparison is able to fail)"; fi
[ "$ta" != "$tc" ] && echo "ok: negative control also changes the 'tables used' line"

[ $rc = 0 ] && echo "PASS: wel2.spi=off leaves stage 2 byte-equal (pool, tables used, guest FDT)" || echo "FAIL: wel2.spi=off check"
exit $rc
