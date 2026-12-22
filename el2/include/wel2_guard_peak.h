/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - U-41 measurement only: per-source peak of pirq-guard arrivals per window, and totals. Compiled into the
 * layer only with -DWEL2_GUARD_PEAK=1 (`make -C el2/boot chain-guardpeak`); the production images do not include it.
 * The value recorded is the guard's own window count (the number it compares with max_events), so the window is the
 * guard's: fixed, anchored at the first arrival after the previous one expired. Its own table, so that a slot the guard
 * recycles does not lose the history. Header only, host-tested (tests/test_guard_peak.c). Big lock held by the caller.
 */
#ifndef WEL2_GUARD_PEAK_H
#define WEL2_GUARD_PEAK_H

#include <stdint.h>
#include "wel2_pirq_guard.h"

#define WEL2_GUARD_PEAK_NSRC 16u

struct wel2_guard_peak_src {
	uint32_t phys;          /* physical key */
	uint32_t total;         /* arrivals since boot */
	uint32_t peak;          /* largest window count since boot */
	uint32_t ival_total;    /* arrivals since the last report */
	uint32_t ival_peak;     /* largest window count since the last report */
};

struct wel2_guard_peak {
	uint32_t n;             /* sources in use */
	uint32_t dropped;       /* arrivals of sources that found the table full */
	struct wel2_guard_peak_src src[WEL2_GUARD_PEAK_NSRC];
};

/* Call after pirq_guard_arrive() for phys. A source without a guard slot (exempt, key >= 1024) is not counted. */
static inline void wel2_guard_peak_note(struct wel2_guard_peak *pk, const struct pirq_guard *g, uint32_t phys)
{
	const struct pirq_guard_slot *sl = 0;
	struct wel2_guard_peak_src *s = 0;

	if (phys >= PIRQ_GUARD_NSRC)
		return;
	for (unsigned i = 0; i < PIRQ_GUARD_NSLOT && !sl; i++)
		if (g->slot[i].phys == phys)
			sl = &g->slot[i];
	if (!sl)
		return;
	for (unsigned i = 0; i < pk->n && !s; i++)
		if (pk->src[i].phys == phys)
			s = &pk->src[i];
	if (!s) {
		if (pk->n == WEL2_GUARD_PEAK_NSRC) {
			pk->dropped++;
			return;
		}
		s = &pk->src[pk->n++];
		s->phys = phys;
		s->total = s->peak = s->ival_total = s->ival_peak = 0;
	}
	s->total++;
	s->ival_total++;
	if (sl->win_count > s->peak)
		s->peak = sl->win_count;
	if (sl->win_count > s->ival_peak)
		s->ival_peak = sl->win_count;
}

#endif
