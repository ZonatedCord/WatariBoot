#!/bin/bash
# SPDX-License-Identifier: MIT
# Every QEMU test of the layer, in the three modes of the virtual CPU interface (HW list registers,
# TRAP_EMULATE and, T6g, trap-notc = TRAP_EMULATE without ICH_HCR_EL2.TC), plus the host tests. The runs share build/, so they run one after another.
#   ./run-all.sh            all (run-m1-4.sh needs the external data disk and the EDK2 kernel build)
#   SKIP_M14=1 ./run-all.sh without the EDK2 chain tests (run-m1-4, run-m1-8 and run-m1-9)
#   run-m1-6.sh (hybrid QEMU machine with the Watari AIC, #42) runs only if our QEMU binary exists
#   (QEMU_WATARI=path, default /private/tmp/watari-qemu/build/qemu-system-aarch64)
cd "$(dirname "$0")"
fail=0
run() {   # name, env assignments..., script
    local name="$1"; shift
    env "$@" >/tmp/wel2-run-all.$$ 2>&1
    case $? in
        0) echo "PASS  $name" ;;
        77) echo "SKIP  $name" ;;
        *) echo "FAIL  $name"; tail -15 /tmp/wel2-run-all.$$; fail=1 ;;
    esac
}
make -s -C .. test >/tmp/wel2-run-all.$$ 2>&1 && echo "PASS  host tests (make -C el2 test)" || { echo "FAIL  host tests"; tail -20 /tmp/wel2-run-all.$$; fail=1; }
for mode in hw trap trap-notc; do
    for t in run-qemu run-m1 run-m1-2 run-m1-3 run-m1-5 run-m1guest; do
        run "$t [$mode]" CPUIF=$mode ./$t.sh
    done
    run "run-m1-5 [$mode, noeoi]" CPUIF=$mode NOEOI=1 ./run-m1-5.sh
    # T16b: the same test guest with the vGIC windows moved to the M1 addresses (all accesses trap to the model; QEMU's GIC hidden).
    run "run-m1guest [$mode, wel2.vgicipa=m1]" CPUIF=$mode WEL2_ARGS="wel2.vgicipa=m1 ${WEL2_ARGS:-}" ./run-m1guest.sh
    # T16d: -smp 8 with the M1's eight MPIDRs for the guest (E 0x0..0x3, P 0x10100..0x10103): PSCI CPU_ON of seven cores, SGIs across the clusters (G9).
    run "run-m1guest [$mode, -smp 8, wel2.vmpidr=m1]" CPUIF=$mode SMP=8 WEL2_ARGS="wel2.vmpidr=m1 ${WEL2_ARGS:-}" ./run-m1guest.sh
    [ "${SKIP_M14:-0}" = 1 ] || run "run-m1-4 [$mode]" CPUIF=$mode ./run-m1-4.sh
    # T12b/E10: the production EDK2 build (hypercall console) on the layer's guest FDT; needs tools/build-edk2-m1.sh (not --bench).
    [ "${SKIP_M14:-0}" = 1 ] || run "run-m1-8 (EDK2 on the M1-shaped FDT, hypercall console) [$mode]" CPUIF=$mode ./run-m1-8.sh
    # T12c/E11+E12: GOP on the layer's framebuffer node + boot manager + self-test (PASS line, ten ticks, PSCI reset, pixels of the fake panel).
    # Reduced matrix per mode (about 70 s per case with both phases): one case per format and per fb mode on the diagonal; the full
    # matrix (all six cases) runs once below. Needs tools/build-edk2-m1.sh (production build).
    [ "${SKIP_M14:-0}" = 1 ] || run "run-m1-9 (GOP + self-test, band x2r10g10b10 and guest x8r8g8b8) [$mode]" CPUIF=$mode CASES="band-x2r10 guest-x8r8" ./run-m1-9.sh
    # Optional (#42): needs our QEMU build (tools/qemu-watari/build.sh); SKIP when the binary is not there.
    [ -x "${QEMU_WATARI:-/private/tmp/watari-qemu/build/qemu-system-aarch64}" ] &&
        run "run-m1-6 (hybrid AIC machine) [$mode]" CPUIF=$mode QEMU="${QEMU_WATARI:-/private/tmp/watari-qemu/build/qemu-system-aarch64}" ./run-m1-6.sh
done
# T6g: the ladder, the ID registers with and without TID3, and the negative control of G5b (one run each, not per mode)
run "run-step (wel2.step=1, 2, 3)" ./run-step.sh
run "run-hold (wel2.hold=1 keeps the final state, no reset)" ./run-hold.sh
run "run-tid3 (ID registers with and without TID3)" ./run-tid3.sh
run "run-gfdt (guest FDT hand-off, wel2.abi=fdt, wel2.split=3)" SPLIT=3 ./run-gfdt.sh
run "run-ramdisk-fdt (T21: wel2.ramdisk= guest FDT node, /memory cut-out, refusals)" ./run-ramdisk-fdt.sh
run "run-pmlog (T16j: wel2.pmlog= ring contents, guest FDT node, reset survival, FATAL, refusal)" ./run-pmlog.sh
run "run-fb (E9: wel2.fb=band|guest, fake panel in both formats, G12, pmemsave pixels)" ./run-fb.sh
[ "${SKIP_M14:-0}" = 1 ] || run "run-m1-8 (-m 6G, EDK2 image above 4 GB, RISKS R-E4)" HIGH=1 ./run-m1-8.sh
[ "${SKIP_M14:-0}" = 1 ] || run "run-m1-9 (full matrix: band/guest x both formats, unknown format, no framebuffer node)" ./run-m1-9.sh
run "run-storm (P-6: a storming SPI trips the pirq-guard, re-arms after the cool-down; guard=off control)" ./run-storm.sh
run "run-g5b-negative (TC bit disagrees with the mode)" ./run-g5b-negative.sh
rm -f /tmp/wel2-run-all.$$
exit $fail
