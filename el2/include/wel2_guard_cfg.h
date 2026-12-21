/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - boot-side policy of the pirq-guard (P-6): the boot argument, the per-platform default
 * and the budgets. Pure functions, host-tested (tests/test_guard_cfg.c). The guard itself is
 * wel2_pirq_guard.h; the wiring is boot/guard.c.
 *
 *   wel2.guard=on|off   (last one wins; any other value is BAD and the default stays)
 *   default: OFF on the M1 platform (plat_m1: a limiter the real hardware has never been run with
 *            must not be able to mask a line Windows needs), ON on the QEMU bench platform.
 *
 * The design gives no budget numbers (wel2_pirq_guard.h:4-6, devirq ARCHITECTURE 3.3/4.2): the
 * values below are GENEROUS, chosen so that no healthy device trips them [hypothesis: a storm is
 * orders of magnitude above these rates; nothing measured on real hardware yet]. They are
 * "Decisions for Marco" (el2/boot/README.md). All times are seconds, converted with cntfrq.
 */
#ifndef WEL2_GUARD_CFG_H
#define WEL2_GUARD_CFG_H

#include <stdbool.h>
#include <stdint.h>
#include "wel2_pirq_guard.h"

#define WEL2_GUARD_MAX_EVENTS   20000u   /* arrivals of one source allowed per window */
#define WEL2_GUARD_WINDOW_MS    1000u    /* window length */
#define WEL2_GUARD_COOLDOWN_MS  5000u    /* a tripped source stays masked this long */
#define WEL2_GUARD_TICK_MS      250u     /* how often the layer looks for cool-downs that elapsed */

enum wel2_guard_arg {
	WEL2_GUARD_ARG_ABSENT = 0,
	WEL2_GUARD_ARG_ON,
	WEL2_GUARD_ARG_OFF,
	WEL2_GUARD_ARG_BAD,              /* wel2.guard=<anything else> */
};

/* Scans a space-separated boot argument string for wel2.guard=...; the last occurrence decides. */
enum wel2_guard_arg wel2_guard_parse(const char *args);
/* Default per platform: false on the M1, true on the bench. */
bool wel2_guard_default(bool is_m1_platform);
/* Final switch: ON/OFF override the default, ABSENT and BAD keep it. */
bool wel2_guard_enabled(enum wel2_guard_arg a, bool is_m1_platform);
/* Fills the budgets from the constants above; frq = generic timer frequency (Hz). The log
 * callback is the caller's. */
void wel2_guard_cfg_fill(struct pirq_guard_cfg *c, uint64_t frq);
/* Ticks between two cool-down scans. */
uint64_t wel2_guard_tick_ticks(uint64_t frq);

#endif
