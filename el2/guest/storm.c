// SPDX-License-Identifier: MIT
// Watari EL2 P-6 / B-3: the storm guest of el2/boot/run-storm.sh. A bare EL1 program for the QEMU virt machine (PL011 and PL031
// at their QEMU addresses; written from the GICv3 spec and the PL031 TRM, no other test guest code is shared).
// It makes ONE passed-through interrupt source storm: the PL031 RTC alarm (SPI 34) is armed and its handler deliberately does not
// clear RTCICR, so the level line stays asserted and every end of interrupt lets it fire again. The pirq-guard must then
//   (1) trip (mask the source at the physical GIC; the layer prints "pirq-guard: STORM ... phys key 34"),
//   (2) leave the guest running: the guest sees the interrupts stop and keeps executing (hypercalls still answered),
//   (3) re-arm the source after the cool-down (layer line "cool-down over, sources re-armed"): the storm resumes,
//       which the guest sees as interrupts again. It then clears the device at the first one,
//   (4) not trip again once the device is quiet.
// Lines (the script greps them): "STORM-GUEST: ..." then PASS or FAIL.
#include "guest.h"

#define UART0   0x09000000ull
#define RTC     0x09010000ull
#define RTC_SPI 34u

u64 g_gicd, g_gicr, g_frq;
static volatile u32 g_n34;          // interrupts of SPI 34 taken by the guest
static volatile u32 g_clear;        // 1: the handler clears the device at the next interrupt
static volatile u32 g_other, g_bad;

static void putc_(char c) { while (*(volatile u32 *)(UART0 + 0x18) & 0x20) { } *(volatile u32 *)UART0 = (u32)c; }
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void putn(u64 v) { char t[20]; unsigned k = 0; do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v); while (k) putc_(t[--k]); }
static void line(const char *a, u64 n, const char *b) { puts_(a); putn(n); puts_(b); puts_("\r\n"); }

static inline u32 rd(u64 a) { return *(volatile u32 *)a; }
static inline void wr(u64 a, u32 v) { *(volatile u32 *)a = v; }
static void ms_wait(u64 ms) { u64 e = cntvct() + g_frq * ms / 1000; while (cntvct() < e) { } }

void guest_exception(u64 idx, u64 *frame)
{
    (void)frame;
    if (idx == 5) {                                           // current EL, SPx, IRQ
        u64 id;
        __asm__ volatile("mrs %0, icc_iar1_el1" : "=r"(id));
        id &= 0xffffff;
        if (id == RTC_SPI) {
            g_n34++;
            if (g_clear) {                                    // quiet the device: ICR, mask
                wr(RTC + 0x1c, 1);
                wr(RTC + 0x10, 0);
                g_clear = 0;
            }
        } else if (id < 1020) {
            g_other++;
        }
        if (id < 1020)
            __asm__ volatile("msr icc_eoir1_el1, %0; isb" : : "r"(id));
        return;
    }
    g_bad = (u32)idx + 1;
    puts_("STORM-GUEST: UNEXPECTED EXCEPTION vector ");
    putn(idx);
    puts_("\r\n");
    for (;;) __asm__ volatile("wfe");
}

void secondary_main(void) { for (;;) __asm__ volatile("wfe"); }

static void fail(const char *why) { puts_("STORM-GUEST: FAIL "); puts_(why); puts_("\r\n"); hvc4(PSCI_SYSTEM_OFF, 0, 0, 0); for (;;) { } }

// Wait (issuing a hypercall every ~1 ms so that the layer gets exits) until the count is quiet for `quiet_ms`; returns ms waited, or 0 on timeout.
static u64 wait_quiet(u32 min_count, u64 quiet_ms, u64 max_ms)
{
    u64 t0 = cntvct(), last_change = t0;
    u32 last = g_n34;

    for (;;) {
        u64 now = cntvct();
        u32 c = g_n34;

        if (c != last) { last = c; last_change = now; }
        if (c >= min_count && (now - last_change) * 1000 >= quiet_ms * g_frq)
            return (now - t0) * 1000 / g_frq + 1;
        if ((now - t0) * 1000 >= max_ms * g_frq)
            return 0;
        hvc4(PSCI_VERSION, 0, 0, 0);
    }
}

void guest_main(const struct wel2_guest_info *info)
{
    u64 mp, sre;
    u32 n_trip, n_after;
    u64 ms;

    g_frq = SYSREG_RD(cntfrq_el0);
    g_gicd = 0x08000000ull;
    g_gicr = 0x080A0000ull;
    if (info && info->magic == WEL2_GINFO_MAGIC) { g_gicd = info->gicd_base; g_gicr = info->gicr_base; }
    puts_("STORM-GUEST: start\r\n");

    __asm__ volatile("mrs %0, icc_sre_el1" : "=r"(sre));
    __asm__ volatile("msr icc_sre_el1, %0; isb" : : "r"(sre | 1));
    wr(g_gicd + 0x000, (1u << 4) | (1u << 1));                // ARE_NS + EnableGrp1
    wr(g_gicr + 0x014, rd(g_gicr + 0x014) & ~2u);             // redistributor awake
    for (unsigned i = 0; i < 1000 && (rd(g_gicr + 0x014) & 4u); i++) { }
    __asm__ volatile("msr icc_pmr_el1, %0" : : "r"(0xf0ull));
    __asm__ volatile("msr icc_igrpen1_el1, %0; isb" : : "r"(1ull));
    mp = SYSREG_RD(mpidr_el1) & 0xff;
    wr(g_gicd + 0x084, rd(g_gicd + 0x084) | (1u << (RTC_SPI - 32)));          // IGROUPR1: group 1
    *(volatile unsigned char *)(g_gicd + 0x400 + RTC_SPI) = 0x80;                          // priority
    *(volatile u64 *)(g_gicd + 0x6000 + 8ull * RTC_SPI) = mp;                   // route to this core
    wr(g_gicd + 0x104, 1u << (RTC_SPI - 32));                                   // ISENABLER1

    irq_on();
    // Arm the alarm: RTCMR = now + 1 s, interrupt unmasked. The handler never clears it: a storm.
    wr(RTC + 0x04, rd(RTC + 0x00) + 1);
    wr(RTC + 0x10, 1);
    puts_("STORM-GUEST: RTC alarm armed on SPI 34, the handler will not clear it\r\n");

    ms = wait_quiet(1000, 400, 8000);
    n_trip = g_n34;
    if (!ms) {
        line("STORM-GUEST: FAIL interrupts never stopped (guard did not trip), ", n_trip, " taken");
        hvc4(PSCI_SYSTEM_OFF, 0, 0, 0);
        for (;;) { }
    }
    line("STORM-GUEST: interrupts stopped after ", n_trip, " taken (source masked by the layer?)");
    puts_("STORM-GUEST: guest keeps running (hypercalls answered)\r\n");
    if (hvc4(PSCI_VERSION, 0, 0, 0) == (u64)PSCI_NOT_SUPPORTED)
        fail("PSCI_VERSION after the trip");

    // Re-arm: the cool-down (5 s) passes, the layer unmasks the source, the line is still asserted: interrupts come back.
    g_clear = 1;
    {
        u64 t0 = cntvct();

        while (g_n34 == n_trip && (cntvct() - t0) * 1000 < 15000 * g_frq)
            hvc4(PSCI_VERSION, 0, 0, 0);
        if (g_n34 == n_trip)
            fail("no interrupt after the cool-down (source never re-armed)");
        line("STORM-GUEST: source re-armed, interrupt back after ", (cntvct() - t0) * 1000 / g_frq, " ms");
    }
    ms_wait(1500);
    n_after = g_n34;
    ms_wait(1500);
    if (g_n34 != n_after)
        fail("interrupts continue after the device was cleared");
    if (g_other || g_bad)
        fail("unexpected interrupt or exception");
    // One interrupt clears the device. A second storm would be masked silently (the layer logs STORM once per source),
    // so the count is the only evidence of a second trip.
    if (g_n34 - n_trip > 2) {
        line("STORM-GUEST: FAIL ", g_n34 - n_trip, " interrupts after the re-arm (a second storm)");
        hvc4(PSCI_SYSTEM_OFF, 0, 0, 0);
        for (;;) { }
    }
    line("STORM-GUEST: device quiet, ", g_n34 - n_trip, " interrupts after the re-arm");
    puts_("STORM-GUEST: PASS\r\n");
    hvc4(PSCI_SYSTEM_OFF, 0, 0, 0);
    for (;;) { }
}
