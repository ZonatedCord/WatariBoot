// SPDX-License-Identifier: MIT
// Watari EL2: framebuffer shadow, the hardware side (F-44, docs/design/watari-el2/fb-shadow.md). The pure part (conversion, scheduler,
// placement) is vgic/fbshadow.c; fbshadow_start (main.c) decides, carves and zeroes the shadow before stage 2 is built.
//
// Coherence [hypothesis for the M1, argued in the design note; QEMU TCG has no caches to show a mistake]: the guest reaches the shadow through
// stage-2 Normal non-cacheable (wel2_s2_map_fb), so its stores go to memory (or the point of coherency) whatever its own stage 1 says. EL2
// reads the same bytes through its Normal WB map. EL2 NEVER writes the shadow after the first zeroing (which is cleaned and invalidated
// before the guest runs), so a line of it in EL2's cache is clean and can only be stale: before reading a strip every line of it is invalidated
// (DC CIVAC: clean + invalidate, harmless on a clean line), a DSB SY completes that, and only then are the pixels read.
//
// Polling: no timer. fbshadow_poll() is called at the end of every el2_exception (sync traps, IRQ and the Apple FIQ), on any core, with no lock
// held. When nothing is due it costs a flag test, one counter read and a compare. One core at a time converts a slice (an atomic exchange
// try-lock, never spun on); the others return at once.
#include <stdint.h>
#include "boot.h"

struct fbs_hw g_fbs;
static volatile uint32_t g_fbs_lock;

static inline uint64_t cnt(void)
{
	uint64_t v;

	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));        // no isb: a slightly early read only makes a slice a little early
	return v;
}

// Invalidate (clean + invalidate) [p, p + n) by VA to the point of coherency, then DSB SY.
static void inval_range(uint64_t p, uint64_t n)
{
	uint64_t line = g_fbs.line, a = p & ~(line - 1), end = p + n;

	for (; a < end; a += line)
		__asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
}

// Rows [row0, row0 + n): invalidate the shadow strip, read, convert, write the panel rows, DSB SY. The caller holds g_fbs_lock.
static void convert_rows(uint32_t row0, uint32_t n)
{
	const uint8_t *src = (const uint8_t *)(uintptr_t)g_fbs.base;
	uint8_t *dst = (uint8_t *)(uintptr_t)g_fbs.panel;

	inval_range(g_fbs.base + (uint64_t)row0 * g_fbs.stride, (uint64_t)n * g_fbs.stride);
	wel2_fbs_rows(dst, g_fbs.stride, src, g_fbs.stride, g_fbs.width, row0, n);
	__asm__ volatile("dsb sy" ::: "memory");                  // the panel is Normal non-cacheable: make the stores leave the core
}

// Bounded wait for a slice in progress on another core; the lock is then kept for ever (no slice can follow). False = timed out.
static bool grab_for_good(void)
{
	for (unsigned long i = 0; i < (1UL << 22); i++) {
		if (!__atomic_exchange_n(&g_fbs_lock, 1, __ATOMIC_ACQUIRE))
			return true;
		__asm__ volatile("yield");
	}
	return false;
}

// The carve [base, base + size) is set in g_fbs by fbshadow_start (main.c); width / rows / stride / panel too. EL2 zeroes it through its WB map and then
// cleans + invalidates every line, so that no dirty line of EL2's can ever be evicted over what the guest writes (the guest never starts before this).
void fbshadow_arm(uint64_t base, uint64_t size)
{
	uint64_t ctr, frq;
	volatile uint64_t *p = (volatile uint64_t *)(uintptr_t)base;

	__asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
	g_fbs.line = 4ULL << ((ctr >> 16) & 0xf);
	for (uint64_t i = 0; i < size / 8; i++)
		p[i] = 0;
	inval_range(base, size);
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frq));
	g_fbs.t_start = cnt();
	wel2_fbs_sched_init(&g_fbs.sched, frq, g_fbs.rows, g_fbs.t_start);
	g_fbs.on = true;
}

void fbshadow_poll(void)
{
	uint64_t now, t0, t1;
	uint32_t row0, n;
	bool do_report = false;

	if (__builtin_expect(!g_fbs.on, 1))
		return;
	now = cnt();
	if ((int64_t)(now - __atomic_load_n(&g_fbs.sched.next_due, __ATOMIC_RELAXED)) < 0)
		return;
	if (__atomic_exchange_n(&g_fbs_lock, 1, __ATOMIC_ACQUIRE))
		return;                                           // another core is converting: not our turn
	if (g_fbs.on && wel2_fbs_sched_due(&g_fbs.sched, now)) {
		t0 = now;
		wel2_fbs_sched_take(&g_fbs.sched, &row0, &n);
		convert_rows(row0, n);
		t1 = cnt();
		wel2_fbs_sched_done(&g_fbs.sched, t0, t1);
		do_report = wel2_fbs_report_due(&g_fbs.sched, t1);
	}
	__atomic_store_n(&g_fbs_lock, 0, __ATOMIC_RELEASE);
	if (do_report)
		fbshadow_stat();                                  // about every 10 s, after the lock is dropped: UART only
}

void fbshadow_final(void)
{
	if (!g_fbs.on)
		return;
	g_fbs.on = false;                                         // the pollers stop calling in
	(void)grab_for_good();                                    // a core that is mid-slice finishes it; on a timeout go on anyway
	convert_rows(0, g_fbs.rows);
	g_fbs.full_syncs++;
}

void fbshadow_stop(void)
{
	if (!g_fbs.on)
		return;
	g_fbs.on = false;
	(void)grab_for_good();
}

// Statistics, one line each (put_kv: "<text><hex>"); the counter frequency is printed so the tick values can be read.
void fbshadow_report(void)
{
	uint64_t el;

	if (!g_fbs.size)
		return;
	el = cnt() - g_fbs.t_start;
	put_kv("Watari EL2: fb shadow: slices = ", g_fbs.sched.slices);
	put_kv("Watari EL2:   shadow frames = ", g_fbs.sched.frames);
	put_kv("Watari EL2:   shadow counter frequency = ", g_fbs.sched.freq);
	put_kv("Watari EL2:   shadow busy ticks = ", g_fbs.sched.busy);
	put_kv("Watari EL2:   shadow elapsed ticks = ", el);
	put_kv("Watari EL2:   shadow longest slice ticks = ", g_fbs.sched.max_slice);
	put_kn("Watari EL2:   shadow duty per mille = ", el ? (unsigned)(g_fbs.sched.busy * 1000 / el) : 0, "\n");
}

// The same statistics as fbshadow_report, to the UART only (the panel text is not scrolled): called about every WEL2_FBS_REPORT_S seconds from
// fbshadow_poll and at every non-hold reset / power off, so that a run without wel2.hold (the M1 day, Windows) still measures slice time and duty.
void fbshadow_stat(void)
{
	bool m = g_fb_mute;

	g_fb_mute = true;
	fbshadow_report();
	g_fb_mute = m;
}
