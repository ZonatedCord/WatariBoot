// SPDX-License-Identifier: MIT
// Watari EL2 P-6: the pirq-guard wired into the boot path (el2/include/wel2_guard_cfg.h, wel2_pirq_guard.h).
// wel2.guard=on|off; default OFF on the M1 platform, ON on the QEMU bench platform. Off = one flag test per arrival and nothing else.
// Hooks: arrivals (cpuif.c GIC path and the AIC drain loop) go through guard_arrive(); the vGIC effects through guard_effect();
// guard_poll() (end of every EL2 exit, like canary_poll) brings back sources whose cool-down elapsed.
// Everything except guard_poll() runs under the big lock (the same context as pirq_arrive / pirq_effect).
#include "boot.h"
#include "plat.h"
#include "wel2_guard_cfg.h"
#include "wel2_pirq.h"
#ifdef WEL2_GUARD_PEAK                       /* U-41 measurement build only (make chain-guardpeak) */
#include "wel2_guard_peak.h"
#define GUARD_PEAK_REPORT_S 10u
static struct wel2_guard_peak g_peak;
static uint64_t g_peak_t0, g_peak_next;
static void guard_peak_poll(void);
#endif

bool g_guard_on;
enum wel2_guard_arg g_guard_arg;           // set by parse_bootargs()
static struct pirq_guard g_guard;
static uint64_t g_guard_tick_ticks, g_guard_next;

static inline uint64_t now_ticks(void)
{
    uint64_t v;

    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));
    return v;
}

static void guard_log(void *ctx, enum pirq_guard_reason why, uint32_t phys)
{
    (void)ctx;
    if (why == PIRQ_GUARD_STORM)
        put_kv("Watari EL2: pirq-guard: STORM, source masked, layer continues, phys key ", phys);
    else
        put_kv("Watari EL2: pirq-guard: event of a source not exposed to the guest, phys key ", phys);
}

// After g_plat->pirq_init(): put the guard between the policy and the backend. Boot core, before any interrupt can arrive.
void guard_install(void)
{
    struct pirq_guard_cfg cfg;
    uint64_t frq;
    bool m1 = g_plat == &plat_m1;

    g_guard_on = wel2_guard_enabled(g_guard_arg, m1);
    if (g_guard_on) {
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
        wel2_guard_cfg_fill(&cfg, frq);
        cfg.log = guard_log;
        cfg.log_ctx = 0;
        pirq_guard_init(&g_guard, g_pirq.ops, &cfg);
        g_pirq.ops = pirq_guard_ops(&g_guard);
        g_guard_tick_ticks = wel2_guard_tick_ticks(frq);
        g_guard_next = now_ticks() + g_guard_tick_ticks;
#ifdef WEL2_GUARD_PEAK
        g_peak_t0 = now_ticks();
        g_peak_next = g_peak_t0 + (uint64_t)GUARD_PEAK_REPORT_S * frq;
#endif
    }
    puts_(g_guard_on ? "Watari EL2: wel2.guard = on" : "Watari EL2: wel2.guard = off");
    puts_(g_guard_arg == WEL2_GUARD_ARG_ABSENT ? " (default for this platform)\n" : " (boot argument)\n");
    if (g_guard_arg == WEL2_GUARD_ARG_BAD)
        puts_("Watari EL2: WARNING: bad wel2.guard value (on|off), keeping the platform default\n");
}

uint32_t guard_arrive(struct pirq *p, unsigned vcpu, uint32_t phys)
{
    if (__builtin_expect(!g_guard_on, 1))
        return pirq_arrive(p, vcpu, phys);
#ifdef WEL2_GUARD_PEAK
    uint32_t id = pirq_guard_arrive(&g_guard, p, vcpu, phys, now_ticks());

    wel2_guard_peak_note(&g_peak, &g_guard, phys);
    return id;
#else
    return pirq_guard_arrive(&g_guard, p, vcpu, phys, now_ticks());
#endif
}

void guard_effect(struct pirq *p, enum vgic_effect eff, uint32_t intid, int arg)
{
    if (__builtin_expect(!g_guard_on, 1))
        pirq_effect(p, eff, intid, arg);
    else
        pirq_guard_effect(&g_guard, p, eff, intid, arg);
}

// End of an EL2 exit, no lock held, any core. Cheap test first (a tripped source exists and the tick is due), then the lock.
void guard_poll(void)
{
    uint64_t now;

#ifdef WEL2_GUARD_PEAK
    guard_peak_poll();
#endif
    if (__builtin_expect(!g_guard_on, 1) || g_guard.st.trips == g_guard.st.reenabled)
        return;
    now = now_ticks();
    if ((int64_t)(now - g_guard_next) < 0)
        return;
    big_lock();
    g_guard_next = now + g_guard_tick_ticks;
    if (pirq_guard_tick(&g_guard, &g_pirq, this_cpu(), now)) {
        put_kv("Watari EL2: pirq-guard: cool-down over, sources re-armed, total ", g_guard.st.reenabled);
        cpuif_flush();                  /* an edge source got a replayed pulse: deliver it */
        cpuif_kick_others();
    }
    big_unlock();
}

#ifdef WEL2_GUARD_PEAK
// One line per source seen; "interval" values restart at every report, so that the phases of a run can be told apart.
// Big lock held. Also printed with the final statistics (cpuif_stats). A line is built whole and printed by one puts_, so
// that cores cannot interleave inside it. Arrivals after the last periodic report are lost if QEMU is killed.
static char *peak_field(char *p, const char *name, uint32_t v)
{
    char d[10];
    unsigned k = 0;

    while (*name)
        *p++ = *name++;
    do {
        d[k++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (k)
        *p++ = d[--k];
    return p;
}

void guard_peak_report(void)
{
    uint64_t frq;
    char line[256];             /* the fixed text and 8 numbers of at most 10 digits fit */

    if (!g_guard_on)
        return;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
    uint32_t t = (uint32_t)((now_ticks() - g_peak_t0) / frq);

    for (unsigned i = 0; i < g_peak.n; i++) {
        struct wel2_guard_peak_src *s = &g_peak.src[i];
        char *p = peak_field(line, "Watari EL2: guard-peak: t_s=", t);

        p = peak_field(p, " key=", s->phys);
        p = peak_field(p, " total=", s->total);
        p = peak_field(p, " peak=", s->peak);
        p = peak_field(p, " ival_total=", s->ival_total);
        p = peak_field(p, " ival_peak=", s->ival_peak);
        p = peak_field(p, " trips=", g_guard.st.trips);
        p = peak_field(p, " max=", g_guard.cfg.max_events);
        *p++ = '\n';
        *p = 0;
        puts_(line);
        s->ival_total = s->ival_peak = 0;
    }
    if (g_peak.dropped)
        put_kn("Watari EL2: guard-peak: table full, arrivals not counted = ", g_peak.dropped, "\n");
}

static void guard_peak_poll(void)
{
    uint64_t now, frq;

    if (!g_guard_on)
        return;
    now = now_ticks();
    if ((int64_t)(now - g_peak_next) < 0)
        return;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
    big_lock();
    if ((int64_t)(now - g_peak_next) >= 0) {
        g_peak_next = now + (uint64_t)GUARD_PEAK_REPORT_S * frq;
        guard_peak_report();
    }
    big_unlock();
}
#endif
