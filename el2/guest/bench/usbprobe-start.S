// SPDX-License-Identifier: MIT
//
// usbprobe-start.S: the entry of the USB probe (usbprobe.c). A bare EL2 program like conform.S: an arm64 Image header (so
// that QEMU -kernel loads it at ram-base + 0x80000 and passes the FDT in x0), a stack in free RAM, a vector table whose only
// job is to report a synchronous abort (a wrong address, or the model absent because wm1-usb=on was not given) and end the run.

    .equ RAM,        0x800000000

    .section .text.boot, "ax"
    .globl  _start
_start:
    b       start                   // code0
    .long   0                       // code1
    .quad   0x80000                 // text_offset
    .quad   0x10000                 // image_size (the file is far smaller; the stack lives above it)
    .quad   0xa                     // flags: little endian, 4K pages, 2 MiB aligned placement hint
    .quad   0
    .quad   0
    .quad   0
    .long   0x644d5241              // magic "ARM\x64"
    .long   0

start:
    adr     x0, vectors
    msr     vbar_el2, x0
    movz    x1, #0x8, lsl #32       // RAM + 0x3000000: above the DMA buffer (0x1000000) and the DART tables (0x2000000)
    movk    x1, #0x0300, lsl #16
    mov     sp, x1
    bl      probe_main
1:  wfe
    b       1b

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
    mrs     x0, esr_el2
    mrs     x1, elr_el2
    bl      sync_abort
2:  wfe
    b       2b
