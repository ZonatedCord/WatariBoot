// SPDX-License-Identifier: MIT
//
// spiguest.c: a small EL1 guest of the SPI keyboard bench (TASKS K-9, TEST-STRATEGY S2, S3, S7, S8). It runs UNDER THE LAYER (loaded like m1guest with
// wel2.guest=..., entered by el2/guest/start.S at EL1 with the MMU off) and reads, then writes, one word of the SPI windows chosen at build time
// (build-spiguest.sh): -DW1=<pa> -DW2=<pa> -DW3=<pa> (up to three guest writes, 0 = none), -DWAIT_MS=<n> (run n ms with interrupts unmasked, then spin).
// Output goes through the layer's WEL2_LOG hypercall: "SPIG: ..." lines. A write the layer refuses is a stage-2 permission fault: the layer halts
// with its fatal report and "SPIG: write N done" never appears. The guest reads the windows of all three blocks first.

#include "../guest.h"

#ifndef W1
#define W1 0
#endif
#ifndef W2
#define W2 0
#endif
#ifndef W3
#define W3 0
#endif
#ifndef WAIT_MS
#define WAIT_MS 0
#endif

#define SPI3     0x23510c000ULL
#define PIN_AP   0x23c100000ULL
#define PIN_NUB  0x23d1f0000ULL

static volatile u32 g_sync, g_irq, g_other;

static char lb[WEL2_LOG_MAX];
static unsigned ln;

static void lc(char c) { if (ln < WEL2_LOG_MAX - 1) { lb[ln++] = c; lb[ln] = 0; } }
static void ls(const char *s) { while (*s) lc(*s++); }
static void lx(u64 v) { ls("0x"); for (int i = 60; i >= 0; i -= 4) lc("0123456789abcdef"[(v >> i) & 0xf]); }
static void ld(u64 v) { char t[20]; int k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) lc(t[--k]); }
static void flush(void) { hvc4(WEL2_LOG, (u64)(uintptr_t)lb, ln + 1, 0); ln = 0; lb[0] = 0; }

static inline u32 rd(u64 a) { return *(volatile u32 *)a; }

void guest_exception(u64 idx, u64 *frame)
{
    u64 esr = SYSREG_RD(esr_el1);

    (void)frame;
    if (idx == 5 || idx == 6) {
        g_irq++;
        return;
    }
    if (idx == 4 && (esr >> 26) != 0x16) {
        g_sync++;                                  /* a synchronous fault of the guest itself */
        SYSREG_WR(elr_el1, SYSREG_RD(elr_el1) + 4);
        return;
    }
    g_other++;
}

static void write_one(unsigned n, u64 pa)
{
    if (!pa) {
        return;
    }
    ls("SPIG: writing "); ld(n); ls(" at "); lx(pa); flush();
    *(volatile u32 *)pa = 0;
    ls("SPIG: write "); ld(n); ls(" done sync="); ld(g_sync); flush();
}

void secondary_main(u64 top)
{
    (void)top;
    for (;;) {
        __asm__ volatile("wfe");
    }
}

void guest_main(u64 x0)
{
    (void)x0;
    ls("SPIG: start"); flush();
    ls("SPIG: read spi3.fifostat="); lx(rd(SPI3 + 0x10c));
    ls(" pinap.195="); lx(rd(PIN_AP + 4 * 195));
    ls(" pinnub.13="); lx(rd(PIN_NUB + 4 * 13));
    ls(" sync="); ld(g_sync); flush();
    write_one(1, W1);
    write_one(2, W2);
    write_one(3, W3);
    if (WAIT_MS) {
        u64 frq = SYSREG_RD(cntfrq_el0), t = cntvct() + frq / 1000 * WAIT_MS;

        irq_on();
        __asm__ volatile("msr daifclr, #1");       // FIQ too
        while (cntvct() < t) {
        }
        irq_off();
    }
    ls("SPIG: end sync="); ld(g_sync); ls(" irq="); ld(g_irq); ls(" other="); ld(g_other); flush();
    if (WAIT_MS) {
        for (;;) {
            __asm__ volatile("wfe");
        }
    }
    hvc4(PSCI_SYSTEM_RESET, 0, 0, 0);
    for (;;) {
        __asm__ volatile("wfe");
    }
}
