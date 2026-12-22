/* SPDX-License-Identifier: MIT */
/* Host tests: U-41 per-source peak counter (include/wel2_guard_peak.h) fed by the real pirq-guard. */
#include "test.h"
#include "fake_pirq.h"
#include "wel2_guard_cfg.h"
#include "wel2_guard_peak.h"

#define PHYS 590u
#define FRQ  1000ull            /* window = 1000 ticks, cool-down = 5000 */

static struct fake FK;
static struct pirq P;
static struct pirq_guard G;
static struct wel2_guard_peak K;
static struct intr_map g_map;

static void arrive(uint32_t phys, uint64_t now, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		pirq_guard_arrive(&G, &P, 0, phys, now);
		wel2_guard_peak_note(&K, &G, phys);
	}
}

static void t_peak(void)
{
	struct pirq_guard_cfg cfg = { 0 };

	wel2_guard_cfg_fill(&cfg, FRQ);
	g_map = INTR_MAP_T8103;
	setup(2);
	bring_up();
	fake_init(&FK, &g_map);
	pirq_guard_init(&G, &FK.ops, &cfg);
	pirq_init(&P, pirq_guard_ops(&G), &F.v, 2);

	arrive(PHYS, 100, 7);
	CHECK_EQ(K.n, 1);
	CHECK_EQ(K.src[0].phys, PHYS);
	CHECK_EQ(K.src[0].total, 7);
	CHECK_EQ(K.src[0].peak, 7);
	arrive(PHYS, 2000, 3);                  /* a new window: the peak stays */
	CHECK_EQ(K.src[0].total, 10);
	CHECK_EQ(K.src[0].peak, 7);
	K.src[0].ival_total = K.src[0].ival_peak = 0;   /* what a report does */
	arrive(PHYS, 4000, 2);
	CHECK_EQ(K.src[0].ival_total, 2);
	CHECK_EQ(K.src[0].ival_peak, 2);
	CHECK_EQ(K.src[0].peak, 7);
	arrive(PHYS, 6000, WEL2_GUARD_MAX_EVENTS + 1);  /* storm: the peak shows the count that tripped */
	CHECK_EQ(G.st.trips, 1);
	CHECK_EQ(K.src[0].peak, WEL2_GUARD_MAX_EVENTS + 1);
	arrive(0x10000u | 5u, 6000, 4);         /* key >= 1024: not tracked by the guard, not counted */
	CHECK_EQ(K.n, 1);
}

int main(void)
{
	RUN(t_peak);
	TESTS_DONE();
}
