// SPDX-License-Identifier: MIT
/* Watari EL2 - USB windows, gate G1b (see include/wel2_usb.h). Plain C, no libc: runs in the layer and builds for the host. */
#include "wel2_usb.h"
#include "wel2_maps.h"
#include "wel2_pt.h"

#define GRANULE 0x4000ULL

/* The G3 (DART bypass, running xHCI) code paths are reachable only in a test build. Every gate below tests G3_BUILD first. */
#ifdef WEL2_USB_G3_TEST
#define G3_BUILD 1
#else
#define G3_BUILD 0
#endif

bool usb_windows_g3_build(void)
{
	return G3_BUILD;
}

const char *usb_windows_g3_marker(void)
{
#ifdef WEL2_USB_G3_TEST
	return "WEL2-USB-G3-TEST-BUILD";
#else
	return 0;
#endif
}

/* The window table (absolute addresses as data, no offset arithmetic). Sizes: DWC3 0x1_0000 = four 16 KB granules, DART 0x4000.
 * [verified: re/usb-route.md 1.2; the same addresses are in tools/m3a/ehw2.py DWC3 / DARTS and in the bench model, patch 0010] */
static const struct wel2_usb_win g_win[2][WEL2_USB_NWIN] = {
	{
		{ "dwc3", 0x382280000ULL, 0x10000, 0 },
		{ "dart0", 0x382f00000ULL, 0x4000, 1 },
		{ "dart1", 0x382f80000ULL, 0x4000, 2 },
	},
	{
		{ "dwc3", 0x502280000ULL, 0x10000, 0 },
		{ "dart0", 0x502f00000ULL, 0x4000, 1 },
		{ "dart1", 0x502f80000ULL, 0x4000, 2 },
	},
};

/* Controller 1 only, the sizes rounded to the 16 KB granule [verified: t8103.dtsi as cited by docs/adr/draft-usb-host-ladder.md,
 * rung C]. Block 0: they need the usb-drd power bit. */
static const struct wel2_usb_win g_phy[WEL2_USB_NPHY] = {
	{ "usb2phy", 0x502a90000ULL, 0x4000, 0 },
	{ "pipe", 0x502a84000ULL, 0x4000, 0 },
};

const struct wel2_usb_win *usb_windows_phy_table(unsigned i)
{
	return i >= WEL2_USB_NPHY ? 0 : &g_phy[i];
}

const struct wel2_usb_win *usb_windows_table(unsigned ctl, unsigned i)
{
	return ctl > 1 || i >= WEL2_USB_NWIN ? 0 : &g_win[ctl][i];
}

const char *usb_windows_mode_name(enum wel2_usb_mode m)
{
	switch (m) {
	case WEL2_USB_PROBE: return "probe";
	case WEL2_USB_HOST:  return "host";
	case WEL2_USB_DMA:   return "dma";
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

/* Token starts with the string s (a key such as "wel2.usb.ctl="); returns the length of s or 0. */
static unsigned tok_key(const char *t, unsigned n, const char *s)
{
	unsigned i = 0;

	while (s[i] && i < n && t[i] == s[i])
		i++;
	return s[i] ? 0 : i;
}

/* Hex value of [v, v+n), with or without a 0x prefix; at least one digit, at most 8. false on anything else. */
static bool hex_val(const char *v, unsigned n, uint32_t *out)
{
	uint32_t r = 0;
	unsigned digits = 0;

	if (n >= 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) {
		v += 2;
		n -= 2;
	}
	if (!n || n > 8)
		return false;
	for (unsigned i = 0; i < n; i++, digits++) {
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
		r = (r << 4) | d;
	}
	*out = r;
	return digits > 0;
}

const char *usb_windows_parse(const char *cmdline, struct wel2_usb_cfg *cfg)
{
	bool seen_mode = false, seen_ctl = false, seen_powered = false;
	bool have_mode_val = false, seen_gate = false, seen_dmatype = false;
	bool seen_rung = false, seen_phy = false;

	cfg->mode = WEL2_USB_OFF;
	cfg->ctl = 0;
	cfg->powered = 0;
	cfg->have_powered = false;
	cfg->gate_g2 = false;
	cfg->gate_g3 = false;
	cfg->gate_g5 = false;
	cfg->noncoherent = false;
	cfg->rung = 0;
	cfg->phy_host = false;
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
		if (!n)
			continue;
		if (!tok_key(t, n, "wel2.usb"))
			continue;
		if ((k = tok_key(t, n, "wel2.usb="))) {
			const char *v = t + k;
			unsigned vn = n - k;

			if (seen_mode)
				return "wel2.usb given twice";
			seen_mode = true;
			if (tok_eq(v, vn, "off")) {
				cfg->mode = WEL2_USB_OFF;
			} else if (tok_eq(v, vn, "probe")) {
				cfg->mode = WEL2_USB_PROBE;
				have_mode_val = true;
			} else if (tok_eq(v, vn, "host")) {
				cfg->mode = WEL2_USB_HOST;
				have_mode_val = true;
			} else if (tok_eq(v, vn, "dma")) {
				if (!G3_BUILD)
					return "wel2.usb=dma refused: gate G3 (DART bypass and DMA) is not implemented in this build (G3 test build only)";
				cfg->mode = WEL2_USB_DMA;
				have_mode_val = true;
			} else {
				return "wel2.usb: bad value (off|probe|host)";
			}
		} else if ((k = tok_key(t, n, "wel2.usb.ctl="))) {
			if (seen_ctl)
				return "wel2.usb.ctl given twice";
			seen_ctl = true;
			if (n - k != 1 || (t[k] != '0' && t[k] != '1'))
				return "wel2.usb.ctl: bad value (0|1)";
			cfg->ctl = (unsigned)(t[k] - '0');
		} else if ((k = tok_key(t, n, "wel2.usb.powered="))) {
			uint32_t m;

			if (seen_powered)
				return "wel2.usb.powered given twice";
			seen_powered = true;
			if (!hex_val(t + k, n - k, &m))
				return "wel2.usb.powered: bad value (hex mask)";
			if (m & ~WEL2_USB_POWERED_ALL)
				return "wel2.usb.powered: bits outside the three blocks (0x7)";
			cfg->powered = m;
			cfg->have_powered = true;
		} else if ((k = tok_key(t, n, "wel2.usb.gate="))) {
			if (seen_gate)
				return "wel2.usb.gate given twice";
			seen_gate = true;
			if (tok_eq(t + k, n - k, "G2")) {
				cfg->gate_g2 = true;
			} else if (tok_eq(t + k, n - k, "G3")) {
				if (!G3_BUILD)
					return "wel2.usb.gate=G3 refused: gate G3 (DART bypass and DMA) is not implemented in this build";
				cfg->gate_g3 = true;
			} else if (tok_eq(t + k, n - k, "G5")) {
				if (!G3_BUILD)
					return "wel2.usb.gate=G5 refused: gate G5 (DART bypass, USB install target) is not implemented in this build";
				cfg->gate_g5 = true;
			} else {
				return "wel2.usb.gate: bad value (G2 with wel2.usb=host, G3|G5 with wel2.usb=dma)";
			}
		} else if ((k = tok_key(t, n, "wel2.usb.dmatype="))) {
			if (seen_dmatype)
				return "wel2.usb.dmatype given twice";
			seen_dmatype = true;
			if (tok_eq(t + k, n - k, "noncoherent"))
				cfg->noncoherent = true;
			else if (!tok_eq(t + k, n - k, "coherent"))
				return "wel2.usb.dmatype: bad value (coherent|noncoherent)";
		} else if ((k = tok_key(t, n, "wel2.usb.rung="))) {
			static const char *const rungs[] = { "A", "B", "C", "all" };

			if (seen_rung)
				return "wel2.usb.rung given twice";
			seen_rung = true;
			if (!G3_BUILD)
				return "wel2.usb.rung refused: the G3 ladder is not implemented in this build";
			for (unsigned i = 0; i < 4; i++)
				if (tok_eq(t + k, n - k, rungs[i]))
					cfg->rung = rungs[i];
			if (!cfg->rung)
				return "wel2.usb.rung: bad value (A|B|C|all)";
		} else if ((k = tok_key(t, n, "wel2.usb.phy="))) {
			if (seen_phy)
				return "wel2.usb.phy given twice";
			seen_phy = true;
			if (!G3_BUILD)
				return "wel2.usb.phy refused: the G3 ladder is not implemented in this build";
			if (!tok_eq(t + k, n - k, "host"))
				return "wel2.usb.phy: bad value (host)";
			cfg->phy_host = true;
		} else {
			return "wel2.usb: unknown option";
		}
	}
	if ((seen_rung || seen_phy) && (cfg->mode != WEL2_USB_DMA || !cfg->gate_g3 || cfg->gate_g5))
		return "wel2.usb.rung / .phy refused: the ladder needs wel2.usb=dma with wel2.usb.gate=G3";
	if ((seen_rung || seen_phy) && (!seen_ctl || cfg->ctl != 1))
		return "wel2.usb.rung / .phy refused: the ladder is controller 1 only, give wel2.usb.ctl=1";
	if (cfg->rung && cfg->rung[0] == 'C' && !cfg->phy_host)
		return "wel2.usb.rung=C refused: it needs wel2.usb.phy=host";
	if (cfg->phy_host && cfg->rung && (cfg->rung[0] == 'A' || cfg->rung[0] == 'B'))
		return "wel2.usb.phy=host refused with rung A or B: they never touch the PHY";
	if (seen_dmatype && cfg->mode != WEL2_USB_DMA)
		return "wel2.usb.dmatype refused: it is accepted only together with wel2.usb=dma";
	if (!have_mode_val) {
		if (seen_gate)
			return "wel2.usb.gate refused: it is accepted only together with wel2.usb=host";
		if (seen_ctl || seen_powered)
			return "wel2.usb.ctl / wel2.usb.powered without wel2.usb=probe|host";
		return 0;                                      /* off: nothing else is looked at */
	}
	if (cfg->mode == WEL2_USB_PROBE && seen_gate)
		return "wel2.usb.gate refused: it is accepted only together with wel2.usb=host (not with probe)";
	if (cfg->mode == WEL2_USB_HOST && (cfg->gate_g3 || cfg->gate_g5))
		return "wel2.usb.gate=G3|G5 refused with wel2.usb=host (host is gate G2)";
	if (cfg->mode == WEL2_USB_HOST && !cfg->gate_g2)
		return "wel2.usb=host refused: gate G2 (DWC3 register writes) needs the deliberate token wel2.usb.gate=G2";
	if (cfg->mode == WEL2_USB_DMA && (!(cfg->gate_g3 || cfg->gate_g5) || cfg->gate_g2))
		return "wel2.usb=dma refused: gate G3 or G5 (DART bypass and DMA) needs the deliberate token wel2.usb.gate=G3 or G5";
	if (!cfg->have_powered && cfg->mode == WEL2_USB_DMA)
		return "wel2.usb=dma needs wel2.usb.powered=0x7 (the loader's ADT power check): refusing to guess";
	if (cfg->mode == WEL2_USB_DMA && cfg->powered != WEL2_USB_POWERED_ALL)
		return "wel2.usb=dma refused: wel2.usb.powered must have the DWC3 bit and both DART bits set (0x7)";
	if (!cfg->have_powered)
		return cfg->mode == WEL2_USB_HOST
		    ? "wel2.usb=host needs wel2.usb.powered=0x7 (the loader's ADT power check): refusing to guess"
		    : "wel2.usb=probe needs wel2.usb.powered=<mask> (the loader's ADT power check): refusing to guess";
	if (cfg->mode == WEL2_USB_HOST && cfg->powered != WEL2_USB_POWERED_ALL)
		return "wel2.usb=host refused: wel2.usb.powered must have the DWC3 bit and both DART bits set (0x7)";
	return 0;
}

/* ---- windows ------------------------------------------------------------------------------------------------------ */

/* The one place that says what a G3 or G5 configuration is (G5: same windows as G3, G5-ARCHITECTURE; gate token only differs). */
static bool dma_allowed(const struct wel2_usb_cfg *cfg)
{
	return G3_BUILD && cfg->mode == WEL2_USB_DMA && (cfg->gate_g3 || cfg->gate_g5) && cfg->powered == WEL2_USB_POWERED_ALL;
}

static bool phy_allowed(const struct wel2_usb_cfg *cfg)
{
	return dma_allowed(cfg) && cfg->gate_g3 && !cfg->gate_g5 && cfg->ctl == 1 && cfg->phy_host;
}

unsigned usb_windows_select(const struct wel2_usb_cfg *cfg, const struct wel2_usb_win *out[WEL2_USB_NWIN_MAX])
{
	unsigned n = 0;

	if (cfg->mode == WEL2_USB_OFF || cfg->ctl > 1)
		return 0;
	for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
		const struct wel2_usb_win *w = &g_win[cfg->ctl][i];

		if (cfg->powered & (1u << w->block))
			out[n++] = w;
	}
	if (phy_allowed(cfg))
		for (unsigned i = 0; i < WEL2_USB_NPHY; i++)
			out[n++] = &g_phy[i];
	return n;
}

bool usb_windows_is_rw(const struct wel2_usb_cfg *cfg, const struct wel2_usb_win *w)
{
	return (cfg->mode == WEL2_USB_HOST && cfg->gate_g2 && w->block == 0) || dma_allowed(cfg);
}

int usb_windows_map(struct wel2_pt *pt, const struct wel2_usb_cfg *cfg, unsigned *used_before, unsigned *used_after)
{
	const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
	unsigned n;
	int rc = 0;

	if (used_before)
		*used_before = pt->used;
	if (cfg->mode == WEL2_USB_OFF) {
		if (used_after)
			*used_after = pt->used;
		return 0;
	}
	if (cfg->mode != WEL2_USB_PROBE && !(cfg->mode == WEL2_USB_HOST && cfg->gate_g2) && !dma_allowed(cfg))
		return WEL2_USB_E_MODE;
	n = usb_windows_select(cfg, sel);
	if (!n)
		return WEL2_USB_E_NONE;
	for (unsigned i = 0; i < n; i++)
		if ((sel[i]->base & (GRANULE - 1)) || (sel[i]->size & (GRANULE - 1)) || !sel[i]->size)
			return WEL2_USB_E_ALIGN;
	for (unsigned i = 0; i < n && !rc; i++) {
		if (usb_windows_is_rw(cfg, sel[i]) ? wel2_s2_map_dev_rw(pt, sel[i]->base, sel[i]->size)
		                                    : wel2_s2_map_dev_ro(pt, sel[i]->base, sel[i]->size))
			/* a refusal with the pool at its limit is exhaustion; anything else is a bad placement */
			rc = pt->used >= pt->ntables ? WEL2_USB_E_POOL : WEL2_USB_E_MAP;
	}
	if (used_after)
		*used_after = pt->used;
	return rc;
}

int usb_windows_gfdt_fill(struct wel2_gfdt_usb *out, const struct wel2_usb_cfg *cfg)
{
	const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
	unsigned n;

	if (!out || !cfg)
		return -1;
	*out = (struct wel2_gfdt_usb){ 0 };
	n = usb_windows_select(cfg, sel);
	if (!n)
		return 0;
	for (unsigned i = 0; i < n; i++) {
		out->win[i].name = sel[i]->name;
		out->win[i].base = sel[i]->base;
		out->win[i].size = sel[i]->size;
	}
	out->nwin = n;
	out->mode = usb_windows_mode_name(cfg->mode);
	if (cfg->mode == WEL2_USB_DMA)
		out->dma_type = cfg->noncoherent ? "noncoherent" : "coherent";
	out->ctl = cfg->ctl;
	out->gsiv = WEL2_USB_GSIV_OF(cfg->ctl);
	out->powered = cfg->powered;
	out->rung = cfg->rung;
	out->phy = phy_allowed(cfg) ? "host" : 0;
	return 0;
}
