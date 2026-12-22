/* SPDX-License-Identifier: MIT */
/*
 * Host tests: P-6 boot policy of the pirq-guard (include/wel2_guard_cfg.h): the wel2.guard argument, the default per
 * platform, the named budgets, and the guard built from them (a storm trips it, a normal rate does not).
 */
#include "test.h"
#include "fake_pirq.h"
#include "wel2_guard_cfg.h"

#define ANS_PHYS 590u
#define NVME_V   622u
#define FRQ      24000000ull          /* the M1 generic timer; the bench reports 62.5 MHz: the budgets scale with it */

static void t_parse(void)
{
	CHECK_EQ(wel2_guard_parse(NULL), WEL2_GUARD_ARG_ABSENT);
	CHECK_EQ(wel2_guard_parse(""), WEL2_GUARD_ARG_ABSENT);
	CHECK_EQ(wel2_guard_parse("console=ttyS0 wel2.hold=1"), WEL2_GUARD_ARG_ABSENT);
	CHECK_EQ(wel2_guard_parse("wel2.guard=on"), WEL2_GUARD_ARG_ON);
	CHECK_EQ(wel2_guard_parse("wel2.guard=off"), WEL2_GUARD_ARG_OFF);
	CHECK_EQ(wel2_guard_parse("wel2.hold=1 wel2.guard=on wel2.lpi=off"), WEL2_GUARD_ARG_ON);
	CHECK_EQ(wel2_guard_parse("wel2.guard=off wel2.hold=1"), WEL2_GUARD_ARG_OFF);
	CHECK_EQ(wel2_guard_parse("wel2.guard=on wel2.guard=off"), WEL2_GUARD_ARG_OFF);     /* last one wins */
	CHECK_EQ(wel2_guard_parse("wel2.guard=maybe"), WEL2_GUARD_ARG_BAD);
	CHECK_EQ(wel2_guard_parse("wel2.guard="), WEL2_GUARD_ARG_BAD);
	CHECK_EQ(wel2_guard_parse("wel2.guard=onn"), WEL2_GUARD_ARG_BAD);
	CHECK_EQ(wel2_guard_parse("xwel2.guard=on"), WEL2_GUARD_ARG_ABSENT);               /* not at a token start */
	CHECK_EQ(wel2_guard_parse("wel2.guardx=on"), WEL2_GUARD_ARG_ABSENT);
}

static void t_default_per_platform(void)
{
	CHECK(!wel2_guard_default(true));          /* M1: off */
	CHECK(wel2_guard_default(false));          /* QEMU bench: on */
	CHECK(!wel2_guard_enabled(WEL2_GUARD_ARG_ABSENT, true));
	CHECK(wel2_guard_enabled(WEL2_GUARD_ARG_ABSENT, false));
	CHECK(wel2_guard_enabled(WEL2_GUARD_ARG_ON, true));       /* the argument overrides both ways */
	CHECK(!wel2_guard_enabled(WEL2_GUARD_ARG_OFF, false));
	CHECK(!wel2_guard_enabled(WEL2_GUARD_ARG_BAD, true));     /* a bad value keeps the default */
	CHECK(wel2_guard_enabled(WEL2_GUARD_ARG_BAD, false));
}

static void t_budgets(void)
{
	struct pirq_guard_cfg c = { 0 };

	wel2_guard_cfg_fill(&c, FRQ);
	CHECK_EQ(c.max_events, WEL2_GUARD_MAX_EVENTS);
	CHECK_EQ(c.window, FRQ * WEL2_GUARD_WINDOW_MS / 1000);
	CHECK_EQ(c.cooldown, FRQ * WEL2_GUARD_COOLDOWN_MS / 1000);
	CHECK(c.cooldown > c.window);
	CHECK_EQ(wel2_guard_tick_ticks(FRQ), FRQ * WEL2_GUARD_TICK_MS / 1000);
}

static struct fake FK;
static struct pirq P;
static struct pirq_guard G;
static struct intr_map g_map;
static int n_log;

static void log_cb(void *c, enum pirq_guard_reason why, uint32_t phys) { (void)c; (void)why; (void)phys; n_log++; }
static void eff_cb(void *ctx, enum vgic_effect e, uint32_t id, int arg) { (void)ctx; pirq_guard_effect(&G, &P, e, id, arg); }

static void setup_cfg(void)
{
	struct pirq_guard_cfg cfg;

	wel2_guard_cfg_fill(&cfg, FRQ);
	cfg.log = log_cb;
	cfg.log_ctx = NULL;
	g_map = INTR_MAP_T8103;
	setup(2);
	bring_up();
	fake_init(&FK, &g_map);
	n_log = 0;
	pirq_guard_init(&G, &FK.ops, &cfg);
	pirq_init(&P, pirq_guard_ops(&G), &F.v, 2);
	F.v.hooks.effect = eff_cb;
	for (unsigned i = 0; i < 2; i++)
		pirq_vcpu_on(&P, i);
	wr32(D(0x80 + 4 * (NVME_V / 32)), rd32(D(0x80 + 4 * (NVME_V / 32))) | (1u << (NVME_V % 32)));
	wr32(D(0x100 + 4 * (NVME_V / 32)), 1u << (NVME_V % 32));
	fake_line(&FK, ANS_PHYS, true);
}

/* One arrival the guest handles at once. true = it reached the guest. */
static bool round_at(uint64_t now)
{
	uint32_t ev, id;

	while (fake_event(&FK, &ev)) {
		if (ev != ANS_PHYS)
			continue;
		id = pirq_guard_arrive(&G, &P, 0, ev, now);
		if (id == INTR_INVALID)
			return false;
		CHECK_EQ(vgic_ack(&F.v, 0), id);
		pirq_line_low(&P, 0, id);
		vgic_eoi(&F.v, 0, id);
		pirq_finish(&P, id);
		return true;
	}
	return false;
}

static void t_normal_rate_does_not_trip(void)
{
	/* 1000 interrupts per second for 10 s: 20 times below the budget */
	setup_cfg();
	for (unsigned s = 0; s < 10; s++)
		for (unsigned i = 0; i < 1000; i++)
			CHECK(round_at(s * FRQ + i * (FRQ / 1000)));
	CHECK_EQ(G.st.trips, 0);
	CHECK_EQ(n_log, 0);
	CHECK(!pirq_guard_is_tripped(&G, ANS_PHYS));
	/* exactly the budget in one window is still fine */
	setup_cfg();
	for (unsigned i = 0; i < WEL2_GUARD_MAX_EVENTS; i++)
		CHECK(round_at(1000 + i));
	CHECK_EQ(G.st.trips, 0);
}

static void t_storm_trips_and_recovers(void)
{
	setup_cfg();
	/* a device that never goes quiet: one interrupt per 100 ticks, far more than the budget per second */
	unsigned n = 0;

	while (round_at(1000 + 100ull * n))
		n++;
	CHECK_EQ(n, WEL2_GUARD_MAX_EVENTS);        /* the budget + 1th event is the one swallowed */
	CHECK(pirq_guard_is_tripped(&G, ANS_PHYS));
	CHECK(FK.masked[ANS_PHYS]);
	CHECK_EQ(G.st.trips, 1);
	CHECK_EQ(n_log, 1);                        /* reported once */
	CHECK(!round_at(1000 + 100ull * n + 1));   /* the layer carries on: nothing more arrives, nothing injected */
	CHECK_EQ(G.st.trips, 1);
	/* cool-down: re-armed by the periodic tick */
	CHECK_EQ(pirq_guard_tick(&G, &P, 0, 1000 + 100ull * n + FRQ), 0);
	CHECK_EQ(pirq_guard_tick(&G, &P, 0, 1000 + 100ull * n + wel2_guard_tick_ticks(FRQ) + FRQ * WEL2_GUARD_COOLDOWN_MS / 1000), 1);
	CHECK(!pirq_guard_is_tripped(&G, ANS_PHYS));
	CHECK_EQ(G.st.reenabled, 1);
}

int main(void)
{
	RUN(t_parse);
	RUN(t_default_per_platform);
	RUN(t_budgets);
	RUN(t_normal_rate_does_not_trip);
	RUN(t_storm_trips_and_recovers);
	TESTS_DONE();
}
