// SPDX-License-Identifier: MIT
//
// park.S: the parking stub of the secondary cores of the M1-like bench (TASKS 2.1, ledger HF-38).
//
// m1n1 leaves the secondaries in a spin loop at EL2, MMU and caches off, released through the
// cpu-release-addr of the device tree plus SEV (HF-38). This stub is that loop. It does not parse
// the FDT: it derives its core index from MPIDR_EL1 (HF-02: cores 0-3 have Aff1 = 0 and Aff0 = idx,
// cores 4-7 have Aff1 = 1 and Aff0 = idx - 4), and polls its own 8-byte slot of the spin table:
//
//     slot(idx) = SPIN_BASE + 8 * idx,   SPIN_BASE = (address of this stub) - 0x1000
//
// The bench loads this stub at PARK = ram-base + 0x2000, so SPIN_BASE = ram-base + 0x1000, the same
// constant that dtb-fixup.sh writes into cpu-release-addr (cpu-release-addr(n) = SPIN_BASE + 8 n).
// A slot is zero until the layer releases the core; then the core jumps to the address in the slot.
//
// The slots are zero because RAM is zero-initialised at power-on; the bench runs with -no-reboot, so a guest reset
// ends the QEMU process and never restarts a core over a stale slot.
//
// Entered with the MMU and caches off at EL2, as m1n1 leaves a secondary. Core 0 does not run it.

    .text
    .globl  _park
    .type   _park, %function
_park:
    mrs     x0, mpidr_el1
    ubfx    x1, x0, #0, #8          // Aff0
    ubfx    x2, x0, #8, #8          // Aff1
    cbz     x2, 1f
    add     x1, x1, #4              // cores 4-7: Aff1 = 1, index = 4 + Aff0
1:  adr     x3, _park
    sub     x3, x3, #0x1000         // SPIN_BASE
    add     x3, x3, x1, lsl #3      // this core's slot
2:  ldr     x4, [x3]                // load first: a release that happened before this core got here must not be missed
    cbnz    x4, 3f
    wfe                             // woken by the SEV that follows the layer's slot write
    b       2b
3:  mov     x0, xzr                 // the released entry gets no argument, like m1n1's spin table
    mov     x1, xzr
    mov     x2, xzr
    mov     x3, xzr
    br      x4
    .size   _park, . - _park
