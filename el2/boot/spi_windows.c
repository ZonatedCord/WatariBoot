// SPDX-License-Identifier: MIT
/* Watari EL2 - SPI windows of the internal keyboard (see include/wel2_spi.h). Plain C, no libc: runs in the layer and builds
 * for the host. */
#include "wel2_spi.h"
#include "wel2_maps.h"
#include "wel2_pt.h"

#define GRANULE 0x4000ULL

/* The window table (physical addresses and roles as data).
 * spi3 0x2_3510_c000 and pinctrl_ap 0x2_3c10_0000 [verified: re/m3b-inherited-state.md 5.4]; their length 0x4000 is one
 * 16 KB granule [hypothesis: the ADT length is read at G1]. The granule of a pin controller exposes EVERY pin of that
 * controller (RISKS R-6).
 * pinctrl_nub 0x2_3d1f_0000, length 0x4000 [verified: Linux arch/arm64/boot/dts/apple/t8103.dtsi, pinctrl_nub reg; facts only].
 * Its interrupts are AIC 330..336 [verified: same file]; they are NOT routed by this build (comment only).
 * A row with base 0 is never mapped (kept as a rule for tables built without an address).
 * Permissions: the window with the enable pin is writable from poll, the one with the ready pin only in irq (ARCHITECTURE 4)
 * [hypothesis H-5: the roles may be the other way round]. */
static const struct wel2_spi_win g_win[WEL2_SPI_NWIN] = {
	{ "spi3", 0x23510c000ULL, 0x4000, WEL2_SPI_P_SPI3 | WEL2_SPI_P_SIO | WEL2_SPI_P_SPI_P, true, true },
	{ "pinctrl_ap", 0x23c100000ULL, 0x4000, WEL2_SPI_P_PINCTRL, true, true },
	{ "pinctrl_nub", 0x23d1f0000ULL, 0x4000, WEL2_SPI_P_PINCTRL, false, true },
};

const struct wel2_spi_win *spi_windows_table(unsigned i)
{
	return i < WEL2_SPI_NWIN ? &g_win[i] : 0;
}

const char *spi_windows_mode_name(enum wel2_spi_mode m)
{
	switch (m) {
	case WEL2_SPI_PROBE: return "probe";
	case WEL2_SPI_POLL:  return "poll";
	case WEL2_SPI_IRQ:   return "irq";
	default:             return "off";
	}
}

/* ---- parser ------------------------------------------------------------------------------------------------------- */

/* Token [t, t+n) equals the string s. */
static bool tok_eq(const char *t, unsigned n, const char *s)
{
	unsigned i = 0;

	while (i < n && s[i] && t[i] == s[i])
		i++;
	return i == n && !s[i];
}

/* Token starts with the string s; returns the length of s or 0. */
static unsigned tok_key(const char *t, unsigned n, const char *s)
{
	unsigned i = 0;

	while (s[i] && i < n && t[i] == s[i])
		i++;
	return s[i] ? 0 : i;
}

/* Hex value of [v, v+n), with or without a 0x prefix; at least one digit, at most 8. */
static bool hex_val(const char *v, unsigned n, uint32_t *out)
{
	uint32_t r = 0;
	unsigned digits = 0;

	if (n >= 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
		v += 2;
		n -= 2;
	}
	for (unsigned i = 0; i < n; i++) {
		char c = v[i];
		unsigned d;

		if (c >= '0' && c <= '9')
			d = (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f')
			d = (unsigned)(c - 'a') + 10;
		else if (c >= 'A' && c <= 'F')
			d = (unsigned)(c - 'A') + 10;
		else
			return false;
		if (++digits > 8)
			return false;
		r = (r << 4) | d;
	}
	*out = r;
	return digits != 0;
}

/* The one gate each mode accepts. */
static enum wel2_spi_gate gate_of(enum wel2_spi_mode m)
{
	switch (m) {
	case WEL2_SPI_PROBE: return WEL2_SPI_GATE_G1B;
	case WEL2_SPI_POLL:  return WEL2_SPI_GATE_G2;
	case WEL2_SPI_IRQ:   return WEL2_SPI_GATE_G5;
	default:             return WEL2_SPI_GATE_NONE;
	}
}

const char *spi_windows_parse(const char *cmdline, struct wel2_spi_cfg *cfg)
{
	bool seen_mode = false, seen_gate = false;

	cfg->mode = WEL2_SPI_OFF;
	cfg->gate = WEL2_SPI_GATE_NONE;
	cfg->powered = 0;
	cfg->have_powered = false;
	cfg->layout = 0;
	cfg->have_layout = false;
	if (!cmdline)
		return 0;
	for (const char *p = cmdline; *p;) {
		const char *t;
		unsigned n = 0, k;

		while (*p == ' ')
			p++;
		t = p;
		while (p[n] && p[n] != ' ')
			n++;
		p += n;
		if (!n || !tok_key(t, n, "wel2.spi"))
			continue;
		if ((k = tok_key(t, n, "wel2.spi="))) {
			if (seen_mode)
				return "wel2.spi given twice";
			seen_mode = true;
			if (tok_eq(t + k, n - k, "off"))
				cfg->mode = WEL2_SPI_OFF;
			else if (tok_eq(t + k, n - k, "probe"))
				cfg->mode = WEL2_SPI_PROBE;
			else if (tok_eq(t + k, n - k, "poll"))
				cfg->mode = WEL2_SPI_POLL;
			else if (tok_eq(t + k, n - k, "irq"))
				cfg->mode = WEL2_SPI_IRQ;
			else
				return "wel2.spi: bad value (off|probe|poll|irq)";
		} else if ((k = tok_key(t, n, "wel2.spi.gate="))) {
			if (seen_gate)
				return "wel2.spi.gate given twice";
			seen_gate = true;
			if (tok_eq(t + k, n - k, "G1b"))
				cfg->gate = WEL2_SPI_GATE_G1B;
			else if (tok_eq(t + k, n - k, "G2"))
				cfg->gate = WEL2_SPI_GATE_G2;
			else if (tok_eq(t + k, n - k, "G5"))
				cfg->gate = WEL2_SPI_GATE_G5;
			else
				return "wel2.spi.gate: bad value (G1b|G2|G5)";
		} else if ((k = tok_key(t, n, "wel2.spi.powered="))) {
			if (cfg->have_powered)
				return "wel2.spi.powered given twice";
			if (!hex_val(t + k, n - k, &cfg->powered))
				return "wel2.spi.powered: bad value (hex mask)";
			if (cfg->powered & ~WEL2_SPI_POWERED_ALL)
				return "wel2.spi.powered: bits outside the four blocks (0xf)";
			cfg->have_powered = true;
		} else if ((k = tok_key(t, n, "wel2.spi.layout="))) {
			if (cfg->have_layout)
				return "wel2.spi.layout given twice";
			if (!hex_val(t + k, n - k, &cfg->layout))
				return "wel2.spi.layout: bad value (hex)";
			cfg->have_layout = true;
		} else {
			return "wel2.spi: unknown option";
		}
	}
	if (cfg->mode == WEL2_SPI_OFF) {
		if (seen_gate || cfg->have_powered || cfg->have_layout)
			return "wel2.spi.gate / .powered / .layout without wel2.spi=probe|poll|irq";
		return 0;
	}
	if (cfg->gate != gate_of(cfg->mode))
		return cfg->mode == WEL2_SPI_PROBE ? "wel2.spi=probe refused: gate G1b needs the deliberate token wel2.spi.gate=G1b"
		     : cfg->mode == WEL2_SPI_POLL  ? "wel2.spi=poll refused: gate G2 (register writes) needs the deliberate token wel2.spi.gate=G2"
		                                   : "wel2.spi=irq refused: gate G5 needs the deliberate token wel2.spi.gate=G5";
	if (!cfg->have_powered)
		return "wel2.spi needs wel2.spi.powered=<mask> (the loader's PMGR power check): refusing to guess";
	if (cfg->mode != WEL2_SPI_PROBE && cfg->powered != WEL2_SPI_POWERED_ALL)
		return "wel2.spi=poll|irq refused: wel2.spi.powered must have all four blocks (0xf)";
	return 0;
}

/* ---- windows ------------------------------------------------------------------------------------------------------ */

unsigned spi_windows_select_rows(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab, unsigned n,
				 const struct wel2_spi_win *out[WEL2_SPI_NWIN])
{
	unsigned k = 0;

	if (cfg->mode == WEL2_SPI_OFF)
		return 0;
	for (unsigned i = 0; i < n && i < WEL2_SPI_NWIN; i++)
		if (tab[i].base && (cfg->powered & tab[i].need) == tab[i].need)
			out[k++] = &tab[i];
	return k;
}

unsigned spi_windows_select(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *out[WEL2_SPI_NWIN])
{
	return spi_windows_select_rows(cfg, g_win, WEL2_SPI_NWIN, out);
}

bool spi_windows_is_rw(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *w)
{
	if (cfg->gate != gate_of(cfg->mode))
		return false;
	return (cfg->mode == WEL2_SPI_POLL && w->wr_poll) || (cfg->mode == WEL2_SPI_IRQ && w->wr_irq);
}

int spi_windows_map_rows(struct wel2_pt *pt, const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab, unsigned n,
			 unsigned *used_before, unsigned *used_after)
{
	const struct wel2_spi_win *sel[WEL2_SPI_NWIN];
	unsigned nsel;
	int rc = 0;

	if (used_before)
		*used_before = pt->used;
	if (used_after)
		*used_after = pt->used;
	if (cfg->mode == WEL2_SPI_OFF)
		return 0;
	if (cfg->gate != gate_of(cfg->mode) || !cfg->have_powered ||
	    (cfg->mode != WEL2_SPI_PROBE && cfg->powered != WEL2_SPI_POWERED_ALL))
		return WEL2_SPI_E_MODE;
	for (unsigned i = 0; i < n; i++)
		if (!tab[i].base && spi_windows_is_rw(cfg, &tab[i]))
			return WEL2_SPI_E_UNKNOWN;
	nsel = spi_windows_select_rows(cfg, tab, n, sel);
	if (!nsel)
		return WEL2_SPI_E_NONE;
	for (unsigned i = 0; i < nsel; i++)
		if ((sel[i]->base & (GRANULE - 1)) || (sel[i]->size & (GRANULE - 1)) || !sel[i]->size)
			return WEL2_SPI_E_ALIGN;
	for (unsigned i = 0; i < nsel && !rc; i++) {
		if (spi_windows_is_rw(cfg, sel[i]) ? wel2_s2_map_dev_rw(pt, sel[i]->base, sel[i]->size)
		                                    : wel2_s2_map_dev_ro(pt, sel[i]->base, sel[i]->size))
			/* a refusal with the pool at its limit is exhaustion; anything else is a bad placement */
			rc = pt->used >= pt->ntables ? WEL2_SPI_E_POOL : WEL2_SPI_E_MAP;
	}
	if (used_after)
		*used_after = pt->used;
	return rc;
}

int spi_windows_map(struct wel2_pt *pt, const struct wel2_spi_cfg *cfg, unsigned *used_before, unsigned *used_after)
{
	return spi_windows_map_rows(pt, cfg, g_win, WEL2_SPI_NWIN, used_before, used_after);
}

int spi_windows_gfdt_fill_rows(struct wel2_gfdt_spi *out, const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab,
			       unsigned n)
{
	const struct wel2_spi_win *sel[WEL2_SPI_NWIN];
	unsigned nsel;
	unsigned char *b = (unsigned char *)out;

	if (!out || !cfg || !tab)
		return -1;
	for (unsigned i = 0; i < sizeof(*out); i++)      /* no memset in the freestanding layer */
		((volatile unsigned char *)b)[i] = 0;
	nsel = spi_windows_select_rows(cfg, tab, n, sel);
	if (!nsel)
		return 0;
	for (unsigned i = 0; i < nsel; i++) {
		out->win[i].name = sel[i]->name;
		out->win[i].base = sel[i]->base;
		out->win[i].size = sel[i]->size;
	}
	out->nwin = nsel;
	out->mode = spi_windows_mode_name(cfg->mode);
	out->powered = cfg->powered;
	out->have_layout = cfg->have_layout;
	out->layout = cfg->layout;
	out->pin_enable = WEL2_SPI_PIN_ENABLE;
	out->pin_ready = WEL2_SPI_PIN_READY;
	out->ctl_enable = WEL2_SPI_PIN_ENABLE_CTL;
	out->ctl_ready = WEL2_SPI_PIN_READY_CTL;
	out->regmap = WEL2_SPI_REGMAP;
	return 0;
}

int spi_windows_gfdt_fill(struct wel2_gfdt_spi *out, const struct wel2_spi_cfg *cfg)
{
	return spi_windows_gfdt_fill_rows(out, cfg, g_win, WEL2_SPI_NWIN);
}
