// SPDX-License-Identifier: MIT
/* watari-usb U-1: the layer's USB windows built as a G3 TEST build. test_usb_windows.c is the production build. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "fdt.h"
#include "wel2_usb.h"
#include "wel2_maps.h"
#include "wel2_pt.h"
#include "wel2_fdt_build.h"
#include "fx_t8103_adt.h"

#define GRAN WEL2_GRAN_16K
#define NTAB 24u

static uint8_t POOL[NTAB * 16384u] __attribute__((aligned(16384)));

/* The guest RAM list the M1 tests use (the layer's carve-out lies outside it: g_guest_ram[] already excludes it on the M1). */
static const struct wel2_range M1_RAM[2] = { { 0x802000000ULL, 0x100000000ULL }, { 0x980000000ULL, 0x40000000ULL } };
#define M1_DRAM_BASE 0x800000000ULL         /* the M1 DRAM starts here (min_base of wel2_ram_set in test_fb.c); the SoC blocks lie below */

/* The M1 shape: 36-bit IPA, 16 KB granule, RAM from 0x8_0000_0000 only (wel2_s2_build_ram), nothing else mapped. */
static void m1_tables(struct wel2_pt *pt, uint8_t *pool)
{
	memset(pool, 0, NTAB * 16384u);
	CHECK_EQ(wel2_pt_init(pt, pool, NTAB * 16384u, GRAN, 36), 0);
	CHECK_EQ(wel2_s2_build_ram(pt, M1_RAM, 2), 0);
}

static struct wel2_usb_cfg parse_ok(const char *s)
{
	struct wel2_usb_cfg c;
	const char *e = usb_windows_parse(s, &c);

	CHECK(e == NULL);
	if (e)
		printf("      parse of \"%s\": %s\n", s, e);
	return c;
}

static const char *parse_err(const char *s)
{
	struct wel2_usb_cfg c;
	const char *e = usb_windows_parse(s, &c);

	CHECK(e != NULL);
	return e ? e : "";
}

/* S2AP[7:6] and MemAttr[5:2] and XN[54] of the leaf for `a` (or all-ones when unmapped). */
static uint64_t leaf(const struct wel2_pt *pt, uint64_t a)
{
	uint64_t at;

	return wel2_pt_walk(pt, a, 0, &at, 0) ? at : ~0ULL;
}

#define S2AP(at)  (((at) >> 6) & 3)
#define MEMATTR(at) (((at) >> 2) & 0xf)
#define XN(at) (((at) >> 54) & 1)

static uint32_t be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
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

static const struct pr *find(const struct col *c, const char *node, const char *name)
{
	for (unsigned i = 0; i < c->n; i++)
		if (!strncmp(c->p[i].node, node, strlen(node)) && !strcmp(c->p[i].name, name))
			return &c->p[i];
	return NULL;
}

static uint8_t BLOB[WEL2_GFDT_MAX + 64];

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

/* ---- the G3 test build (compiled with -DWEL2_USB_G3_TEST for this binary only, see el2/Makefile) ------------------- */

#define G3 "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x7"

static void t_g3_build_parse(void)
{
	static const char *const bad[] = {
		"wel2.usb=dma wel2.usb.powered=0x7",                                /* no gate token */
		"wel2.usb=dma wel2.usb.gate=G2 wel2.usb.powered=0x7",               /* the wrong gate */
		"wel2.usb=dma wel2.usb.gate=G3",                                    /* no power mask */
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x6",
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x1",
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.gate=G3 wel2.usb.powered=0x7",
		"wel2.usb=dma wel2.usb.gate=g3 wel2.usb.powered=0x7",
		"wel2.usb=host wel2.usb.gate=G3 wel2.usb.powered=0x7",              /* G3 does not open host */
		"wel2.usb=probe wel2.usb.gate=G3 wel2.usb.powered=0x7",
		"wel2.usb.gate=G3",
		"wel2.usb=off wel2.usb.gate=G3",
		"wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7 wel2.usb.dmatype=noncoherent",
		"wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.dmatype=coherent",
		"wel2.usb.dmatype=coherent",
		G3 " wel2.usb.dmatype=other",
		G3 " wel2.usb.dmatype=coherent wel2.usb.dmatype=coherent",
		G3 " wel2.usb.dmatype=",
	};
	struct wel2_usb_cfg c;

	CHECK(usb_windows_g3_build());
	CHECK(usb_windows_g3_marker() && !strcmp(usb_windows_g3_marker(), "WEL2-USB-G3-TEST-BUILD"));
	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		parse_err(bad[i]);
	c = parse_ok(G3);
	CHECK_EQ(c.mode, WEL2_USB_DMA);
	CHECK(c.gate_g3 && !c.gate_g2 && !c.noncoherent);
	c = parse_ok("wel2.usb.dmatype=noncoherent wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.gate=G3 wel2.usb=dma");
	CHECK(c.noncoherent && c.ctl == 1);
	/* off stays off in a test build */
	c = parse_ok("");
	CHECK_EQ(c.mode, WEL2_USB_OFF);
}

static void t_g3_maps_rw(void)
{
	struct wel2_pt pt;
	struct wel2_usb_cfg c = parse_ok(G3);
	uint64_t at;

	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
	for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
		const struct wel2_usb_win *w = usb_windows_table(0, i);

		CHECK(usb_windows_is_rw(&c, w));
		at = leaf(&pt, w->base);
		CHECK(at != ~0ULL);
		CHECK_EQ(S2AP(at), 3);                       /* read and write */
		CHECK_EQ(MEMATTR(at), 0);                    /* Device-nGnRnE */
		CHECK_EQ(XN(at), 1);
		CHECK(leaf(&pt, w->base + w->size) == ~0ULL);
	}
	CHECK(leaf(&pt, 0x502280000ULL) == ~0ULL);       /* the other controller stays unmapped */
	/* probe and host keep their permissions in a test build */
	c = parse_ok("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	CHECK(usb_windows_is_rw(&c, usb_windows_table(0, 0)));
	CHECK(!usb_windows_is_rw(&c, usb_windows_table(0, 1)) && !usb_windows_is_rw(&c, usb_windows_table(0, 2)));
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	for (unsigned i = 0; i < WEL2_USB_NWIN; i++)
		CHECK(!usb_windows_is_rw(&c, usb_windows_table(0, i)));
	/* a dma configuration without its gate never maps */
	c = parse_ok(G3);
	c.gate_g3 = false;
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
}

static void t_g3_fdt(void)
{
	static const struct { const char *args, *type; } v[] = {
		{ G3, "coherent" }, { G3 " wel2.usb.dmatype=noncoherent", "noncoherent" },
	};

	for (unsigned i = 0; i < 2; i++) {
		struct wel2_gfdt_in in;
		struct wel2_usb_cfg c = parse_ok(v[i].args);
		static struct col col;
		const struct pr *p;
		uint32_t size = 0;

		base_input(&in);
		CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
		CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
		memset(&col, 0, sizeof(col));
		CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
		CHECK((p = find(&col, "watari-usb@382280000", "watari,mode")) && !strcmp((const char *)p->val, "dma"));
		CHECK((p = find(&col, "watari-usb@382280000", "watari,dma-type")) && !strcmp((const char *)p->val, v[i].type));
		CHECK((p = find(&col, "watari-usb@382280000", "watari,route")) && !strcmp((const char *)p->val, "bypass"));
		CHECK((p = find(&col, "watari-usb@382280000", "watari,powered")) && be32(p->val) == 7);
	}
}

/* U-35: the G3 (dma) windows, both controllers, every powered mask, clear of the ans/sart fixture ranges. */
static void t_g3_clear_of_ans_sart(void)
{
	for (unsigned c = 0; c < 2; c++) {
		char buf[128];
		struct wel2_usb_cfg cfg;

		snprintf(buf, sizeof(buf), "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=%u wel2.usb.powered=0x7", c);
		CHECK(usb_windows_parse(buf, &cfg) == NULL);
		CHECK(cfg.mode == WEL2_USB_DMA);
		CHECK(!fx_cfg_hits(&cfg));
	}
	CHECK(fx_hits_ans_sart(0x27bcc0000ULL + 0x4000, 0x4000));       /* negative: an overlapping window is detected */
}

/* U-35: wel2.usb.gate=G5 in the test build: accepted only with dma + powered 0x7, same windows as G3, refused elsewhere. */
static void t_g5_parse_and_windows(void)
{
	static const char *const bad[] = {
		"wel2.usb=dma wel2.usb.gate=G5",                                    /* no power mask */
		"wel2.usb=dma wel2.usb.gate=G5 wel2.usb.powered=0x6",
		"wel2.usb=dma wel2.usb.gate=G5 wel2.usb.gate=G5 wel2.usb.powered=0x7",
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.gate=G5 wel2.usb.powered=0x7", /* two gates */
		"wel2.usb=dma wel2.usb.gate=g5 wel2.usb.powered=0x7",
		"wel2.usb=host wel2.usb.gate=G5 wel2.usb.powered=0x7",              /* G5 does not open host */
		"wel2.usb=probe wel2.usb.gate=G5 wel2.usb.powered=0x7",
		"wel2.usb=off wel2.usb.gate=G5", "wel2.usb.gate=G5",
		"wel2.usb=dma wel2.usb.powered=0x7",
	};
	struct wel2_usb_cfg c3, c5;
	struct wel2_pt pt3, pt5;
	static uint8_t pool5[NTAB * 16384u] __attribute__((aligned(16384)));

	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		parse_err(bad[i]);
	c5 = parse_ok("wel2.usb=dma wel2.usb.gate=G5 wel2.usb.powered=0x7");
	CHECK_EQ(c5.mode, WEL2_USB_DMA);
	CHECK(c5.gate_g5 && !c5.gate_g3 && !c5.gate_g2);
	c3 = parse_ok(G3);
	CHECK(c3.gate_g3 && !c3.gate_g5);
	/* same windows as G3: every window has the same read/write verdict and the same leaf attributes */
	m1_tables(&pt3, POOL);
	m1_tables(&pt5, pool5);
	CHECK_EQ(usb_windows_map(&pt3, &c3, NULL, NULL), 0);
	CHECK_EQ(usb_windows_map(&pt5, &c5, NULL, NULL), 0);
	for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
		const struct wel2_usb_win *w = usb_windows_table(0, i);

		CHECK_EQ(usb_windows_is_rw(&c5, w), usb_windows_is_rw(&c3, w));
		CHECK_EQ(leaf(&pt5, w->base), leaf(&pt3, w->base));
	}
	/* reparse into the same struct: off clears gate_g5 */
	CHECK(usb_windows_parse("wel2.usb=off", &c5) == NULL);
	CHECK(!c5.gate_g5 && c5.mode == WEL2_USB_OFF);
	/* U-35: the G5 selection (both controllers) is clear of the ans/sart fixture ranges, as G3 */
	for (unsigned c = 0; c < 2; c++) {
		char buf[128];
		struct wel2_usb_cfg cfg;

		snprintf(buf, sizeof(buf), "wel2.usb=dma wel2.usb.gate=G5 wel2.usb.ctl=%u wel2.usb.powered=0x7", c);
		CHECK(usb_windows_parse(buf, &cfg) == NULL);
		CHECK(!fx_cfg_hits(&cfg));
	}
}

#define LAD "wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x7 wel2.usb.ctl=1"

/* The ladder tokens: controller 1 only, gate G3 only, strict values; the two PHY windows only with wel2.usb.phy=host. */
static void t_ladder(void)
{
	static const char *const bad[] = {
		G3 " wel2.usb.rung=A",                                              /* ctl not given */
		G3 " wel2.usb.ctl=0 wel2.usb.rung=all",
		G3 " wel2.usb.phy=host",
		G3 " wel2.usb.ctl=0 wel2.usb.phy=host",
		"wel2.usb=dma wel2.usb.gate=G5 wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.rung=A",
		"wel2.usb=dma wel2.usb.gate=G5 wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.phy=host",
		"wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.phy=host",
		"wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.rung=A",
		"wel2.usb.rung=A", "wel2.usb.phy=host",
		LAD " wel2.usb.rung=D", LAD " wel2.usb.rung=a", LAD " wel2.usb.rung=", LAD " wel2.usb.rung=AB",
		LAD " wel2.usb.rung=A wel2.usb.rung=A", LAD " wel2.usb.phy=device", LAD " wel2.usb.phy=", LAD " wel2.usb.phy=host wel2.usb.phy=host",
		LAD " wel2.usb.rung=C", LAD " wel2.usb.rung=A wel2.usb.phy=host", LAD " wel2.usb.rung=B wel2.usb.phy=host",
	};
	static const struct { const char *args; unsigned nwin; const char *rung; } ok[] = {
		{ LAD, 3, NULL }, { LAD " wel2.usb.rung=all", 3, "all" }, { LAD " wel2.usb.rung=B", 3, "B" },
		{ LAD " wel2.usb.rung=all wel2.usb.phy=host", 5, "all" }, { LAD " wel2.usb.rung=C wel2.usb.phy=host", 5, "C" },
	};

	for (unsigned i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
		parse_err(bad[i]);
	for (unsigned i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
		struct wel2_usb_cfg c = parse_ok(ok[i].args);
		const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
		struct wel2_gfdt_in in;
		static struct col col;
		const struct pr *p;
		struct wel2_pt pt;
		uint32_t size = 0;

		CHECK_EQ(usb_windows_select(&c, sel), ok[i].nwin);
		m1_tables(&pt, POOL);
		CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
		for (unsigned k = 0; k < WEL2_USB_NPHY; k++) {
			const struct wel2_usb_win *w = usb_windows_phy_table(k);

			if (ok[i].nwin == 5) {
				CHECK_EQ(S2AP(leaf(&pt, w->base)), 3);
				CHECK_EQ(MEMATTR(leaf(&pt, w->base)), 0);
				CHECK(leaf(&pt, w->base + w->size) == ~0ULL);
			} else {
				CHECK(leaf(&pt, w->base) == ~0ULL);
			}
		}
		base_input(&in);
		CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
		CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
		memset(&col, 0, sizeof(col));
		CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
		p = find(&col, "watari-usb@502280000", "watari,rung");
		CHECK(ok[i].rung ? p && !strcmp((const char *)p->val, ok[i].rung) : !p);
		p = find(&col, "watari-usb@502280000", "watari,usb-phy");
		CHECK(ok[i].nwin == 5 ? p && !strcmp((const char *)p->val, "host") : !p);
		CHECK((p = find(&col, "watari-usb@502280000", "reg")) && p->len == 16 * ok[i].nwin);
		if (ok[i].nwin == 5) {
			CHECK((p = find(&col, "watari-usb@502280000", "reg-names")) && p->len == sizeof("dwc3\0dart0\0dart1\0usb2phy\0pipe"));
			CHECK(p && !memcmp(p->val, "dwc3\0dart0\0dart1\0usb2phy\0pipe", p->len));
			in.usb.phy = NULL;                                       /* five windows without the PHY mark: refused */
			CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
		}
	}
	/* configurations the parser never makes: the PHY windows' own condition refuses them */
	{
		struct wel2_usb_cfg good = parse_ok(LAD " wel2.usb.phy=host"), c;
		const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
		struct wel2_gfdt_in in;

		CHECK_EQ(usb_windows_select(&good, sel), 5);
		c = good; c.ctl = 0;                             /* controller 0 */
		CHECK_EQ(usb_windows_select(&c, sel), 3);
		base_input(&in);
		CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
		CHECK(in.usb.phy == NULL);
		c = good; c.gate_g5 = true;                      /* G5 on top of G3 */
		CHECK(c.gate_g3);
		CHECK_EQ(usb_windows_select(&c, sel), 3);
		CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
		CHECK(in.usb.phy == NULL);
	}

	CHECK_EQ(usb_windows_phy_table(0)->base, 0x502a90000ULL);
	CHECK_EQ(usb_windows_phy_table(1)->base, 0x502a84000ULL);
	CHECK(usb_windows_phy_table(2) == NULL);
}

int main(void)
{
	RUN(t_g3_build_parse);
	RUN(t_g3_maps_rw);
	RUN(t_g3_fdt);
	RUN(t_g3_clear_of_ans_sart);
	RUN(t_g5_parse_and_windows);
	RUN(t_ladder);
	TESTS_DONE();
}
