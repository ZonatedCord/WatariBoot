// SPDX-License-Identifier: MIT
/* Watari EL2 - layer canary, the pure part. See include/wel2_canary.h. Plain C, no libc. */
#include "wel2_canary.h"

static uint32_t g_tab[256];
static bool g_tab_ready;

static void tab_init(void)
{
	if (g_tab_ready)
		return;
	for (uint32_t i = 0; i < 256; i++) {
		uint32_t c = i;

		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
		g_tab[i] = c;
	}
	g_tab_ready = true;
}

uint32_t wel2_crc32_update(uint32_t state, const void *buf, size_t n)
{
	const uint8_t *p = buf;

	tab_init();
	for (size_t i = 0; i < n; i++)
		state = (state >> 8) ^ g_tab[(state ^ p[i]) & 0xffu];
	return state;
}

uint32_t wel2_crc32(const void *buf, size_t n)
{
	return wel2_crc32_update(0xffffffffu, buf, n) ^ 0xffffffffu;
}

void wel2_canary_init(struct wel2_canary *c, const struct wel2_canary_region *r, unsigned n, uint32_t chunk)
{
	*c = (struct wel2_canary){ 0 };
	c->n = n > WEL2_CANARY_MAXREG ? WEL2_CANARY_MAXREG : n;
	c->chunk = chunk ? chunk : WEL2_CANARY_CHUNK;
	for (unsigned i = 0; i < c->n; i++) {
		c->reg[i] = r[i];
		c->ref[i] = wel2_crc32(r[i].base, r[i].len);
		c->total += r[i].len;
	}
	c->run = 0xffffffffu;
}

void wel2_canary_next(const struct wel2_canary *c, const uint8_t **base, uint32_t *len)
{
	unsigned i = c->cur, guard = 0;
	uint32_t off = c->off, n;

	*base = 0;
	*len = 0;
	if (!c->n || !c->total)
		return;
	while (c->reg[i].len == 0 && guard++ < c->n) {
		i = (i + 1) % c->n;
		off = 0;
	}
	if (c->reg[i].len == 0)
		return;
	n = c->reg[i].len - off;
	*len = n > c->chunk ? c->chunk : n;
	*base = c->reg[i].base + off;
}

uint32_t wel2_canary_step(struct wel2_canary *c)
{
	uint32_t now_bad = 0, n;
	unsigned guard = 0;

	if (!c->n || !c->total)
		return 0;
	c->slices++;
	while (c->reg[c->cur].len == 0 && guard++ < c->n)      /* an empty region: nothing to read, next one */
		c->cur = (c->cur + 1) % c->n;
	if (c->reg[c->cur].len == 0)
		return 0;
	n = c->reg[c->cur].len - c->off;
	if (n > c->chunk)
		n = c->chunk;
	c->run = wel2_crc32_update(c->run, c->reg[c->cur].base + c->off, n);
	c->off += n;
	if (c->off == c->reg[c->cur].len) {
		if ((c->run ^ 0xffffffffu) != c->ref[c->cur] && !(c->bad_mask & (1u << c->cur))) {
			c->bad_mask |= 1u << c->cur;
			now_bad = 1u << c->cur;
		}
		c->off = 0;
		c->run = 0xffffffffu;
		c->cur++;
		if (c->cur == c->n) {
			c->cur = 0;
			c->passes++;
		}
	}
	return now_bad;
}

unsigned wel2_canary_format(char *buf, unsigned cap, const struct wel2_canary *c)
{
	static const char head[] = "LAYER CRC BAD";
	unsigned k = 0;

	if (!cap)
		return 0;
	buf[0] = 0;
	if (!c->bad_mask)
		return 0;
	for (const char *s = head; *s && k + 1 < cap; s++)
		buf[k++] = *s;
	for (unsigned i = 0; i < c->n; i++) {
		if (!(c->bad_mask & (1u << i)))
			continue;
		if (k + 1 < cap)
			buf[k++] = ' ';
		for (const char *s = c->reg[i].name; *s && k + 1 < cap; s++)
			buf[k++] = *s;
	}
	buf[k] = 0;
	return k;
}

/* ---- parser ----------------------------------------------------------------------------------------------------- */

static bool tok_eq(const char *t, unsigned n, const char *s)
{
	unsigned i = 0;

	while (i < n && s[i] && t[i] == s[i])
		i++;
	return i == n && !s[i];
}

static bool tok_has_prefix(const char *t, unsigned n, const char *s)
{
	unsigned i = 0;

	while (s[i] && i < n && t[i] == s[i])
		i++;
	return !s[i];
}

const char *wel2_canary_parse(const char *cmdline, struct wel2_canary_cfg *cfg, bool allow_test)
{
	bool seen_on = false, seen_test = false;

	cfg->on = false;
	cfg->test_flip = false;
	if (!cmdline)
		return 0;
	for (const char *p = cmdline; *p;) {
		const char *t;
		unsigned n = 0;

		while (*p == ' ')
			p++;
		t = p;
		while (p[n] && p[n] != ' ')
			n++;
		p += n;
		if (!n || !tok_has_prefix(t, n, "wel2.canary"))
			continue;
		if (tok_eq(t, n, "wel2.canary=1") || tok_eq(t, n, "wel2.canary=0")) {
			if (seen_on)
				return "wel2.canary given twice";
			seen_on = true;
			cfg->on = t[n - 1] == '1';
		} else if (tok_eq(t, n, "wel2.canary.test=flip")) {
			if (!allow_test)
				return "wel2.canary.test is only accepted by a bench build (WEL2_CANARY_TEST)";
			if (seen_test)
				return "wel2.canary.test given twice";
			seen_test = true;
			cfg->test_flip = true;
		} else {
			return "bad wel2.canary option (wel2.canary=1|0)";
		}
	}
	if (cfg->test_flip && !cfg->on)
		return "wel2.canary.test=flip needs wel2.canary=1";
	return 0;
}
