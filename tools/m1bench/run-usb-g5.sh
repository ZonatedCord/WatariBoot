#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# run-usb-g5.sh: bench B of watari-usb gate G5 (U-39). The `--usbboot` EDK2 firmware on the M1-like QEMU machine (as run-usb-g3.sh: -M
# virt,m1-like=on,wm1-usb=on,wm1-trace=on, the G3 TEST layer make -C el2/boot chain-usbg3) with `usb-storage` disks on the modelled xHCI.
# Every disk is a new regular file of the run folder, attached WRITABLE (so a write would show), built from our own synthetic bytes
# (usb-g5-disk.py). The boot file is our own stand-in (usb-g5-stub.c), never a Microsoft file.
#
#   tools/m1bench/run-usb-g5.sh <case|all> [--timeout S]
#   cases:
#     g5-boot        tagged disk with an ESP holding \EFI\BOOT\BOOTAA64.EFI: approved, SSDT installed, the stand-in runs from USB
#     g5-bootmgfw    the same with only \EFI\Microsoft\Boot\bootmgfw.efi
#     g5-ebs         the stand-in calls ExitBootServices: USBCMD.R/S=0 and USBSTS.HCH=1 read from the controller after it
#     g5-ctl1        as g5-boot on controller 1 (wel2.usb.ctl=1, model option wm1-usb-ctl1): the SSDT is the one of controller 1
#     g5-ramdisk     a RAM disk AND an approved USB disk: the RAM disk boots
#     g5-cca         wel2.usb.dmatype=noncoherent with a _CCA=1 firmware: the SSDT is refused with a line
#     g5-late        the disk is plugged in 2 s after the firmware banner: approved and the stand-in boots from it
#     g5-toolate     after the decision the approved disk is swapped for a second one while the boot file loads: the second disk
#                    is never booted nor written (the model has one root port, so "a second disk" is a swap)
#     g5-apfs g5-ntfs g5-badprimary g5-badbackup g5-twodisks g5-twoluns g5-nodisk   refused: halt, no write opcode, disks
#                    byte-identical, no SSDT. g5-twodisks goes through a usb-hub (the DWC3 model has ONE root port, so the hub is counted
#                    as a device too); g5-twoluns is one usb-bot device with two approvable units
#     g5-hub g5-hub-second g5-hub-late g5-hub-hid   firmware --usbboot --usb-hubs (or FD=), TWO chained usb-hubs on the root port: one good
#                    stick approved and booted; a second stick on the hub refused; the stick plugged in 2 s after the banner approved; a
#                    keyboard on the hub refused
#     g5-hub-bill g5-hub-bill-second   the owner's adapter (2026-12-29): two hubs, a USB-C billboard (our QEMU device watari-usb-billboard)
#                    and the stick: approved and booted; the same with a second stick: refused. `all-hubs` runs these six
#     g5-hub-off     the default (hubs OFF) firmware behind the same two hubs: refused
#     g5-refuse-gate wel2.usb=off: no xHCI registered, controller untouched, SCSI trace empty, halt
#   U-38 write cases (gate G5a; firmware --usbboot --usbwrite, default WATARI_M1_EFI-usbboot-usbwrite-u38b.fd; `all-write` runs them):
#     g5-write-coherent, g5-write-noncoherent   the firmware writes the seeded pattern and halts; PASS only if verify-write-test.py
#                    reads it in the backing file, everything outside the written region is byte-identical, every WRITE of the SCSI
#                    trace falls inside the region (which they cover exactly once) and no OS or stand-in ran
#     g5-write-twice two runs on the same image (the second reuses the first one's disk): seeds differ, both verified
#     g5-write-untagged   untagged disk: refused, zero write opcodes, file unchanged
#     g5-write-corrupt    negative of the judge: doctored copies of the newest passing g5-write-coherent run (one flipped byte inside,
#                    one outside the region, one extra WRITE in the trace) must all FAIL, the untouched copy must PASS. No QEMU.
# Exit 0 = PASS, 1 = FAIL, 2 = setup, 77 = no patched QEMU. One QEMU at a time (lock directory). Firmware:
# $WATARI_DATA/build-m1/WATARI_M1_EFI-usbboot-u39b.fd (WATARI_M1_USB_CID=... WATARI_M1_USB_CCA=... WATARI_M1_BUILD_TAG=u39b
# tools/build-edk2-m1.sh --usbboot), or FD=. Runs under $WATARI_DATA/run-g5-u39 (WM1_RUNS=). Nothing is downloaded.
# `run-usb-g5.sh judge <case> <run dir>` judges an existing run folder again (used to prove a judge on a doctored copy).
#
# Honest limits: as run-usb-g3.sh (no caches, our own DWC3/DART models): a PASS is "bench-consistent", not a statement about the M1.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"

if [ -z "${WM1_CLEAN:-}" ]; then
    PASS=(WM1_CLEAN=1 PATH="/opt/homebrew/bin:/opt/homebrew/opt/llvm/bin:/opt/homebrew/opt/lld/bin:/usr/bin:/bin:/usr/sbin:/sbin"
          QEMU="${QEMU:-/private/tmp/watari-qemu-g2/build/qemu-system-aarch64}"
          WATARI_DATA="${WATARI_DATA:-/Volumes/Arthur Fonzarelli/WatariBoot-data}")
    [ -n "${WM1_RUNS:-}" ] && PASS+=(WM1_RUNS="$WM1_RUNS")
    [ -n "${FD:-}" ] && PASS+=(FD="$FD")
    [ -n "${G5_ORDER:-}" ] && PASS+=(G5_ORDER="$G5_ORDER")
    [ -n "${WM1_DISK:-}" ] && PASS+=(WM1_DISK="$WM1_DISK")
    exec env -i "${PASS[@]}" bash "$0" "$@"
fi

CASES="g5-boot g5-bootmgfw g5-ebs g5-ramdisk g5-late g5-toolate g5-apfs g5-ntfs g5-badprimary g5-badbackup g5-twodisks g5-twoluns g5-nodisk g5-refuse-gate g5-ctl1 g5-cca"
HCASES="g5-hub g5-hub-second g5-hub-late g5-hub-hid g5-hub-bill g5-hub-bill-second"
WCASES="g5-write-coherent g5-write-noncoherent g5-write-twice g5-write-untagged g5-write-corrupt"
CASE="${1:-}"; [ -n "$CASE" ] || { sed -n 2,39p "$0"; exit 2; }
shift
JUDGE_ONLY=""
if [ "$CASE" = judge ]; then CASE="${1:-}"; JUDGE_ONLY="${2:-}"; [ -d "$JUDGE_ONLY" ] || { echo "judge <case> <run dir>" >&2; exit 2; }; shift 2; fi
TMO=600
while [ $# -gt 0 ]; do
    case "$1" in
        --timeout) TMO="$2"; shift 2 ;;
        *) echo "unknown option $1" >&2; exit 2 ;;
    esac
done

if [ "$CASE" = all ] || [ "$CASE" = all-write ] || [ "$CASE" = all-hubs ]; then
    RC=0
    [ "$CASE" = all-write ] && CASES="$WCASES"
    [ "$CASE" = all-hubs ] && CASES="$HCASES"
    for c in $CASES; do bash "$0" "$c" --timeout "$TMO" || RC=1; done
    [ "$RC" = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
    exit $RC
fi
case " $CASES $WCASES $HCASES g5-hub-off " in *" $CASE "*) ;; *) echo "unknown case $CASE" >&2; exit 2 ;; esac

py() { /usr/bin/python3 -I "$@"; }
VERIFY="$ROOT/tools/usb-install/verify-write-test.py"
IS_WRITE=""; case "$CASE" in g5-write-*) IS_WRITE=1 ;; esac
sha() { shasum -a 256 "$1" | cut -d' ' -f1; }

run_qemu() {
    [ -x "$QEMU" ] || { echo "SKIP: no G2 QEMU build at $QEMU (see run-usb-g2.sh)"; exit 77; }
    "$QEMU" -M virt,help 2>&1 | grep -q 'wm1-usb=' || { echo "SKIP: $QEMU has no wm1-usb option"; exit 77; }
    [ -d "$WATARI_DATA" ] || { echo "ERROR: $WATARI_DATA not found" >&2; exit 2; }
    GUESTBIN="${FD:-$WATARI_DATA/build-m1/WATARI_M1_EFI-usbboot$([ -n "$IS_WRITE" ] && echo -usbwrite-u38b || echo -u39b).fd}"
    case " $HCASES " in *" $CASE "*) GUESTBIN="${FD:-$WATARI_DATA/build-m1/WATARI_M1_EFI-usbboot-hubs-uhub.fd}" ;; esac
    [ -f "$GUESTBIN" ] || { echo "ERROR: $GUESTBIN missing (see the header)" >&2; exit 2; }
    pgrep qemu-system >/dev/null 2>&1 && { echo "ERROR: a qemu-system process is running (one QEMU at a time)" >&2; exit 2; }
    RUNS="${WM1_RUNS:-$WATARI_DATA/run-g5-$([ -n "$IS_WRITE" ] && echo u38 || echo u39)}"
    LOCK="$WATARI_DATA/run/m1like.lock"
    mkdir -p "$WATARI_DATA/run" "$RUNS"
    mkdir "$LOCK" 2>/dev/null || { echo "ERROR: lock $LOCK exists (another bench run, or a stale lock: remove it by hand)" >&2; exit 2; }
    QPID=""
    trap '[ -n "$QPID" ] && kill -0 "$QPID" 2>/dev/null && kill -9 "$QPID" 2>/dev/null; rmdir "$LOCK" 2>/dev/null' EXIT
    trap 'exit 130' INT TERM
    RUN="$RUNS/$CASE-$(date -u +%Y%m%dT%H%M%SZ)"
    mkdir -p "$RUN"

    ARGS="wel2.usb=dma wel2.usb.gate=G5 wel2.usb.ctl=0 wel2.usb.powered=0x7"
    DISKS=(good); UCTL=""; EXTRA=(); STUBDEF=""; BOOTPATH="EFI/BOOT/BOOTAA64.EFI"; RD=""
    DONE_RE="Watari EL2: halted|G5STUB EBS done|halting|ASSERT \\[BdsDxe\\] BmBoot\\.c\\(1166\\)"
    case "$CASE" in
        g5-bootmgfw)    BOOTPATH="EFI/Microsoft/Boot/bootmgfw.efi" ;;
        g5-ebs)         STUBDEF="-DG5_EBS" ;;
        g5-ramdisk)     RD=1 ;;
        g5-toolate)     DISKS=(good good) ;;
        g5-apfs)        DISKS=(apfs) ;;
        g5-ntfs)        DISKS=(ntfs) ;;
        g5-badprimary)  DISKS=(badprimary) ;;
        g5-badbackup)   DISKS=(badbackup) ;;
        g5-twodisks)    DISKS=(good good) ;;
        g5-twoluns)     DISKS=(good good) ;;
        g5-nodisk)      DISKS=() ;;
        g5-hub-second|g5-hub-bill-second)  DISKS=(good good) ;;
        g5-refuse-gate) ARGS="wel2.usb=off" ;;
        g5-ctl1)        ARGS="${ARGS/wel2.usb.ctl=0/wel2.usb.ctl=1}"; UCTL=",wm1-usb-ctl1=on" ;;
        g5-cca)         ARGS="$ARGS wel2.usb.dmatype=noncoherent" ;;
        g5-write-coherent)    ARGS="$ARGS wel2.usb.dmatype=coherent" ;;
        g5-write-noncoherent) ARGS="$ARGS wel2.usb.dmatype=noncoherent" ;;
        g5-write-untagged)    DISKS=(ntfs) ;;   # no tag partition (it keeps a scratch partition, which must stay untouched)
    esac
    # the stand-in and the disks
    clang -target aarch64-unknown-windows -ffreestanding -fno-stack-protector -mno-stack-arg-probe -fno-builtin -O1 -Wall -Wno-unused-function $STUBDEF \
        -c "$HERE/usb-g5-stub.c" -o "$RUN/stub.obj" && lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib "/out:$RUN/stub.efi" "$RUN/stub.obj" ||
        { echo "ERROR: stand-in build" >&2; exit 2; }
    py "$HERE/usb-g5-disk.py" fat --out "$RUN/esp.fat" "$BOOTPATH=$RUN/stub.efi" || { echo "ERROR: ESP image" >&2; exit 2; }
    if [ "$CASE" = g5-toolate ]; then
        clang -target aarch64-unknown-windows -ffreestanding -fno-stack-protector -mno-stack-arg-probe -fno-builtin -O1 -Wall -Wno-unused-function -DG5_DISK2 \
            -c "$HERE/usb-g5-stub.c" -o "$RUN/stub2.obj" && lld-link /subsystem:efi_application /entry:efi_main /nodefaultlib "/out:$RUN/stub2.efi" "$RUN/stub2.obj" &&
        py "$HERE/usb-g5-disk.py" fat --out "$RUN/esp2.fat" "$BOOTPATH=$RUN/stub2.efi" &&
        cp "$RUN/stub.efi" "$RUN/stub-big.efi" && truncate -s 24M "$RUN/stub-big.efi" && rm "$RUN/esp.fat" &&   # slow to load: a window for the swap
        py "$HERE/usb-g5-disk.py" fat --out "$RUN/esp.fat" "$BOOTPATH=$RUN/stub-big.efi" || { echo "ERROR: second stand-in" >&2; exit 2; }
    fi
    USBDEV=(); : >"$RUN/disks.sha.before"
    i=0
    for k in ${DISKS[@]+"${DISKS[@]}"}; do
        i=$(( i + 1 ))
        py "$HERE/usb-g5-disk.py" disk --kind "$k" --fat "$RUN/$([ "$CASE" = g5-toolate ] && [ "$i" = 2 ] && echo esp2.fat || echo esp.fat)" --out "$RUN/disk$i.img" --seed $(( 0x57415240 + i )) >>"$RUN/disks.txt" || { echo "ERROR: disk $k" >&2; exit 2; }
        sha "$RUN/disk$i.img" >>"$RUN/disks.sha.before"
        [ -n "$IS_WRITE" ] && [ -n "${WM1_DISK:-}" ] && { cp "$WM1_DISK" "$RUN/disk$i.img" && sha "$RUN/disk$i.img" >"$RUN/disks.sha.before" || { echo "ERROR: WM1_DISK" >&2; exit 2; }; }
        USBDEV+=(-drive "if=none,id=d$i,file=$RUN/disk$i.img,format=raw")
        case "$CASE" in
            g5-twodisks) USBDEV+=(-device "usb-storage,drive=d$i,port=1.$i") ;;
            # scsi_version=2: EDK2 puts the LUN in CDB byte 1, which QEMU would refuse as RDPROTECT for LUN 1 on a newer device
            g5-twoluns)  USBDEV+=(-device "scsi-hd,bus=bot.0,scsi-id=0,lun=$(( i - 1 )),drive=d$i,scsi_version=2") ;;
            g5-late|g5-hub-late) ;;                                          # plugged in by hotplug()
            g5-hub-second) USBDEV+=(-device "usb-storage,drive=d$i,port=1.1.$i") ;;
            g5-hub-bill)        USBDEV+=(-device "usb-storage,drive=d$i,port=1.3.2") ;;
            g5-hub-bill-second) USBDEV+=(-device "usb-storage,drive=d$i,port=1.3.$(( 3 - i ))") ;;
            g5-hub|g5-hub-hid|g5-hub-off) USBDEV+=(-device "usb-storage,drive=d$i,port=1.1.1") ;;
            g5-toolate)  [ "$i" = 1 ] && USBDEV+=(-device usb-storage,id=u1,drive=d1,port=1) ;;
            *)           USBDEV+=(-device "usb-storage,drive=d$i,port=$i") ;;
        esac
    done
    # the hub and the BOT device must exist before what sits on them; usb-bot is plugged in by hand once its units exist
    [ "$CASE" = g5-twodisks ] && USBDEV=(-device usb-hub,port=1 "${USBDEV[@]}")
    if [ -n "$IS_WRITE" ] && [ "$CASE" != g5-write-untagged ]; then
        py "$VERIFY" snapshot "$RUN/disk1.img" --out "$RUN/snap.json" >"$RUN/snapshot.txt" || { echo "ERROR: snapshot" >&2; exit 2; }
    fi
    H2=1.1; case "$CASE" in g5-hub-bill*) H2=1.3 ;; esac       # the adapter as macOS lists it: hub, port 3 = second hub (stick on its port 2), port 4 = billboard
    case "$CASE" in g5-hub*) USBDEV=(-device usb-hub,port=1 -device "usb-hub,port=$H2" ${USBDEV[@]+"${USBDEV[@]}"}) ;; esac
    [ "$CASE" = g5-hub-hid ] && USBDEV+=(-device usb-kbd,port=1.1.2)
    case "$CASE" in g5-hub-bill*) USBDEV+=(-device watari-usb-billboard,port=1.4) ;; esac
    MON=(-monitor none)
    [ "$CASE" = g5-twoluns ] && { USBDEV=(-device usb-bot,id=bot,port=1 "${USBDEV[@]}"); MON=(-monitor stdio); }
    case "$CASE" in g5-late|g5-toolate|g5-hub-late) MON=(-monitor stdio) ;; esac
    LD=()
    if [ -n "$RD" ]; then
        # a 64 MiB FAT32 volume with the stand-in + the 4 KiB trailer, padded to 64 KiB (as el2/boot/run-winram-stub.sh), at 0x820000000
        py "$HERE/usb-g5-disk.py" fat --mib 64 --out "$RUN/rd.raw" "$BOOTPATH=$RUN/stub.efi" &&
        py "$ROOT/tools/m3a/winram_trailer.py" append "$RUN/rd.raw" "$RUN/winram.raw" &&
        py -c "import sys
d = open(sys.argv[1], 'rb').read(); n = (len(d) + 0xFFFF) & ~0xFFFF
open(sys.argv[1], 'wb').write(d[:-4096] + b'\\0' * (n - len(d)) + d[-4096:])" "$RUN/winram.raw" || { echo "ERROR: RAM disk image" >&2; exit 2; }
        ARGS="$ARGS wel2.ramdisk=0x820000000,0x4010000"
        LD=(-device "loader,file=$RUN/winram.raw,addr=0x820000000,force-raw=on")
    fi
    make -s -C "$ROOT/el2/boot" chain-usbg3 >"$RUN/build.log" 2>&1 || { echo "ERROR: layer build failed, see $RUN/build.log" >&2; exit 2; }
    KERNEL="$ROOT/el2/boot/build-usbg3-chain/wel2.bin"
    RAM_BASE=0x800000000
    GUEST=$(( RAM_BASE + 0x2000000 + 0x280000 ))
    "$HERE/dtb-fixup.sh" --out "$RUN" --ram-base "$RAM_BASE" --ram-size 0x40000000 --layer "$KERNEL" >"$RUN/dtb.path" 2>"$RUN/dtb.log" || { echo "ERROR: dtb-fixup failed, see $RUN/dtb.log" >&2; exit 2; }
    CMD=("$QEMU" -M "virt,virtualization=on,gic-version=3,m1-like=on,wm1-usb=on,wm1-trace=on$UCTL" -cpu watari-m1
         -accel "tcg,thread=single" -smp 1 -m 1G -nographic -no-reboot -nic none -dtb "$(cat "$RUN/dtb.path")" -kernel "$KERNEL"
         -append "wel2.guest=$(printf '0x%x' "$GUEST") wel2.cpuif=trap wel2.abi=fdt wel2.gfdt=build wel2.fb=layer ${ARGS}"
         ${USBDEV[@]+"${USBDEV[@]}"} ${EXTRA[@]+"${EXTRA[@]}"}
         -trace scsi_req_parsed -trace scsi_req_parsed_lba -trace usb_xhci_run -trace usb_xhci_stop -trace usb_xhci_reset -D "$RUN/trace.log"
         -global sysbus-xhci.slots=64
         -device "loader,file=$GUESTBIN,addr=$(printf '0x%x' "$GUEST"),force-raw=on" ${LD[@]+"${LD[@]}"}
         -serial "file:$RUN/uart.txt" "${MON[@]}")
    {
        echo "case=$CASE"; echo "layer_args=$ARGS"; echo "layer=$KERNEL"; echo "firmware=$GUESTBIN"
        echo "layer_sha256=$(sha "$KERNEL")"; echo "firmware_sha256=$(sha "$GUESTBIN")"
        echo "commit=$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
        echo "command=${CMD[*]}"
    } >"$RUN/meta.txt"
    : >"$RUN/uart.txt"; : >"$RUN/trace.log"
    case "$CASE" in
        g5-twoluns|g5-late|g5-toolate|g5-hub-late) "${CMD[@]}" < <(hotplug) >"$RUN/qemu.out" 2>"$RUN/qemu.err" & ;;
        *) "${CMD[@]}" >"$RUN/qemu.out" 2>"$RUN/qemu.err" & ;;
    esac
    QPID=$!
    TIMED_OUT=1
    for i in $(seq 1 "$TMO"); do
        kill -0 "$QPID" 2>/dev/null || { TIMED_OUT=0; break; }
        # after the last expected line leave 8 s: the guard's 1 s scan, any late write or a fall-through boot would show
        if grep -qaE "$DONE_RE" "$RUN/uart.txt" 2>/dev/null; then sleep 8; TIMED_OUT=0; break; fi
        sleep 1
    done
    if kill -0 "$QPID" 2>/dev/null; then
        kill "$QPID" 2>/dev/null
        for i in $(seq 1 50); do kill -0 "$QPID" 2>/dev/null || break; sleep 0.1; done
        kill -0 "$QPID" 2>/dev/null && kill -9 "$QPID" 2>/dev/null
    fi
    wait "$QPID" 2>/dev/null
    echo "qemu_rc=$?" >>"$RUN/meta.txt"
    : >"$RUN/qemu.done"; echo "timed_out=$TIMED_OUT" >>"$RUN/meta.txt"
    tr -d '\r' <"$RUN/uart.txt" >"$RUN/uart.tmp" && mv "$RUN/uart.tmp" "$RUN/uart.txt"
    : >"$RUN/disks.sha.after"
    for f in "$RUN"/disk[0-9].img; do [ -f "$f" ] && sha "$f" >>"$RUN/disks.sha.after"; done
}

# monitor commands of the cases that change the hardware while the firmware runs (stdin of QEMU)
wait_log() {
    local n
    for n in $(seq 1 $(( TMO * 50 ))); do
        grep -qaF -- "$1" "$RUN/uart.txt" 2>/dev/null && return 0
        [ -e "$RUN/qemu.done" ] && return 1
        sleep 0.02
    done
    return 1
}
hotplug() {
    case "$CASE" in
        g5-twoluns) echo "qom-set /machine/peripheral/bot attached true" ;;
        g5-late)    wait_log "Watari M1 firmware" && sleep 2 && echo "device_add usb-storage,id=u1,drive=d1,port=1" && echo "hotplug=attached" >>"$RUN/meta.txt" ;;
        g5-hub-late) wait_log "Watari M1 firmware" && sleep 2 && echo "device_add usb-storage,id=u1,drive=d1,port=1.1.1" && echo "hotplug=attached" >>"$RUN/meta.txt" ;;
        g5-toolate) wait_log "source approved USB disk" && { echo stop; echo "device_del u1"; echo "device_add usb-storage,id=u2,drive=d2,port=1"; echo cont; echo "hotplug=swapped" >>"$RUN/meta.txt"; } ;;
    esac
}

seed_of() { sed -n 's/^USBWT: scratch lba .* seed \(0x[0-9a-f]\{8\}\)$/\1/p' "$1/uart.txt" | head -1; }

if [ "$CASE" = g5-write-twice ] && [ -z "$JUDGE_ONLY" ]; then
    A="$(WM1_DISK= bash "$0" g5-write-coherent --timeout "$TMO")" || { echo "CASE $CASE FAIL first run: $A"; exit 1; }
    RA="$(echo "$A" | sed -n 's/^run: //p')"
    B="$(WM1_DISK="$RA/disk1.img" bash "$0" g5-write-coherent --timeout "$TMO")" || { echo "CASE $CASE FAIL second run: $B"; exit 1; }
    RB="$(echo "$B" | sed -n 's/^run: //p')"
    SA="$(seed_of "$RA")"; SB="$(seed_of "$RB")"
    [ -n "$SA" ] && [ -n "$SB" ] && [ "$SA" != "$SB" ] || { echo "CASE $CASE FAIL seeds '$SA' and '$SB'"; exit 1; }
    cmp -s "$RA/disk1.img" "$RB/disk1.img" && { echo "CASE $CASE FAIL the second run changed nothing"; exit 1; }
    echo "CASE $CASE PASS two runs on the same image, seeds $SA and $SB, both verified"
    echo "runs: $RA $RB"
    exit 0
fi

if [ "$CASE" = g5-write-corrupt ] && [ -z "$JUDGE_ONLY" ]; then
    RUNS="${WM1_RUNS:-$WATARI_DATA/run-g5-u38}"
    SRC=""
    for d in "$RUNS"/g5-write-coherent-*; do
        [ -d "$d" ] && bash "$0" judge g5-write-coherent "$d" >/dev/null 2>&1 && SRC="$d"
    done
    [ -n "$SRC" ] || { echo "CASE $CASE FAIL no passing g5-write-coherent run in $RUNS (run it first)"; exit 1; }
    OUT="$RUNS/$CASE-$(date -u +%Y%m%dT%H%M%SZ)"
    mkdir -p "$OUT"
    : >"$OUT/result.txt"
    for kind in none inside outside trace; do
        D="$OUT/$kind"
        cp -R "$SRC" "$D"
        py - "$D" "$kind" <<'PY' || { echo "CASE $CASE FAIL doctoring"; exit 1; }
import json, sys
d, kind = sys.argv[1], sys.argv[2]
s = json.load(open(d + "/snap.json"))
if kind in ("inside", "outside"):
    off = (s["start"] + 7) * 512 + 11 if kind == "inside" else (s["start"] - 1) * 512 + 11
    with open(d + "/disk1.img", "r+b") as f:
        f.seek(off); c = f.read(1)[0]; f.seek(off); f.write(bytes([c ^ 1]))
elif kind == "trace":
    with open(d + "/trace.log", "a") as f:
        f.write("scsi_req_parsed target 0 lun 0 tag 999999 command 42 dir 2 length 512\n")
        f.write("scsi_req_parsed_lba target 0 lun 0 tag 999999 command 42 lba %d\n" % (s["start"] - 1))
PY
        R="$(bash "$0" judge g5-write-coherent "$D" 2>&1 | head -1)"
        echo "$kind: $R" >>"$OUT/result.txt"
    done
    cat "$OUT/result.txt"
    echo "run: $OUT (from $SRC)"
    grep -q '^none: CASE g5-write-coherent PASS' "$OUT/result.txt" && grep -q '^inside: CASE g5-write-coherent FAIL write verifier' "$OUT/result.txt" &&
        grep -q '^outside: CASE g5-write-coherent FAIL write verifier' "$OUT/result.txt" && grep -q '^trace: CASE g5-write-coherent FAIL SCSI writes' "$OUT/result.txt" &&
        { echo "CASE $CASE PASS the judge catches a corrupted byte inside and outside the region and a WRITE outside it"; exit 0; }
    echo "CASE $CASE FAIL the judge missed a doctored copy"; exit 1
fi

if [ -n "$JUDGE_ONLY" ]; then RUN="$JUDGE_ONLY"; else run_qemu; fi

# ---- judge: reads only the run folder. Missing evidence is a FAIL. ----
LOG="$RUN/uart.txt"; ERR="$RUN/qemu.err"; TRACE="$RUN/trace.log"
for f in "$LOG" "$ERR" "$TRACE" "$RUN/meta.txt" "$RUN/disks.sha.before" "$RUN/disks.sha.after"; do [ -f "$f" ] || { echo "CASE $CASE FAIL missing $f"; exit 1; }; done
verdict() { echo "CASE $CASE $1 $2"; echo "run: $RUN"; [ "$1" = PASS ]; exit $?; }
has() { grep -aqF -- "$1" "$LOG"; }
need() { has "$1" || verdict FAIL "no '$1' line"; }
forbid() { has "$1" && verdict FAIL "unexpected '$1': $(grep -aF -- "$1" "$LOG" | head -1)"; return 0; }
lineof() { grep -anF -- "$1" "$LOG" | head -1 | cut -d: -f1; }
before() { local a b; a="$(lineof "$1")"; b="$(lineof "$2")"; [ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ] || verdict FAIL "'$1' is not before '$2'"; }
counter() { grep -a '^WM1-DWC3 xhci_reads=' "$ERR" | tail -1 | sed -n "s/.* $1=\([0-9]*\).*/\1/p"; }
ops() { sed -n 's/.*scsi_req_parsed .* command \([0-9]*\) .*/\1/p' "$TRACE" | sort -n | uniq -c | awk '{printf "%s(x%s) ", $2, $1}'; }
opnums() { sed -n 's/.*scsi_req_parsed .* command \([0-9]*\) .*/\1/p' "$TRACE" | sort -nu | tr '\n' ' '; }
has_read() { case " $(opnums)" in *" 40 "*) return 0 ;; *) return 1 ;; esac; }
# read-only opcodes (SPC/SBC): TUR 0, REQUEST SENSE 3, INQUIRY 18, MODE SENSE 26/90, READ FORMAT CAPACITIES 35, READ CAPACITY 37/158, READ 40/136, REPORT LUNS 160
read_only() { for o in $(opnums); do case "$o" in 0|3|18|26|35|37|40|90|136|158|160) ;; *) verdict FAIL "SCSI opcode $o (decimal) was sent: not in the read-only set" ;; esac; done; }
unchanged() { cmp -s "$RUN/disks.sha.before" "$RUN/disks.sha.after" || verdict FAIL "a disk file changed"; }
ndisks() { grep -c . "$RUN/disks.sha.before"; }

[ -n "$(counter usbcmd_writes)" ] || verdict FAIL "no 'WM1-DWC3 xhci_reads=' counter line in qemu.err"
has "unhandled guest data abort" && verdict FAIL "a guest abort"
forbid "Watari EL2: FATAL"
# What g5-toolate does NOT prove: that the boot-option filter would reject the second disk (no boot option is ever built for it here).
# g5-toolate only: pulling the boot disk while EDK2 loads from it can end in this stock ASSERT (a halt); any other ASSERT fails
STOCK_ASSERT='ASSERT [BdsDxe] BmBoot.c(1166):'
[ "$CASE" = g5-toolate ] && grep -aF 'ASSERT ' "$LOG" | grep -qvF -- "$STOCK_ASSERT" && verdict FAIL "another ASSERT: $(grep -aF 'ASSERT ' "$LOG" | head -1)"
[ "$CASE" = g5-toolate ] || forbid "ASSERT "
forbid "Synchronous Exception"
grep -qx 'timed_out=0' "$RUN/meta.txt" || verdict FAIL "timed out (last: $(tail -1 "$LOG"))"
# QEMU ends by the stand-in's reset (-no-reboot) or by our SIGTERM: status 0 both ways; anything else is a crash or a kill -9
grep -qx 'qemu_rc=0' "$RUN/meta.txt" || verdict FAIL "QEMU status: $(grep '^qemu_rc=' "$RUN/meta.txt" || echo missing)"

# issue 125: the DWC3 init order the firmware under test must say (G5_ORDER=g2 for a WATARI_M1_USB_ORDER=g2 build)
approved_run() {
    need "USB: g5 init order=${G5_ORDER:-u-boot}"
    # the model cannot tell the two orders apart in behaviour, only in the resets it counted: U-Boot = GCTL + PHY soft resets and no
    # DCTL.CSFTRST; g2 = DCTL.CSFTRST only
    if [ "${G5_ORDER:-u-boot}" = g2 ]; then
        [ "$(counter core_resets)" -gt 0 ] && [ "$(counter gctl_resets)" = 0 ] || verdict FAIL "not the g2 resets: core=$(counter core_resets) gctl=$(counter gctl_resets)"
    else
        [ "$(counter core_resets)" = 0 ] && [ "$(counter gctl_resets)" -gt 0 ] && [ "$(counter phy_resets)" -gt 0 ] ||
            verdict FAIL "not the u-boot resets: core=$(counter core_resets) gctl=$(counter gctl_resets) phy=$(counter phy_resets)"
    fi
    need "USB: dart verdict="
    need "USB: bypass set, xhci registered Success"
    need "USB: port power ports="
    forbid "port power FAIL"
    need "USB: disk approved"
    need "USB: ssdt installed"
    forbid "USB: disk REFUSED"
    before "USB: bypass set, xhci registered" "USB: disk approved"
    has_read || verdict FAIL "no READ(10) in the SCSI trace ($(ops))"
    [ "$(counter rs_set)" -gt 0 ] || verdict FAIL "rs_set=0: the controller never ran"
    [ "$(counter dma_fault)" = 0 ] || verdict FAIL "dma_fault=$(counter dma_fault)"
    [ "$(ndisks)" = 1 ] || verdict FAIL "expected one disk file"
}
CHG() { if cmp -s "$RUN/disks.sha.before" "$RUN/disks.sha.after"; then echo "disk unchanged"; else echo "DISK CHANGED"; fi; }

# every WRITE(10)/(16) of the trace inside [start, start+sectors), together covering it exactly once; other opcodes read-only
write_trace() {
    py - "$TRACE" "$RUN/snap.json" <<'PY'
import json, re, sys
s = json.load(open(sys.argv[2]))
start, end = s["start"], s["start"] + s["sectors"]
length, seen, n = {}, [], 0
READ_ONLY = {0, 3, 18, 26, 35, 37, 40, 90, 136, 158, 160}
for ln in open(sys.argv[1], errors="replace"):
    m = re.search(r"scsi_req_parsed target \d+ lun \d+ tag (\d+) command (\d+) dir \d+ length (\d+)", ln)
    if m:
        tag, op, size = map(int, m.groups())
        if op in (42, 138):
            length[tag] = size
            n += 1
        elif op not in READ_ONLY:
            sys.exit("opcode %d is neither a read nor WRITE(10)/(16)" % op)
        continue
    m = re.search(r"scsi_req_parsed_lba target \d+ lun \d+ tag (\d+) command (42|138) lba (\d+)", ln)
    if m:
        tag, lba = int(m.group(1)), int(m.group(3))
        size = length.pop(tag, 0)
        if size <= 0 or size % 512:
            sys.exit("WRITE at lba %d without a usable length" % lba)
        if lba < start or lba + size // 512 > end:
            sys.exit("WRITE lba %d + %d sectors is outside the region %d..%d" % (lba, size // 512, start, end - 1))
        seen.append((lba, size // 512))
if not n or length or n != len(seen):
    sys.exit("%d WRITE commands, %d with an LBA" % (n, len(seen)))
pos = start
for lba, c in sorted(seen):
    if lba != pos:
        sys.exit("the writes do not tile the region: gap or overlap at lba %d" % pos)
    pos += c
if pos != end:
    sys.exit("the writes stop at lba %d, the region ends at %d" % (pos, end))
print("%d WRITE commands, lba %d..%d" % (n, start, end - 1))
PY
}

case "$CASE" in
    g5-ctl1)
        approved_run
        grep -q 'wel2.usb.ctl=1 ' "$RUN/meta.txt" || verdict FAIL "not run with wel2.usb.ctl=1"
        need "dwc3=502280000"
        need "USB: ssdt installed (178 bytes, ctl 1,"
        need "BOOT: no RAM disk, source approved USB disk"
        need "G5STUB BOOTED source=usb"
        read_only; unchanged
        verdict PASS "controller 1: approved, ssdt of controller 1, stand-in from USB; SCSI $(ops); $(CHG)" ;;
    g5-cca)
        # the firmware under test is a _CCA=1 build: with a noncoherent layer it must refuse the SSDT and say so
        need "USB: ssdt FAIL _CCA 1 does not match"
        forbid "USB: ssdt installed"
        need "G5STUB BOOTED source=usb"
        read_only; unchanged
        verdict PASS "_CCA=1 against dma-type=noncoherent: no SSDT, stand-in from USB; $(CHG)" ;;
    g5-write-coherent|g5-write-noncoherent)
        need "USB: bypass set, xhci registered Success"
        need "USB: disk approved"
        forbid "USB: disk REFUSED"
        need "USBWT: write-test firmware, no operating system is booted"
        need "USBWT: PASS"
        need "USBWT: done, halting"
        forbid "USBWT: REFUSED"
        forbid "USBWT: FAIL"
        forbid "G5STUB"
        forbid "BOOT: "
        before "USB: disk approved" "USBWT: scratch lba"
        [ "$(counter dma_fault)" = 0 ] || verdict FAIL "dma_fault=$(counter dma_fault)"
        [ "$(ndisks)" = 1 ] || verdict FAIL "expected one disk file"
        grep -q "wel2.usb.dmatype=${CASE#g5-write-}\$\|wel2.usb.dmatype=${CASE#g5-write-} " "$RUN/meta.txt" || verdict FAIL "not run with dmatype ${CASE#g5-write-}"
        SHA="$(sed -n 's/^USBWT: expected sha256 \([0-9a-f]\{64\}\)$/\1/p' "$LOG" | head -1)"
        N="$(sed -n 's/^USBWT: verify on another machine: .*, sectors \([0-9]*\)$/\1/p' "$LOG" | head -1)"
        [ -n "$SHA" ] && [ -n "$N" ] || verdict FAIL "no expected sha256 / sector line"
        SEED="$(seed_of "$RUN")"
        [ -n "$SEED" ] || verdict FAIL "no seed line"
        W="$(py "$VERIFY" check "$RUN/disk1.img" --snapshot "$RUN/snap.json" --seed "$SEED" --expect-sha "$SHA" --sectors "$N" 2>&1)" ||
            verdict FAIL "write verifier: $(echo "$W" | grep -E 'MISMATCH|verify-write-test' | head -1)"
        cmp -s "$RUN/disks.sha.before" "$RUN/disks.sha.after" && verdict FAIL "the disk file did not change"
        T="$(write_trace 2>&1)" || verdict FAIL "SCSI writes: $T"
        verdict PASS "${CASE#g5-write-}: $N sectors, sha256 $SHA; verifier PASS; $T; seed $SEED; SCSI $(ops); $(grep -ao 'read stale.*' "$LOG" | head -1)" ;;
    g5-write-untagged)
        need "USB: bypass set, xhci registered Success"
        need "USB: disk REFUSED (disk refused by the classifier)"
        need "USBWT: REFUSED (the disk guard did not approve): nothing written"
        need "USBWT: done, halting"
        forbid "USB: disk approved"
        forbid "USBWT: scratch lba"
        forbid "USBWT: PASS"
        forbid "G5STUB"
        forbid "BOOT: "
        [ "$(ndisks)" = 1 ] || verdict FAIL "expected one disk file"
        [ "$(counter rs_set)" -gt 0 ] || verdict FAIL "rs_set=0: the controller never ran"
        has_read || verdict FAIL "no READ(10): the trace cannot prove the disk was looked at ($(ops))"
        read_only; unchanged
        verdict PASS "untagged disk refused; SCSI $(ops); no write opcode, disk byte-identical" ;;
    g5-boot|g5-bootmgfw)
        approved_run
        need "BOOT: no RAM disk, source approved USB disk"
        P='\EFI\BOOT\BOOTAA64.EFI'; [ "$CASE" = g5-bootmgfw ] && P='\EFI\Microsoft\Boot\bootmgfw.efi'
        grep -aiqF -- "G5STUB BOOTED source=usb file=$P" "$LOG" || verdict FAIL "the stand-in did not run from USB as $P: $(grep -a G5STUB "$LOG" | head -1)"
        before "source approved USB disk" "G5STUB BOOTED"
        read_only; unchanged
        verdict PASS "approved, ssdt installed, stand-in from USB; SCSI $(ops); $(CHG)" ;;
    g5-ebs)
        approved_run
        need "G5STUB BOOTED source=usb"
        need "G5STUB EBS done status=0x00000000"
        reg() { sed -n "s/^G5STUB $1 usbcmd=0x\([0-9a-f]*\) usbsts=0x\([0-9a-f]*\)$/\\$2/p" "$LOG" | head -1; }
        PC="$(reg pre-ebs 1)"; PS="$(reg pre-ebs 2)"; QC="$(reg post-ebs 1)"; QS="$(reg post-ebs 2)"
        [ -n "$PC" ] && [ -n "$PS" ] && [ -n "$QC" ] && [ -n "$QS" ] || verdict FAIL "no register lines"
        [ $(( 0x$PC & 1 )) = 1 ] && [ $(( 0x$PS & 1 )) = 0 ] || verdict FAIL "the controller was not running before ExitBootServices (usbcmd=$PC usbsts=$PS)"
        [ $(( 0x$QC & 1 )) = 0 ] && [ $(( 0x$QS & 1 )) = 1 ] || verdict FAIL "not halted after ExitBootServices (usbcmd=$QC usbsts=$QS)"
        LAST="$(grep -aoE 'usb_xhci_(run|stop|reset)' "$TRACE" | tail -1)"
        [ "$LAST" = usb_xhci_stop ] || [ "$LAST" = usb_xhci_reset ] || verdict FAIL "last xHCI run/stop event in the trace: ${LAST:-none}"
        read_only; unchanged
        verdict PASS "before usbcmd=$PC usbsts=$PS, after usbcmd=$QC usbsts=$QS (R/S=0 HCH=1), last trace event $LAST; $(CHG)" ;;
    g5-hub|g5-hub-late|g5-hub-bill)
        [ "$CASE" != g5-hub-late ] || grep -qx 'hotplug=attached' "$RUN/meta.txt" || verdict FAIL "the disk was never plugged in"
        need "USB: hubs allowed by this TEST build"
        approved_run
        need "BOOT: no RAM disk, source approved USB disk"
        grep -aiqF -- 'G5STUB BOOTED source=usb file=\EFI\BOOT\BOOTAA64.EFI' "$LOG" || verdict FAIL "the stand-in did not run from USB: $(grep -aE 'G5STUB|^BOOT:' "$LOG" | tail -1)"
        [ "$(grep -c 'usb-hub' "$RUN/meta.txt")" -ge 1 ] || verdict FAIL "no hub in the command line"
        read_only; unchanged
        verdict PASS "behind two hubs$([ "$CASE" = g5-hub-late ] && echo ', plugged in after the banner'): approved, stand-in from USB; SCSI $(ops); $(CHG)" ;;
    g5-hub-second|g5-hub-hid|g5-hub-off|g5-hub-bill-second)
        if [ "$CASE" = g5-hub-off ]; then forbid "USB: hubs allowed"; else need "USB: hubs allowed by this TEST build"; fi
        need "USB: bypass set, xhci registered Success"
        need "USB: disk REFUSED (more than one USB device)"
        [ "$CASE" != g5-hub-bill-second ] || need "(more than one USB device) hub=2 bill=1 disk=2 other=0"   # proves the firmware saw the billboard
        need "BOOT: no RAM disk and no approved USB disk: not booting from USB, halting"
        forbid "USB: disk approved"
        forbid "USB: ssdt installed"
        forbid "G5STUB"
        has_read || verdict FAIL "no READ(10): the trace cannot prove the disk was looked at ($(ops))"
        read_only; unchanged
        verdict PASS "refused (more than one USB device); SCSI $(ops); no write opcode, disks byte-identical" ;;
    g5-ramdisk)
        need "BOOT: source RAM disk"
        need "G5STUB BOOTED source=ramdisk"
        forbid "G5STUB BOOTED source=usb"
        before "BOOT: source RAM disk" "G5STUB BOOTED"
        need "USB: bypass set, xhci registered Success"
        need "USB: disk approved"
        forbid "USB: disk REFUSED"
        need "USB: ssdt installed"
        read_only; unchanged
        verdict PASS "stand-in from the RAM disk; the guard still approved the USB disk, ssdt installed; SCSI $(ops); $(CHG)" ;;
    g5-late)
        grep -qx 'hotplug=attached' "$RUN/meta.txt" || verdict FAIL "the disk was never plugged in"
        approved_run
        before "Watari M1 firmware" "UsbEnumeratePort: new device connected"
        need "BOOT: no RAM disk, source approved USB disk"
        grep -aiqF -- 'G5STUB BOOTED source=usb file=\EFI\BOOT\BOOTAA64.EFI' "$LOG" || verdict FAIL "the stand-in did not run from USB: $(grep -aE 'G5STUB|^BOOT:' "$LOG" | tail -1)"
        read_only; unchanged
        verdict PASS "disk plugged in after the banner: approved, stand-in from USB; SCSI $(ops); $(CHG)" ;;
    g5-toolate)
        grep -qx 'hotplug=swapped' "$RUN/meta.txt" || verdict FAIL "the disk was never swapped"
        need "USB: disk approved"
        need "BOOT: no RAM disk, source approved USB disk"
        grep -aqi 'error' "$RUN/qemu.out" && verdict FAIL "monitor error: $(grep -ai error "$RUN/qemu.out" | head -1)"
        last() { grep -anF -- "$1" "$LOG" | tail -1 | cut -d: -f1; }
        D="$(lineof "source approved USB disk")"; N="$(last "UsbEnumeratePort: new device connected")"; C="$(last "UsbMassGuardClassify: ")"
        [ -n "$D" ] && [ -n "$N" ] && [ -n "$C" ] && [ "$N" -gt "$D" ] && [ "$C" -gt "$N" ] ||
            verdict FAIL "the second disk was not enumerated and classified after the decision: nothing shown"
        forbid "SECOND-DISK"
        [ "$(ndisks)" = 2 ] || verdict FAIL "expected two disk files"
        has_read || verdict FAIL "no READ(10): $(ops)"
        read_only; unchanged
        if has "G5STUB BOOTED source=usb"; then O="the first disk's stand-in, already loading, ran"
        elif has "BOOT: the approved USB disk failed to boot; no fallback"; then O="halted: the approved disk was gone"
        elif has "$STOCK_ASSERT"; then O="halted in a stock EDK2 ASSERT (BmBoot.c): the approved disk was pulled during the load"
        else verdict FAIL "no outcome line"; fi
        verdict PASS "swap after the decision: $O; the second disk was classified, never booted, no write opcode, both disks byte-identical" ;;
    g5-apfs|g5-ntfs|g5-badprimary|g5-badbackup|g5-twodisks|g5-twoluns|g5-nodisk)
        need "USB: bypass set, xhci registered Success"
        need "USB: ssdt waiting for a disk approval"        # proves the ssdt driver's log lines reach this log
        need "USB: disk REFUSED ("
        need "BOOT: no RAM disk and no approved USB disk: not booting from USB, halting"
        forbid "USB: disk approved"
        forbid "USB: ssdt installed"
        forbid "G5STUB"
        [ "$(counter rs_set)" -gt 0 ] || verdict FAIL "rs_set=0: the controller never ran, the refusal proves nothing"
        grep -aq usb_xhci_run "$TRACE" || verdict FAIL "no usb_xhci_run in the trace: the trace mechanism is not proven live"
        read_only; unchanged
        case "$CASE" in
            g5-nodisk) [ "$(ndisks)" = 0 ] || verdict FAIL "a disk file exists"
                       [ -z "$(opnums)" ] || verdict FAIL "SCSI commands without a disk: $(ops)"
                       need "USB: disk REFUSED (no USB disk)" ;;
            g5-twodisks) [ "$(ndisks)" = 2 ] || verdict FAIL "expected two disk files"
                       has_read || verdict FAIL "no READ(10): $(ops)"
                       need "USB: disk REFUSED (more than one USB device)" ;;
            g5-twoluns) [ "$(ndisks)" = 2 ] || verdict FAIL "expected two disk files"
                       has_read || verdict FAIL "no READ(10): $(ops)"
                       [ "$(grep -ac 'UsbMassGuardClassify: DiskApproved' "$LOG")" -ge 2 ] || verdict FAIL "two units were not both approved by the classifier"
                       need "USB: disk REFUSED (more than one unit)" ;;
            *) [ "$(ndisks)" = 1 ] || verdict FAIL "expected one disk file"
               has_read || verdict FAIL "no READ(10): the trace cannot prove the disk was looked at ($(ops))"
               need "USB: disk REFUSED (disk refused by the classifier)" ;;
        esac
        verdict PASS "$(grep -ao 'USB: disk REFUSED.*' "$LOG" | head -1), halted; SCSI ${CASE#g5-}: $(ops); no write opcode, disks byte-identical, no ssdt" ;;
    g5-refuse-gate)
        need "BOOT: no RAM disk and no approved USB disk: not booting from USB, halting"
        need "USB: g5 nothing to do"
        forbid "xhci registered"
        forbid "USB: disk approved"
        forbid "USB: ssdt installed"
        forbid "G5STUB"
        [ "$(ndisks)" = 1 ] || verdict FAIL "expected one disk file (something must be there to be left alone)"
        [ "$(counter usbcmd_writes)" = 0 ] && [ "$(counter rs_set)" = 0 ] && [ "$(counter dwc3_writes)" = 0 ] && [ "$(counter xhci_writes)" = 0 ] ||
            verdict FAIL "the controller was touched: usbcmd_writes=$(counter usbcmd_writes) rs_set=$(counter rs_set) dwc3_writes=$(counter dwc3_writes) xhci_writes=$(counter xhci_writes)"
        grep -aq usb_xhci_reset "$TRACE" || verdict FAIL "no usb_xhci_reset in the trace: the trace mechanism is not proven live"
        [ -z "$(opnums)" ] || verdict FAIL "SCSI commands: $(ops)"
        unchanged
        verdict PASS "wel2.usb=off: no xHCI, no controller write, no SCSI command, halted" ;;
esac
verdict FAIL "no judge"
