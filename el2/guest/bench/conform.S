// SPDX-License-Identifier: MIT
//
// conform.S: the conformance payload of the M1-like bench (TEST-STRATEGY 3, level L1). A bare EL2 program, no layer: it
// reads what the QEMU model (patches 0004-0008) shows to software and prints one line per fact on the S5L UART,
//
//     WM1-CONF <HF-id> <name>=<16 hex digits>
//
// which tools/m1bench/conform_check.py compares with the golden values of the ledger (tools/m1bench/conform-golden.txt).
// It is written from the ledger rows only. It runs on core 0; the other seven cores are released through the spin table
// (the same path the layer uses: HF-38) and each prints its own MIDR_EL1 and MPIDR_EL1.
//
// Image: an arm64 Image header (so that QEMU -kernel loads it at ram-base + 0x80000 and passes the FDT in x0), then code.
// The end of the run is a watchdog reset (HF-37, hypothesis about the register layout) and a `wfe` loop as a fallback.

    .equ UART,       0x235200000
    .equ AIC,        0x23b100000
    .equ WDT,        0x23d2b0000
    .equ UTRSTAT,    0x10
    .equ UTXH,       0x20

    .section .text.boot, "ax"
    .globl  _start
_start:
    b       start                   // code0
    .long   0                       // code1
    .quad   0x80000                 // text_offset
    .quad   0x10000                 // image_size (the file is far smaller; the stacks live above it)
    .quad   0xa                     // flags: little endian, 4K pages, 2 MiB aligned placement hint
    .quad   0
    .quad   0
    .quad   0
    .long   0x644d5241              // magic "ARM\x64"
    .long   0

start:
    adr     x0, vectors
    msr     vbar_el2, x0
    movz    x9, #0x2, lsl #32       // UART base 0x235200000
    movk    x9, #0x3520, lsl #16
    adr     x0, _start
    add     sp, x0, #0x10000        // the stack lives in free RAM above the image
    mov     x20, xzr                // x20: ESR of the last UNDEF, x21 scratch for the vector

    adr     x0, s_banner
    bl      puts

    // ---- HF-01, HF-02: identity of core 0 (the other cores print their own below)
    adr     x0, s_core0_midr
    bl      puts
    mrs     x0, midr_el1
    bl      puthex
    bl      nl
    adr     x0, s_core0_mpidr
    bl      puts
    mrs     x0, mpidr_el1
    bl      puthex
    bl      nl

    // ---- HF-03, HF-04: ID registers
    adr     x0, s_mmfr0
    bl      puts
    mrs     x0, id_aa64mmfr0_el1
    bl      puthex
    bl      nl
    adr     x0, s_mmfr1
    bl      puts
    mrs     x0, id_aa64mmfr1_el1
    bl      puthex
    bl      nl
    adr     x0, s_pfr0
    bl      puts
    mrs     x0, id_aa64pfr0_el1
    bl      puthex
    bl      nl
    adr     x0, s_dfr0
    bl      puts
    mrs     x0, id_aa64dfr0_el1
    bl      puthex
    bl      nl
    // ---- HF-11: ID_AA64PFR0_EL1.EL3 (bits 15:12) = 0, no EL3
    adr     x0, s_el3
    bl      puts
    mrs     x0, id_aa64pfr0_el1
    ubfx    x0, x0, #12, #4
    bl      puthex
    bl      nl

    // ---- HF-05: PMCR_EL0 at EL2 must take an UNDEF with ESR 0x02000000
    adr     x0, s_pmcr
    bl      puts
    mov     x20, xzr
    mrs     x1, pmcr_el0
    mov     x0, x20
    bl      puthex
    bl      nl
    // an Apple-space register that no row defines UNDEFs too (the default of the sysreg bank)
    adr     x0, s_unk
    bl      puts
    mov     x20, xzr
    mrs     x1, s3_5_c15_c9_7
    mov     x0, x20
    bl      puthex
    bl      nl

    // ---- HF-06: MDCR_EL2.TPM (bit 6) and TPMCR (bit 5) are RES0: 0xe60 reads back 0xe00
    mrs     x22, mdcr_el2
    mov     x1, #0xe60
    msr     mdcr_el2, x1
    isb
    adr     x0, s_mdcr
    bl      puts
    mrs     x0, mdcr_el2
    bl      puthex
    bl      nl
    msr     mdcr_el2, x22

    // ---- HF-07: ICH_VTR_EL2
    adr     x0, s_ichvtr
    bl      puts
    mrs     x0, ich_vtr_el2
    bl      puthex
    bl      nl

    // ---- HF-08: HCR_EL2.E2H (bit 34) cannot be cleared
    mrs     x22, hcr_el2
    mov     x1, #(1 << 31)          // RW only, E2H = 0
    msr     hcr_el2, x1
    isb
    mrs     x23, hcr_el2
    ubfx    x23, x23, #34, #1
    msr     hcr_el2, x22
    adr     x0, s_e2h
    bl      puts
    mov     x0, x23
    bl      puthex
    bl      nl

    // ---- HF-10: CNTFRQ_EL0
    adr     x0, s_cntfrq
    bl      puts
    mrs     x0, cntfrq_el0
    bl      puthex
    bl      nl

    // ---- HF-16: VM_TMR_FIQ_ENA_EL2 (S3_5_C15_C1_3) keeps its two gate bits
    mov     x1, #3
    msr     s3_5_c15_c1_3, x1
    adr     x0, s_vmtmr
    bl      puts
    mrs     x0, s3_5_c15_c1_3
    bl      puthex
    bl      nl
    msr     s3_5_c15_c1_3, xzr

    // ---- HF-12: the AIC answers at its real address (INFO) and WHOAMI of core 0 is 0
    movz    x8, #0x2, lsl #32       // AIC base 0x23b100000
    movk    x8, #0x3b10, lsl #16
    adr     x0, s_aicinfo
    bl      puts
    ldr     w0, [x8, #4]
    bl      puthex
    bl      nl
    adr     x0, s_aicwho
    bl      puts
    ldr     w0, [x8, #0x2000]
    bl      puthex
    bl      nl

    // ---- HF-13: SW_SET of source 5 targeted at core 0 shows once in EVENT, then not again (reading masks it)
    mov     w1, #1
    str     w1, [x8, #(0x3000 + 4 * 5)]     // TARGET_CPU[5] = core 0
    add     x13, x8, #4, lsl #12            // AIC + 0x4000
    mov     w1, #(1 << 5)
    str     w1, [x13, #0x180]               // MASK_CLR bit 5
    str     w1, [x13, #0x000]               // SW_SET bit 5
    adr     x0, s_ev1
    bl      puts
    ldr     w0, [x8, #0x2004]
    bl      puthex
    bl      nl
    adr     x0, s_ev2
    bl      puts
    ldr     w0, [x8, #0x2004]
    bl      puthex
    bl      nl
    mov     w1, #(1 << 5)
    str     w1, [x13, #0x080]               // SW_CLR bit 5

    // ---- HF-38, HF-02, HF-01: release cores 1..7 through the spin table and let each print its identity
    adr     x0, _start
    sub     x26, x0, #0x80000
    add     x26, x26, #0x1000               // SPIN_BASE = ram-base + 0x1000
    adr     x27, secondary_entry
    adr     x25, done_flag
    mov     x24, #1
1:  str     xzr, [x25]
    str     x27, [x26, x24, lsl #3]         // slot(idx) = entry
    dsb     sy
    sev
    mov     x19, #0x1000000                 // bounded wait for the core to report
2:  ldr     x1, [x25]
    cmp     x1, x24
    b.eq    3f
    subs    x19, x19, #1
    b.ne    2b
    adr     x0, s_timeout
    bl      puts
    mov     x0, x24
    bl      puthex
    bl      nl
3:  add     x24, x24, #1
    cmp     x24, #8
    b.lt    1b

    adr     x0, s_end
    bl      puts

    // ---- end: watchdog reset (hypothesis about the layout), fallback wfe loop
    movz    x1, #0x2, lsl #32
    movk    x1, #0x3d2b, lsl #16
    str     wzr, [x1, #0x14]                // ALARM = 0
    mov     w2, #4
    str     w2, [x1, #0x1c]                 // CTL.enable: COUNT >= ALARM, reset now
4:  wfe
    b       4b

// ---- secondary core: print MIDR and MPIDR with its index, report, park again
secondary_entry:
    movz    x9, #0x2, lsl #32
    movk    x9, #0x3520, lsl #16
    mrs     x10, mpidr_el1
    ubfx    x11, x10, #0, #8
    ubfx    x12, x10, #8, #8
    cbz     x12, 1f
    add     x11, x11, #4                    // index
1:  adr     x0, _start
    add     x0, x0, #0x10000
    lsl     x1, x11, #12
    add     sp, x0, x1                      // own stack page
    adr     x0, vectors
    msr     vbar_el2, x0
    adr     x0, s_corep_midr
    bl      puts
    add     w0, w11, #'0'
    bl      putc
    adr     x0, s_midr_suffix
    bl      puts
    mrs     x0, midr_el1
    bl      puthex
    bl      nl
    adr     x0, s_corep_mpidr
    bl      puts
    add     w0, w11, #'0'
    bl      putc
    adr     x0, s_mpidr_suffix
    bl      puts
    mov     x0, x10
    bl      puthex
    bl      nl
    adr     x5, done_flag
    dsb     sy
    str     x11, [x5]
    dsb     sy
    sev
5:  wfe
    b       5b

// ---- UART helpers: x9 = UART base. The model's transmitter is always ready (HF-36).
putc:                                       // w0 = char
    ldr     w1, [x9, #UTRSTAT]
    tbz     w1, #1, putc
    strb    w0, [x9, #UTXH]
    ret

puts:                                       // x0 = NUL terminated string
    mov     x2, x30
    mov     x3, x0
1:  ldrb    w0, [x3], #1
    cbz     w0, 2f
    bl      putc
    b       1b
2:  ret     x2

puthex:                                     // x0 = value, 16 hex digits
    mov     x2, x30
    mov     x3, x0
    mov     x4, #60
1:  lsr     x5, x3, x4
    and     x5, x5, #0xf
    cmp     x5, #10
    add     w0, w5, #'0'
    add     w6, w5, #('a' - 10)
    csel    w0, w0, w6, lo
    bl      putc
    subs    x4, x4, #4
    b.ge    1b
    ret     x2

nl:
    mov     x2, x30
    mov     w0, #'\n'
    bl      putc
    ret     x2

// ---- exception vectors: a synchronous exception from the current EL (SPx) records ESR and skips the instruction
    .balign 2048
vectors:
    .rept   4
    b       .
    .balign 128
    .endr
    // current EL, SPx: sync at +0x200
    b       sync_spx
    .balign 128
    .rept   15
    b       .
    .balign 128
    .endr
sync_spx:
    mrs     x20, esr_el2
    mrs     x21, elr_el2
    add     x21, x21, #4
    msr     elr_el2, x21
    eret

    .balign 8
done_flag:
    .quad   0

    .balign 8
s_banner:       .asciz "WM1-CONF BEGIN\n"
s_core0_midr:   .asciz "WM1-CONF HF-01 core0.midr="
s_core0_mpidr:  .asciz "WM1-CONF HF-02 core0.mpidr="
s_mmfr0:        .asciz "WM1-CONF HF-03 mmfr0="
s_mmfr1:        .asciz "WM1-CONF HF-03 mmfr1="
s_pfr0:         .asciz "WM1-CONF HF-03 pfr0="
s_dfr0:         .asciz "WM1-CONF HF-04 dfr0="
s_el3:          .asciz "WM1-CONF HF-11 el3="
s_pmcr:         .asciz "WM1-CONF HF-05 pmcr_esr="
s_unk:          .asciz "WM1-CONF HF-05 unknown_esr="
s_mdcr:         .asciz "WM1-CONF HF-06 mdcr_after="
s_ichvtr:       .asciz "WM1-CONF HF-07 ich_vtr="
s_e2h:          .asciz "WM1-CONF HF-08 e2h_after_clear="
s_cntfrq:       .asciz "WM1-CONF HF-10 cntfrq="
s_vmtmr:        .asciz "WM1-CONF HF-16 vm_tmr_fiq_ena="
s_aicinfo:      .asciz "WM1-CONF HF-12 aic_info="
s_aicwho:       .asciz "WM1-CONF HF-12 aic_whoami="
s_ev1:          .asciz "WM1-CONF HF-13 event1="
s_ev2:          .asciz "WM1-CONF HF-13 event2="
s_timeout:      .asciz "WM1-CONF TIMEOUT core="
s_corep_midr:   .asciz "WM1-CONF HF-01 core"
s_corep_mpidr:  .asciz "WM1-CONF HF-02 core"
s_midr_suffix:  .asciz ".midr="
s_mpidr_suffix: .asciz ".mpidr="
s_end:          .asciz "WM1-CONF END\n"

