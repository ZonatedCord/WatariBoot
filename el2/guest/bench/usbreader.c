// SPDX-License-Identifier: MIT
//
// usbreader.c: the EL1 guest of the watari-usb G1b bench (docs/design/watari-usb/TEST-STRATEGY.md U1, U2, U9 on the M1-like machine).
// Not part of the product: a bare guest, started by the layer (wel2.guest=), that touches the USB windows the way the EDK2 reader
// WatariUsbProbeDxe does, with the same pure core (edk2-apple/WatariM1Pkg/Drivers/WatariUsbProbeDxe/WatariUsbProbeCore.c,
// BSD-2-Clause-Patent, compiled in here) and prints its lines through the layer's WEL2_LOG hypercall.
//
// Build variants (el2/guest/bench/build-usbreader.sh, -DUSB_TEST=n), each expecting one layer reaction:
//   0 read      read the three windows of controller 0 with the core (DART verdict, DWC3 id/GCTL); print; PSCI SYSTEM_RESET.
//               Needs wel2.usb=probe wel2.usb.powered=0x7 and the model (-M ...,m1-like=on,wm1-usb=on).
//   1 write-dart0   after the reads, ONE 32-bit write to DART0 + 0x100 (TCR 0): the layer must halt with its fatal dump
//               (stage-2 permission fault, "unhandled guest data abort", IPA = 0x3_82f0_0100). The line "USB-READER write-dart0 SURVIVED"
//               means the window was writable: a FAIL.
//   2 write-dwc3    ... to DWC3 + 0xc110 (GCTL): the same halt, IPA = 0x3_8228_c110.
//   3 beyond    a read of DWC3 + 0x10000 (the first byte after the 4 granules): translation fault, the same halt.
//   4 neighbour a read of the PHY pipehandler window 0x3_82a8_4000, never mapped: the same halt.
//   5 ctl1      a read of controller 1's DWC3 (0x5_0228_0000): not mapped under wel2.usb.ctl=0: the same halt.
//   6 window-only  read only what the mask maps (DART1 skipped when bit 2 is clear): prints the core's lines with Present as given by
//               the PRESENT_MASK macro (default 7): used with wel2.usb.powered=0x3 to prove the unmapped DART is not read.
// One line "USB-READER <variant> DONE" ends variants 0 and 6; the others never reach their end when the layer works.
// Position independent, no libc, no relocations (as the other guests): no initialised pointer tables.

#include "guest.h"
#include "WatariUsbProbeCore.h"

#ifndef USB_TEST
#define USB_TEST 0
#endif
#ifndef PRESENT_MASK
#define PRESENT_MASK 7
#endif

#define DWC3_0  0x382280000ULL
#define DART0   0x382f00000ULL
#define DART1   0x382f80000ULL

u64 g_frq;
volatile u32 g_irq_count[MAX_CORES][32];
volatile u32 g_irq_last, g_irq_other, g_exc, g_svc, g_fiq;

void b_init(struct buf *b) { b->n = 0; b->s[0] = 0; }

void b_str(struct buf *b, const char *s)
{
    while (*s && b->n + 1 < WEL2_LOG_MAX)
        b->s[b->n++] = *s++;
    b->s[b->n] = 0;
}

static void say(const char *s)
{
    struct buf b;

    b_init(&b);
    b_str(&b, s);
    hvc4(WEL2_LOG, (u64)(uintptr_t)b.s, b.n + 1, 0);
}

static void say2(const char *a, const char *b2)
{
    struct buf b;

    b_init(&b);
    b_str(&b, a);
    b_str(&b, b2);
    hvc4(WEL2_LOG, (u64)(uintptr_t)b.s, b.n + 1, 0);
}

static u32 rd32(void *ctx, u64 a)
{
    (void)ctx;
    return *(volatile u32 *)(uintptr_t)a;
}

static void finish(const char *name)
{
    say2("USB-READER DONE ", name);
    hvc4(PSCI_SYSTEM_RESET, 0, 0, 0);
    for (;;)
        __asm__ volatile("wfe");
}

static void __attribute__((unused)) do_read(void)
{
    WUP_RESULT r;
    char lines[10][80];
    unsigned n;

    for (unsigned i = 0; i < sizeof(r); i++)
        ((volatile unsigned char *)&r)[i] = 0;
    r.Ctl = 0;
    r.Powered = PRESENT_MASK;
    r.Dwc3.Base = DWC3_0;
    r.Dwc3.Present = (PRESENT_MASK & 1) != 0;
    r.Dart[0].Base = DART0;
    r.Dart[0].Present = (PRESENT_MASK & 2) != 0;
    r.Dart[1].Base = DART1;
    r.Dart[1].Present = (PRESENT_MASK & 4) != 0;
    WupProbe(&r, rd32, 0);
    n = WupFormat(&r, &lines[0][0], 80, 10);
    for (unsigned i = 0; i < n; i++)
        say(lines[i]);
}

void guest_exception(unsigned idx, void *frame)
{
    (void)idx;
    (void)frame;
    say("USB-READER UNEXPECTED guest exception (a fault inside the guest itself)");
    hvc4(PSCI_SYSTEM_RESET, 0, 0, 0);
    for (;;)
        __asm__ volatile("wfe");
}

void secondary_main(u64 stack_top)
{
    (void)stack_top;
    for (;;)
        __asm__ volatile("wfe");
}

void guest_main(const struct wel2_guest_info *info)
{
    (void)info;
    say("USB-READER start");
#if USB_TEST == 0
    do_read();
    finish("read");
#elif USB_TEST == 6
    do_read();
    finish("window-only");
#elif USB_TEST == 1
    do_read();
    *(volatile u32 *)(uintptr_t)(DART0 + WUP_DART_TCR(0)) = 0x1100;            /* the write that must halt the layer */
    say("USB-READER write-dart0 SURVIVED (the DART window is writable: FAIL)");
    finish("write-dart0");
#elif USB_TEST == 2
    do_read();
    *(volatile u32 *)(uintptr_t)(DWC3_0 + WUP_DWC3_GCTL) = 0;
    say("USB-READER write-dwc3 SURVIVED (the DWC3 window is writable: FAIL)");
    finish("write-dwc3");
#elif USB_TEST == 3
    (void)*(volatile u32 *)(uintptr_t)(DWC3_0 + 0x10000);
    say("USB-READER beyond SURVIVED (a read past the 4th granule worked: FAIL)");
    finish("beyond");
#elif USB_TEST == 4
    (void)*(volatile u32 *)(uintptr_t)0x382a84000ULL;
    say("USB-READER neighbour SURVIVED (the pipehandler window is mapped: FAIL)");
    finish("neighbour");
#elif USB_TEST == 5
    (void)*(volatile u32 *)(uintptr_t)0x502280000ULL;
    say("USB-READER ctl1 SURVIVED (controller 1 is mapped under ctl=0: FAIL)");
    finish("ctl1");
#elif USB_TEST == 7
    /* wel2.usb unset: every USB window must be unmapped (U1): a plain read of the DWC3 halts the layer. */
    (void)*(volatile u32 *)(uintptr_t)DWC3_0;
    say("USB-READER off SURVIVED (a USB window is mapped without wel2.usb: FAIL)");
    finish("off");
#elif USB_TEST == 8
    /* U9 (a): the globals of the xHCI window: a read at +0xc110 works while the four granules are mapped (the G2/G3 configuration). */
    {
        u32 v = *(volatile u32 *)(uintptr_t)(DWC3_0 + WUP_DWC3_GCTL);
        struct buf b;

        b_init(&b);
        b_str(&b, "USB-READER u9 gctl read ok ");
        for (int s = 28; s >= 0; s -= 4)
            b.s[b.n++] = "0123456789abcdef"[(v >> s) & 15], b.s[b.n] = 0;
        hvc4(WEL2_LOG, (u64)(uintptr_t)b.s, b.n + 1, 0);
    }
    finish("u9-gctl");
#endif
}
