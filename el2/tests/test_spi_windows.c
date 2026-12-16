/* SPDX-License-Identifier: MIT */
/* Host tests: watari-spi-kbd task K-5 (boot/spi_windows.c, the /watari-spi-kbd node of the guest FDT). TEST-STRATEGY 4.4:
 * first test (TDD) = an empty command line is off. S1 (off is byte-identical), S2 (window modes), S3 (the FDT node) at the
 * level of the tables and the blob. The nub pin controller is the real table row (0x23d1f0000, verified from the t8103 device tree);
 * the synthetic NUB_TEST_PA is kept only for the alignment test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "fdt.h"
#include "wel2_spi.h"
#include "wel2_usb.h"
#include "wel2_maps.h"
#include "wel2_pt.h"
#include "wel2_fdt_build.h"
#include "wel2_intr_map.h"

#define GRAN WEL2_GRAN_16K
#define NTAB (WEL2_S2_POOL_BYTES / 16384u)
#define SPI3_PA   0x23510c000ULL
#define AP_PA     0x23c100000ULL
#define NUB_PA    0x23d1f0000ULL
#define NUB_TEST_PA 0x23e000000ULL          /* synthetic, alignment test only */

static uint8_t POOL[WEL2_S2_POOL_BYTES] __attribute__((aligned(16384)));
static uint8_t POOL2[WEL2_S2_POOL_BYTES] __attribute__((aligned(16384)));

static const struct wel2_range M1_RAM[2] = { { 0x802000000ULL, 0x100000000ULL }, { 0x980000000ULL, 0x40000000ULL } };

static void m1_tables(struct wel2_pt *pt, uint8_t *pool)
{
	memset(pool, 0, WEL2_S2_POOL_BYTES);
	CHECK_EQ(wel2_pt_init(pt, pool, WEL2_S2_POOL_BYTES, GRAN, 36), 0);
	CHECK_EQ(wel2_s2_build_ram(pt, M1_RAM, 2), 0);
}

static struct wel2_spi_cfg parse_ok(const char *s)
{
	struct wel2_spi_cfg c;
	const char *e = spi_windows_parse(s, &c);

	CHECK(e == NULL);
	if (e)
		printf("      parse of \"%s\": %s\n", s, e);
	return c;
}

static const char *parse_err(const char *s)
{
	struct wel2_spi_cfg c;
	const char *e = spi_windows_parse(s, &c);

	CHECK(e != NULL);
	if (!e) {
		printf("      \"%s\" was accepted\n", s);
		return "";
	}
	return e;
}

#define PROBE "wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf"
#define POLL  "wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf"
#define IRQ   "wel2.spi=irq wel2.spi.gate=G5 wel2.spi.powered=0xf"

/* ---- parser ------------------------------------------------------------------------------------------------------- */

static void t_parse_default_off(void)
{
	const char *lines[] = { "", "   ", "wel2.hold=1 wel2.usb=probe", "wel2.spi=off", "wel2.sp=probe", NULL };

	for (unsigned i = 0; i < 6; i++) {
		struct wel2_spi_cfg c;

		memset(&c, 0xff, sizeof(c));
		CHECK(spi_windows_parse(lines[i], &c) == NULL);
		CHECK_EQ(c.mode, WEL2_SPI_OFF);
		CHECK_EQ(c.gate, WEL2_SPI_GATE_NONE);
		CHECK(!c.have_powered && !c.have_layout);
	}
}

static void t_parse_modes(void)
{
	struct wel2_spi_cfg c;

	c = parse_ok(PROBE);
	CHECK_EQ(c.mode, WEL2_SPI_PROBE);
	CHECK_EQ(c.gate, WEL2_SPI_GATE_G1B);
	CHECK_EQ(c.powered, 0xf);
	CHECK(!c.have_layout);
	c = parse_ok(POLL);
	CHECK(c.mode == WEL2_SPI_POLL && c.gate == WEL2_SPI_GATE_G2);
	c = parse_ok(IRQ);
	CHECK(c.mode == WEL2_SPI_IRQ && c.gate == WEL2_SPI_GATE_G5);
	/* any order and position; layout; a probe with a partial mask */
	c = parse_ok("wel2.spi.layout=0x1f wel2.hold=1 wel2.spi.powered=8 wel2.spi.gate=G1b wel2.spi=probe");
	CHECK(c.mode == WEL2_SPI_PROBE && c.have_layout);
	CHECK_EQ(c.layout, 0x1f);
	CHECK_EQ(c.powered, 8);
}

static void t_parse_refusals(void)
{
	const char *e;

	/* each mode needs exactly its own gate */
	e = parse_err("wel2.spi=probe wel2.spi.powered=0xf");
	CHECK(strstr(e, "G1b") != NULL);
	e = parse_err("wel2.spi=poll wel2.spi.powered=0xf");
	CHECK(strstr(e, "G2") != NULL);
	e = parse_err("wel2.spi=irq wel2.spi.powered=0xf");
	CHECK(strstr(e, "G5") != NULL);
	parse_err("wel2.spi=probe wel2.spi.gate=G2 wel2.spi.powered=0xf");
	parse_err("wel2.spi=poll wel2.spi.gate=G1b wel2.spi.powered=0xf");
	parse_err("wel2.spi=poll wel2.spi.gate=G5 wel2.spi.powered=0xf");
	parse_err("wel2.spi=irq wel2.spi.gate=G2 wel2.spi.powered=0xf");
	parse_err("wel2.spi=poll wel2.spi.gate=g2 wel2.spi.powered=0xf");
	parse_err("wel2.spi=poll wel2.spi.gate= wel2.spi.powered=0xf");
	parse_err("wel2.spi=poll wel2.spi.gate=G2x wel2.spi.powered=0xf");
	/* powered: missing, incomplete for a writing mode, out of range, malformed */
	e = parse_err("wel2.spi=probe wel2.spi.gate=G1b");
	CHECK(strstr(e, "powered") != NULL);
	for (unsigned m = 0; m < 0xf; m++) {
		char buf[96];

		snprintf(buf, sizeof(buf), "wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0x%x", m);
		e = parse_err(buf);
		CHECK(strstr(e, "powered") != NULL);
		snprintf(buf, sizeof(buf), "wel2.spi=irq wel2.spi.gate=G5 wel2.spi.powered=0x%x", m);
		parse_err(buf);
	}
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x1f");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xg");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x10000000f");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf wel2.spi.layout=");
	parse_err("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf wel2.spi.layout=zz");
	/* duplicates and unknown options */
	parse_err(PROBE " wel2.spi=probe");
	parse_err(PROBE " wel2.spi=off");
	parse_err(PROBE " wel2.spi.gate=G1b");
	parse_err(PROBE " wel2.spi.powered=0xf");
	parse_err(PROBE " wel2.spi.layout=1 wel2.spi.layout=1");
	parse_err(PROBE " wel2.spix=1");
	parse_err("wel2.spi.ctl=1");
	parse_err("wel2.spifoo");
	parse_err("wel2.spi=bogus");
	parse_err("wel2.spi=");
	parse_err("wel2.spi=pol");                                    /* a command line cut at 255 characters */
	/* any token with mode off */
	parse_err("wel2.spi.gate=G1b");
	parse_err("wel2.spi.powered=0xf");
	parse_err("wel2.spi.layout=1");
	parse_err("wel2.spi=off wel2.spi.gate=G2");
	parse_err("wel2.spi=off wel2.spi.powered=0xf");
	parse_err("wel2.spi=off wel2.spi.layout=1");
}

/* ---- the table ---------------------------------------------------------------------------------------------------- */

static void t_table(void)
{
	const struct wel2_spi_win *s = spi_windows_table(0), *a = spi_windows_table(1), *n = spi_windows_table(2);

	CHECK(s && a && n && spi_windows_table(3) == NULL);
	if (!(s && a && n))
		return;
	CHECK(!strcmp(s->name, "spi3") && !strcmp(a->name, "pinctrl_ap") && !strcmp(n->name, "pinctrl_nub"));
	CHECK_EQ(s->base, SPI3_PA);
	CHECK_EQ(a->base, AP_PA);
	CHECK_EQ(n->base, NUB_PA);
	CHECK((n->base & 0x3fff) == 0);
	CHECK_EQ(s->size, 0x4000);
	CHECK_EQ(a->size, 0x4000);
	CHECK_EQ(n->size, 0x4000);
	CHECK((s->base & 0x3fff) == 0 && (a->base & 0x3fff) == 0);
	CHECK_EQ(s->need, WEL2_SPI_P_SPI3 | WEL2_SPI_P_SIO | WEL2_SPI_P_SPI_P);
	CHECK_EQ(a->need, WEL2_SPI_P_PINCTRL);
	CHECK_EQ(n->need, WEL2_SPI_P_PINCTRL);
	CHECK(s->wr_poll && s->wr_irq && a->wr_poll && a->wr_irq);
	CHECK(!n->wr_poll && n->wr_irq);
	/* never a PMGR, SIO, DART or DMA block in the table */
	for (unsigned i = 0; i < WEL2_SPI_NWIN; i++) {
		const struct wel2_spi_win *w = spi_windows_table(i);
		static const uint64_t forbidden[] = { 0x23b700000ULL, 0x23d280000ULL, 0x235004000ULL };

		for (unsigned k = 0; k < 3 && w->base; k++)
			CHECK(!(w->base <= forbidden[k] && forbidden[k] < w->base + w->size));
	}
}

static uint64_t leaf(const struct wel2_pt *pt, uint64_t a)
{
	uint64_t at;

	return wel2_pt_walk(pt, a, 0, &at, 0) ? at : ~0ULL;
}

#define S2AP(at)    (((at) >> 6) & 3)
#define MEMATTR(at) (((at) >> 2) & 0xf)
#define XN(at)      (((at) >> 54) & 1)

static void check_win(const struct wel2_pt *pt, uint64_t base, unsigned s2ap)
{
	uint64_t at = leaf(pt, base);

	CHECK(at != ~0ULL);
	CHECK_EQ(S2AP(at), s2ap);
	CHECK_EQ(MEMATTR(at), 0);
	CHECK_EQ(XN(at), 1);
	CHECK(leaf(pt, base - 0x4000) == ~0ULL && leaf(pt, base + 0x4000) == ~0ULL);
}

/* ---- mapping ------------------------------------------------------------------------------------------------------ */

static void t_off_is_untouched(void)
{
	struct wel2_pt a, b;
	const char *lines[] = { "", "wel2.spi=off", "wel2.hold=1" };

	m1_tables(&a, POOL);
	for (unsigned i = 0; i < 3; i++) {
		struct wel2_spi_cfg off = parse_ok(lines[i]);
		struct wel2_gfdt_spi g;
		unsigned ub = 99, ua = 98;

		m1_tables(&b, POOL2);
		CHECK_EQ(spi_windows_map(&b, &off, &ub, &ua), 0);
		CHECK_EQ(ub, ua);
		CHECK_EQ(b.used, a.used);
		/* S1 at the host level: the whole table pool, byte for byte (the entries hold the pool's own addresses, so compare
		 * after rebasing table descriptors) */
		{
			const uint64_t *x = (const uint64_t *)POOL, *y = (const uint64_t *)POOL2;
			uint64_t bad = 0;

			for (size_t k = 0; k < WEL2_S2_POOL_BYTES / 8; k++) {
				uint64_t vx = x[k], vy = y[k];
				uint64_t oa = vx & WEL2_PTE_OA_MASK(GRAN);

				if ((vx & 3) == 3 && oa >= (uintptr_t)POOL && oa < (uintptr_t)POOL + WEL2_S2_POOL_BYTES)
					vx = vx - (uintptr_t)POOL + (uintptr_t)POOL2;
				bad += vx != vy;
			}
			CHECK_EQ(bad, 0);
		}
		CHECK_EQ(spi_windows_gfdt_fill(&g, &off), 0);
		CHECK_EQ(g.nwin, 0);
	}
	/* stricter: the same pool buffer, snapshot before and after: not one byte changes */
	{
		struct wel2_spi_cfg off = parse_ok("wel2.spi=off");
		static uint8_t SNAP[WEL2_S2_POOL_BYTES];

		m1_tables(&b, POOL);
		memcpy(SNAP, POOL, sizeof(SNAP));
		CHECK_EQ(spi_windows_map(&b, &off, NULL, NULL), 0);
		CHECK(memcmp(SNAP, POOL, sizeof(SNAP)) == 0);
	}
}

static void t_probe_read_only(void)
{
	struct wel2_pt pt;
	struct wel2_spi_cfg c = parse_ok(PROBE);
	unsigned ub = 0, ua = 0;

	m1_tables(&pt, POOL);
	CHECK(leaf(&pt, SPI3_PA) == ~0ULL && leaf(&pt, AP_PA) == ~0ULL);
	CHECK_EQ(spi_windows_map(&pt, &c, &ub, &ua), 0);
	CHECK(ua - ub <= 2);
	check_win(&pt, SPI3_PA, 1);
	check_win(&pt, AP_PA, 1);
	check_win(&pt, NUB_PA, 1);
	CHECK(leaf(&pt, 0x235004000ULL) == ~0ULL);                     /* the SIO DART */
	CHECK(leaf(&pt, 0x23b700000ULL) == ~0ULL);                     /* PMGR */
	{
		uint64_t pa, at = leaf(&pt, 0x802000000ULL);

		CHECK(at != ~0ULL && S2AP(at) == 3 && MEMATTR(at) == 0xf);
		CHECK(wel2_pt_walk(&pt, SPI3_PA + 0x10, &pa, 0, 0) && pa == SPI3_PA + 0x10);
	}
}

static void t_poll_roles(void)
{
	struct wel2_pt pt;
	struct wel2_spi_cfg c = parse_ok(POLL);

	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), 0);
	check_win(&pt, SPI3_PA, 3);
	check_win(&pt, AP_PA, 3);
}

/* The real table (a copy, so a test can alter a row). */
static void full_table(struct wel2_spi_win t[WEL2_SPI_NWIN])
{
	for (unsigned i = 0; i < WEL2_SPI_NWIN; i++)
		t[i] = *spi_windows_table(i);
}

static void t_nub_roles(void)
{
	static const struct { const char *args; unsigned spi, ap, nub; } want[] = {
		{ PROBE, 1, 1, 1 }, { POLL, 3, 3, 1 }, { IRQ, 3, 3, 3 },
	};
	struct wel2_spi_win t[WEL2_SPI_NWIN];

	full_table(t);
	for (unsigned i = 0; i < 3; i++) {
		struct wel2_pt pt;
		struct wel2_spi_cfg c = parse_ok(want[i].args);

		m1_tables(&pt, POOL);
		CHECK_EQ(spi_windows_map_rows(&pt, &c, t, WEL2_SPI_NWIN, NULL, NULL), 0);
		check_win(&pt, SPI3_PA, want[i].spi);
		check_win(&pt, AP_PA, want[i].ap);
		check_win(&pt, NUB_PA, want[i].nub);
		CHECK(pt.used < pt.ntables);
	}
}

static void t_irq_maps_the_nub(void)
{
	/* the nub row has a real address now: irq (with its G5 gate token, checked by the parser) maps it read-write */
	struct wel2_pt pt;
	struct wel2_spi_cfg c = parse_ok(IRQ);

	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), 0);
	check_win(&pt, SPI3_PA, 3);
	check_win(&pt, AP_PA, 3);
	check_win(&pt, NUB_PA, 3);
}

static void t_unknown_row_refused(void)
{
	/* a row without an address is still refused where it would be writable, and nothing is mapped */
	struct wel2_spi_win t[WEL2_SPI_NWIN];
	struct wel2_pt pt;
	struct wel2_spi_cfg c = parse_ok(IRQ);
	unsigned before;

	full_table(t);
	t[2].base = 0;
	m1_tables(&pt, POOL);
	before = pt.used;
	CHECK_EQ(spi_windows_map_rows(&pt, &c, t, WEL2_SPI_NWIN, NULL, NULL), WEL2_SPI_E_UNKNOWN);
	CHECK_EQ(pt.used, before);
	CHECK(leaf(&pt, SPI3_PA) == ~0ULL && leaf(&pt, AP_PA) == ~0ULL);
}

static void t_irq_lines_stay_denied(void)
{
	/* this build routes no keyboard interrupt: AIC 617 is default-denied */
	CHECK(intr_find(&INTR_MAP_T8103, 617) == NULL);
	CHECK(intr_exposed_vintid(&INTR_MAP_T8103, 617) == INTR_INVALID);
}

static void t_powered_selection(void)
{
	struct wel2_pt pt;
	struct wel2_spi_cfg c;

	/* pinctrl only */
	c = parse_ok("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x8");
	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, SPI3_PA) == ~0ULL && leaf(&pt, AP_PA) != ~0ULL);
	/* spi3 needs all three of its bits */
	c = parse_ok("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x7");
	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, SPI3_PA) != ~0ULL && leaf(&pt, AP_PA) == ~0ULL);
	for (unsigned m = 0; m < 7; m++) {
		char buf[96];
		const struct wel2_spi_win *sel[WEL2_SPI_NWIN];

		snprintf(buf, sizeof(buf), "wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x%x", m);
		c = parse_ok(buf);
		CHECK_EQ(spi_windows_select(&c, sel), 0);
		m1_tables(&pt, POOL);
		{
			unsigned before = pt.used;

			CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_NONE);
			CHECK_EQ(pt.used, before);
		}
	}
}

static void t_guards(void)
{
	struct wel2_pt pt;
	struct wel2_spi_cfg c = parse_ok(POLL);
	struct wel2_spi_win t[WEL2_SPI_NWIN];

	/* a mode that reached the mapper without its gate or its power mask: refused, nothing mapped */
	c.gate = WEL2_SPI_GATE_G1B;
	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_MODE);
	CHECK(leaf(&pt, SPI3_PA) == ~0ULL);
	c = parse_ok(POLL);
	c.powered = 0x7;
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_MODE);
	c = parse_ok(PROBE);
	c.have_powered = false;
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_MODE);
	/* alignment: checked for every row before the first one is mapped */
	c = parse_ok(PROBE);
	full_table(t);
	t[2].base = NUB_TEST_PA + 0x1000;
	m1_tables(&pt, POOL);
	CHECK_EQ(spi_windows_map_rows(&pt, &c, t, WEL2_SPI_NWIN, NULL, NULL), WEL2_SPI_E_ALIGN);
	CHECK(leaf(&pt, SPI3_PA) == ~0ULL);
	/* a window inside guest RAM is refused */
	{
		struct wel2_range big[] = { { 0x200000000ULL, 0x100000000ULL } };

		memset(POOL, 0, sizeof(POOL));
		CHECK_EQ(wel2_pt_init(&pt, POOL, sizeof(POOL), GRAN, 36), 0);
		CHECK_EQ(wel2_s2_build_ram(&pt, big, 1), 0);
		CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_MAP);
		CHECK_EQ(MEMATTR(leaf(&pt, SPI3_PA)), 0xf);
	}
	/* pool exhausted */
	memset(POOL, 0, sizeof(POOL));
	CHECK_EQ(wel2_pt_init(&pt, POOL, 2u * 16384u, GRAN, 36), 0);
	CHECK_EQ(wel2_s2_build_ram(&pt, M1_RAM, 1), 0);
	{
		uint64_t a = 0x600000000ULL;

		while (pt.used < pt.ntables) {
			(void)wel2_pt_map(&pt, a, a, 0x4000, 0x400);
			a += 0x2000000ULL;
		}
	}
	CHECK_EQ(spi_windows_map(&pt, &c, NULL, NULL), WEL2_SPI_E_POOL);
}

/* The pool of the real layer (WEL2_S2_POOL_BYTES) holds the M1 RAM map, the USB windows, a framebuffer shadow and the SPI
 * windows with every row known. */
static void t_pool_worst_case(void)
{
	struct wel2_pt pt;
	struct wel2_spi_win t[WEL2_SPI_NWIN];
	struct wel2_spi_cfg c = parse_ok(IRQ);
	struct wel2_usb_cfg u;

	full_table(t);
	CHECK(usb_windows_parse("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7", &u) == NULL);
	m1_tables(&pt, POOL);
	CHECK_EQ(wel2_s2_map_fb(&pt, 0x9e2570000ULL, 0x1000000ULL), 0);
	CHECK_EQ(usb_windows_map(&pt, &u, NULL, NULL), 0);
	CHECK_EQ(spi_windows_map_rows(&pt, &c, t, WEL2_SPI_NWIN, NULL, NULL), 0);
	printf("     stage-2 tables with fb + usb + spi: %u of %u\n", pt.used, pt.ntables);
	CHECK(pt.used < pt.ntables);
}

/* ---- the guest FDT ------------------------------------------------------------------------------------------------ */

static uint32_t crc32(const void *buf, size_t n)
{
	const uint8_t *p = buf;
	uint32_t c = 0xffffffffu;

	for (size_t i = 0; i < n; i++) {
		c ^= p[i];
		for (int k = 0; k < 8; k++)
			c = (c >> 1) ^ (0xedb88320u & (0u - (c & 1u)));
	}
	return ~c;
}

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static uint64_t be64(const uint8_t *p)
{
	return ((uint64_t)be32(p) << 32) | be32(p + 4);
}

struct pr {
	char node[64], name[48];
	uint8_t val[128];
	uint32_t len;
};
struct col {
	struct pr p[256];
	unsigned n;
};

static bool collect_cb(void *ctx, unsigned depth, const char *node, const char *prop, uint8_t *val, uint32_t len)
{
	struct col *c = ctx;
	struct pr *p = &c->p[c->n++];

	(void)depth;
	strncpy(p->node, node, sizeof(p->node) - 1);
	strncpy(p->name, prop, sizeof(p->name) - 1);
	p->len = len;
	memcpy(p->val, val, len < sizeof(p->val) ? len : sizeof(p->val));
	return false;
}

static const struct pr *find(const struct col *c, const char *name)
{
	for (unsigned i = 0; i < c->n; i++)
		if (!strcmp(c->p[i].node, "watari-spi-kbd@23510c000") && !strcmp(c->p[i].name, name))
			return &c->p[i];
	return NULL;
}

static uint8_t BLOB[WEL2_GFDT_MAX + 64], BLOB2[WEL2_GFDT_MAX + 64];

static void base_input(struct wel2_gfdt_in *in)
{
	static const struct wel2_range ranges[] = { { 0x802000000ULL, 0x100000000ULL }, { 0x980000000ULL, 0x40000000ULL } };

	memset(in, 0, sizeof(*in));
	in->platform = "t8103";
	in->ranges = ranges;
	in->nranges = 2;
	in->gicd_base = 0xf00000000ULL;
	in->gicr_base = 0xf10000000ULL;
	in->gicr_stride = 0x20000;
	in->ncores = 2;
	in->mpidr[0] = 0x80000000ULL;
	in->mpidr[1] = 0x80000001ULL;
	in->fb_mode = "none";
}

static void t_fdt_off_identical(void)
{
	struct wel2_gfdt_in in;
	struct wel2_spi_cfg off = parse_ok("wel2.spi=off");
	uint32_t size = 0, size2 = 0;

	base_input(&in);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	/* the golden blob of test_usb_windows.c, taken before either member existed */
	CHECK_EQ(size, 1288);
	CHECK_EQ(crc32(BLOB, size), 0x870bae7bu);
	CHECK_EQ(spi_windows_gfdt_fill(&in.spi, &off), 0);
	in.spi.mode = "probe";                                          /* junk in a member with nwin 0 is still no node */
	in.spi.have_layout = true;
	CHECK_EQ(guest_fdt_build(BLOB2, sizeof(BLOB2), &in, &size2), 0);
	CHECK(size2 == size && !memcmp(BLOB, BLOB2, size));
	CHECK(!memmem(BLOB2, size2, "watari-spi-kbd", 14));
}

static void t_fdt_probe_node(void)
{
	struct wel2_gfdt_in in;
	struct wel2_spi_cfg c = parse_ok(PROBE);
	uint32_t size = 0;
	static struct col col;
	const struct pr *p;

	base_input(&in);
	CHECK_EQ(spi_windows_gfdt_fill(&in.spi, &c), 0);
	CHECK_EQ(in.spi.nwin, 3);                                       /* probe maps all three (nub read-only) */
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	CHECK_EQ(fdt_check(BLOB), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "compatible")) && !strcmp((const char *)p->val, "watari,spi-kbd"));
	CHECK((p = find(&col, "reg")) && p->len == 48);
	if (p && p->len == 48) {
		CHECK_EQ(be64(p->val), SPI3_PA);    CHECK_EQ(be64(p->val + 8), 0x4000);
		CHECK_EQ(be64(p->val + 16), AP_PA); CHECK_EQ(be64(p->val + 24), 0x4000);
		CHECK_EQ(be64(p->val + 32), NUB_PA); CHECK_EQ(be64(p->val + 40), 0x4000);
	}
	CHECK((p = find(&col, "reg-names")) && p->len == 28 && !memcmp(p->val, "spi3\0pinctrl_ap\0pinctrl_nub\0", 28));
	CHECK((p = find(&col, "watari,mode")) && !strcmp((const char *)p->val, "probe"));
	CHECK((p = find(&col, "watari,pins")) && p->len == 8 && be32(p->val) == 195 && be32(p->val + 4) == 13);
	CHECK((p = find(&col, "watari,pin-ctrls")) && p->len == 23 && !memcmp(p->val, "pinctrl_ap\0pinctrl_nub\0", 23));
	CHECK((p = find(&col, "watari,gsiv")) && p->len == 0);
	CHECK((p = find(&col, "watari,powered")) && p->len == 4 && be32(p->val) == 0xf);
	CHECK((p = find(&col, "watari,regmap")) && !strcmp((const char *)p->val, "v1"));
	CHECK(find(&col, "watari,layout") == NULL && find(&col, "interrupts") == NULL);
}

static void t_fdt_layout_and_irq(void)
{
	struct wel2_gfdt_in in;
	struct wel2_spi_cfg c = parse_ok(IRQ " wel2.spi.layout=0x2a");
	struct wel2_spi_win t[WEL2_SPI_NWIN];
	uint32_t size = 0;
	static struct col col;
	const struct pr *p;

	full_table(t);
	base_input(&in);
	CHECK_EQ(spi_windows_gfdt_fill_rows(&in.spi, &c, t, WEL2_SPI_NWIN), 0);
	CHECK_EQ(in.spi.nwin, 3);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "watari,mode")) && !strcmp((const char *)p->val, "irq"));
	CHECK((p = find(&col, "watari,layout")) && p->len == 4 && be32(p->val) == 0x2a);
	CHECK((p = find(&col, "watari,gsiv")) && p->len == 0);          /* no interrupt route in this build */
	CHECK((p = find(&col, "reg")) && p->len == 48);
	/* bad input is refused by the builder */
	in.spi.nwin = WEL2_SPI_NWIN + 1;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(spi_windows_gfdt_fill_rows(&in.spi, &c, t, WEL2_SPI_NWIN), 0);
	in.spi.mode = NULL;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(spi_windows_gfdt_fill_rows(&in.spi, &c, t, WEL2_SPI_NWIN), 0);
	in.spi.win[1].size = 0;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(spi_windows_gfdt_fill(NULL, &c), -1);
	CHECK_EQ(spi_windows_gfdt_fill(&in.spi, NULL), -1);
}

/* s2_map_dev silently replaces Device pages: a SPI window that shares a 16 KB page with a USB window (either controller) would
 * change what the USB mapping does. Compare the rows rounded OUT to whole pages. Rows with base 0 are "not known yet": never mapped. */
static void t_no_overlap_with_usb(void)
{
	const uint64_t pg = WEL2_GRAN_16K;
	unsigned seen = 0;

	for (unsigned i = 0; i < WEL2_SPI_NWIN; i++) {
		const struct wel2_spi_win *s = spi_windows_table(i);

		CHECK(s != NULL);
		if (!s || !s->base)
			continue;
		uint64_t s0 = s->base & ~(pg - 1), s1 = (s->base + s->size + pg - 1) & ~(pg - 1);

		for (unsigned c = 0; c < 2; c++)
			for (unsigned j = 0; j < WEL2_USB_NWIN; j++) {
				const struct wel2_usb_win *u = usb_windows_table(c, j);

				CHECK(u != NULL);
				if (!u)
					continue;
				uint64_t u0 = u->base & ~(pg - 1), u1 = (u->base + u->size + pg - 1) & ~(pg - 1);

				seen++;
				CHECK(s1 <= u0 || u1 <= s0);
				if (!(s1 <= u0 || u1 <= s0))
					printf("      spi %s [0x%llx,0x%llx) overlaps usb ctl%u %s [0x%llx,0x%llx)\n", s->name,
					       (unsigned long long)s0, (unsigned long long)s1, c, u->name, (unsigned long long)u0,
					       (unsigned long long)u1);
			}
	}
	CHECK(seen >= WEL2_SPI_NWIN * 2 * WEL2_USB_NWIN);          /* the loop really compared the full product */
}

int main(void)
{
	RUN(t_parse_default_off);
	RUN(t_parse_modes);
	RUN(t_parse_refusals);
	RUN(t_table);
	RUN(t_off_is_untouched);
	RUN(t_probe_read_only);
	RUN(t_poll_roles);
	RUN(t_nub_roles);
	RUN(t_irq_maps_the_nub);
	RUN(t_unknown_row_refused);
	RUN(t_irq_lines_stay_denied);
	RUN(t_powered_selection);
	RUN(t_guards);
	RUN(t_pool_worst_case);
	RUN(t_no_overlap_with_usb);
	RUN(t_fdt_off_identical);
	RUN(t_fdt_probe_node);
	RUN(t_fdt_layout_and_irq);
	TESTS_DONE();
}
