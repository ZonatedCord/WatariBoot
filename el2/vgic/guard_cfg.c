/* SPDX-License-Identifier: MIT */
/* Watari EL2 - pirq-guard boot policy. See include/wel2_guard_cfg.h. */
#include "wel2_guard_cfg.h"

static bool tok_is(const char *p, const char *key, const char **val)
{
	unsigned k = 0;

	while (key[k] && p[k] == key[k])
		k++;
	if (key[k])
		return false;
	*val = p + k;
	return true;
}

static bool val_is(const char *v, const char *w)
{
	unsigned k = 0;

	while (w[k] && v[k] == w[k])
		k++;
	return !w[k] && (v[k] == 0 || v[k] == ' ');
}

enum wel2_guard_arg wel2_guard_parse(const char *args)
{
	enum wel2_guard_arg r = WEL2_GUARD_ARG_ABSENT;
	const char *v;

	if (!args)
		return r;
	for (const char *p = args; *p; p++) {
		if (p != args && p[-1] != ' ')
			continue;
		if (!tok_is(p, "wel2.guard=", &v))
			continue;
		r = val_is(v, "on") ? WEL2_GUARD_ARG_ON :
		    val_is(v, "off") ? WEL2_GUARD_ARG_OFF : WEL2_GUARD_ARG_BAD;
	}
	return r;
}

bool wel2_guard_default(bool is_m1_platform)
{
	return !is_m1_platform;
}

bool wel2_guard_enabled(enum wel2_guard_arg a, bool is_m1_platform)
{
	if (a == WEL2_GUARD_ARG_ON)
		return true;
	if (a == WEL2_GUARD_ARG_OFF)
		return false;
	return wel2_guard_default(is_m1_platform);
}

void wel2_guard_cfg_fill(struct pirq_guard_cfg *c, uint64_t frq)
{
	c->max_events = WEL2_GUARD_MAX_EVENTS;
	c->window = frq / 1000u * WEL2_GUARD_WINDOW_MS;
	c->cooldown = frq / 1000u * WEL2_GUARD_COOLDOWN_MS;
}

uint64_t wel2_guard_tick_ticks(uint64_t frq)
{
	return frq / 1000u * WEL2_GUARD_TICK_MS;
}
