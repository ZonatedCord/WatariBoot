// SPDX-License-Identifier: MIT
// Watari EL2: layer canary, the hardware side (el2/include/wel2_canary.h). wel2.canary=1 only; off costs one flag test per EL2 exit.
//
// What is checked: the layer's .text (__image_start .. __text_end), .rodata + .rela.dyn + .data.rel.ro (__text_end .. __rodata_end:
// all read-only at EL2 stage 1 after the relocation loop of start.S) and the used part of the stage-2 table pool (the root table
// and every table below it). NOT data, bss or stacks: they change by design.
// The stage-2 tables are static after boot [verified: el2/boot/main.c stage2_init() is the only caller of wel2_pt_init/wel2_s2_*/
// usb_windows_map in the layer, run once before the first eret; VTCR_EL2.HA/HD are 0 (el2/vgic/pt.c wel2_vtcr), so the walker
// never writes an Access/Dirty flag; stage1.c fb_handover() does not touch stage 2].
// Polling: like fbshadow (no timer): canary_poll() runs at the end of every el2_exception, no lock held, on any core. One core at
// a time takes a slice (atomic exchange try-lock, never spun on); a slice is at most WEL2_CANARY_CHUNK bytes of CRC.
#include <stdint.h>
#include "boot.h"
#include "wel2_canary.h"

extern uint8_t __image_start[], __text_end[], __rodata_end[];

static struct wel2_canary g_can;
static struct wel2_canary_cfg g_can_cfg;
bool g_canary_on;                          // read by el2_exception's tail; written once before the first eret
static volatile uint32_t g_can_lock;
static uint64_t g_can_next, g_can_period;
static uint64_t g_can_max, g_can_boot_ticks, g_can_frq;
static bool g_can_reported_pass;

static inline uint64_t cnt(void)
{
	uint64_t v;

	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(v));
	return v;
}

// Clean + invalidate [p, p+n) to the point of coherency, so the CRC reads DRAM, not a stale line (see wel2_canary.h).
static void civac_range(const uint8_t *p, uint32_t n)
{
	uint64_t ctr, line, a;

	__asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
	line = 4ULL << ((ctr >> 16) & 0xf);          // DminLine: log2 of the words in the smallest data cache line
	for (a = (uint64_t)(uintptr_t)p & ~(line - 1); a < (uint64_t)(uintptr_t)p + n; a += line)
		__asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
	__asm__ volatile("dsb ish" ::: "memory");
}

static void report_bad(uint32_t now_bad)
{
	char msg[WEL2_FB_ERR_MAX];

	if (!now_bad)
		return;
	wel2_canary_format(msg, sizeof(msg), &g_can);
	big_lock();                            // the console and the panel are shared state; reached at most once per region
	puts_("Watari EL2: ");
	puts_(msg);
	puts_(" (a layer region changed after boot; detection only, the layer carries on)\n");
	wel2_fb_set_error(&g_fb, msg);
	big_unlock();
}

#ifdef WEL2_CANARY_TEST
// Bench only (never in a normal build). The layer's rodata is mapped RO at EL2 stage 1; in this build stage1.c leaves
// [__text_end, __rodata_end) RW XN instead (layout.ro_hi = text_hi, a bench-only mapping change), so a plain store to rodata works.
// The victim is a 16-byte const object that only this hook touches (the last real rodata byte is not padding, so flipping that
// one could change behaviour). It is flipped once, 3 s after the canary started.
static const uint8_t g_can_victim[16] __attribute__((used)) = { 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a,
                                                                0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a };
static bool g_can_flipped;
static uint64_t g_can_flip_at;
void __attribute__((noinline)) canary_test_flip_hook(uint64_t now)
{
	if (!g_can_cfg.test_flip || g_can_flipped || (int64_t)(now - g_can_flip_at) < 0)
		return;
	g_can_flipped = true;
	*(volatile uint8_t *)(uintptr_t)g_can_victim ^= 0x01;
	__asm__ volatile("dsb ish" ::: "memory");
	puts_("Watari EL2: canary TEST: flipped one rodata byte (g_can_victim[0])\n");
}
#endif

const char *canary_parse(const char *args)
{
#ifdef WEL2_CANARY_TEST
	return wel2_canary_parse(args, &g_can_cfg, true);
#else
	return wel2_canary_parse(args, &g_can_cfg, false);
#endif
}

// After stage2_init(): `s2` / `s2_len` = the used stage-2 table pool. No-op unless wel2.canary=1.
void canary_start(const uint8_t *s2, uint32_t s2_len)
{
	struct wel2_canary_region r[3] = {
		{ "TEXT", __image_start, (uint32_t)(__text_end - __image_start) },
		{ "RODATA", __text_end, (uint32_t)(__rodata_end - __text_end) },
		{ "S2", s2, s2_len },
	};
	uint64_t t0, t1;

	if (!g_can_cfg.on)
		return;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(g_can_frq));
	if (!g_can_frq)
		g_can_frq = 24000000;
	t0 = cnt();
	wel2_canary_init(&g_can, r, 3, 0);
	t1 = cnt();
	g_can_boot_ticks = t1 - t0;
	g_can_period = g_can_frq / 1000u * WEL2_CANARY_PERIOD_MS;
	g_can_next = t1 + g_can_period;
	put_kn("Watari EL2: canary on: CRC32 of TEXT+RODATA+S2, bytes = ", (unsigned)g_can.total, "\n");
	put_kn("Watari EL2: canary: boot pass took ticks = ", (unsigned)g_can_boot_ticks, "\n");
	put_kn("Watari EL2: canary: counter Hz = ", (unsigned)g_can_frq, "\n");
	put_kn("Watari EL2: canary: one slice (<= 65536 bytes) per second; slices per full pass (upper bound) = ",
	       (unsigned)((g_can.total + g_can.chunk - 1) / g_can.chunk + g_can.n), "\n");
#ifdef WEL2_CANARY_TEST
	if (g_can_cfg.test_flip) {
		g_can_flip_at = t1 + 3 * g_can_frq;
		puts_("Watari EL2: canary TEST build: rodata byte flip in about 3 s (wel2.canary.test=flip)\n");
	}
#endif
	g_canary_on = true;
}

void canary_poll(void)
{
	uint64_t now, t0, t1;
	uint32_t bad;

	now = cnt();
	if ((int64_t)(now - __atomic_load_n(&g_can_next, __ATOMIC_RELAXED)) < 0)
		return;
	if (__atomic_exchange_n(&g_can_lock, 1, __ATOMIC_ACQUIRE))
		return;                            // another core has the slice
	bad = 0;
	if ((int64_t)(now - g_can_next) >= 0) {
		t0 = now;
#ifdef WEL2_CANARY_TEST
		canary_test_flip_hook(now);
#endif
		{
			const uint8_t *sb;
			uint32_t sl;

			wel2_canary_next(&g_can, &sb, &sl);
			civac_range(sb, sl);
		}
		bad = wel2_canary_step(&g_can);
		t1 = cnt();
		if (t1 - t0 > g_can_max)
			g_can_max = t1 - t0;
		g_can_next = t1 + g_can_period;
		if (g_can.passes == 1 && !g_can_reported_pass && !g_can.bad_mask) {
			g_can_reported_pass = true;      // once: after the first complete pass, with the slice cost
			bad = 0;
			__atomic_store_n(&g_can_lock, 0, __ATOMIC_RELEASE);
			put_kn("Watari EL2: canary: first full pass OK, slices = ", g_can.slices, "\n");
			put_kn("Watari EL2: canary: worst slice so far, ticks = ", (unsigned)g_can_max, "\n");
			return;
		}
	}
	if (g_can.bad_mask && !bad) {                  // sticky on the band: re-assert it each slice (a later wel2_fb_set_error must not erase it)
		char msg[WEL2_FB_ERR_MAX];

		wel2_canary_format(msg, sizeof(msg), &g_can);
		__atomic_store_n(&g_can_lock, 0, __ATOMIC_RELEASE);
		big_lock();
		wel2_fb_set_error(&g_fb, msg);
		big_unlock();
		return;
	}
	__atomic_store_n(&g_can_lock, 0, __ATOMIC_RELEASE);
	report_bad(bad);
}
