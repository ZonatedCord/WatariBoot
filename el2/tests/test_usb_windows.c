/* SPDX-License-Identifier: MIT */
/* Host tests: watari-usb G1b (boot/usb_windows.c, wel2_s2_map_dev_ro, the /watari-usb node of the guest FDT).
 * TEST-STRATEGY section 4.3 (layer): first test (TDD) = an empty command line is off. U1 (off is byte-identical), U2 (probe maps
 * read-only, nothing else), U3 (the FDT node) at the level of the tables and the blob; the bench repeats them on the M1-like machine. */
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
static uint8_t POOL2[NTAB * 16384u] __attribute__((aligned(16384)));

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

/* TDD first test: an empty command line is off. */
static void t_parse_default_off(void)
{
	struct wel2_usb_cfg c;

	c = parse_ok("");
	CHECK_EQ(c.mode, WEL2_USB_OFF);
	CHECK_EQ(c.ctl, 0);
	CHECK_EQ(c.have_powered, 0);
	c = parse_ok("wel2.cpuif=trap wel2.guest=0x802280000 wel2.abi=fdt wel2.gfdt=build wel2.fb=band");
	CHECK_EQ(c.mode, WEL2_USB_OFF);
	CHECK(usb_windows_parse(NULL, &c) == NULL && c.mode == WEL2_USB_OFF);
	c = parse_ok("wel2.usb=off");
	CHECK_EQ(c.mode, WEL2_USB_OFF);
	c = parse_ok("  wel2.usb=off   wel2.hold=1 ");
	CHECK_EQ(c.mode, WEL2_USB_OFF);
}

static void t_parse_probe(void)
{
	struct wel2_usb_cfg c;

	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	CHECK_EQ(c.mode, WEL2_USB_PROBE);
	CHECK_EQ(c.ctl, 0);
	CHECK_EQ(c.powered, 7);
	CHECK(c.have_powered);
	/* any position among other wel2 arguments, any order, hex without the prefix */
	c = parse_ok("wel2.step=4 wel2.usb.ctl=1 wel2.cpuif=trap wel2.usb.powered=5 wel2.hold=1 wel2.usb=probe");
	CHECK_EQ(c.mode, WEL2_USB_PROBE);
	CHECK_EQ(c.ctl, 1);
	CHECK_EQ(c.powered, 5);
	c = parse_ok("wel2.usb=probe wel2.usb.ctl=0 wel2.usb.powered=0x0");
	CHECK_EQ(c.powered, 0);
	CHECK(c.have_powered);
}

static void t_parse_host(void)
{
	struct wel2_usb_cfg c;

	c = parse_ok("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	CHECK_EQ(c.mode, WEL2_USB_HOST);
	CHECK(c.gate_g2);
	CHECK_EQ(c.ctl, 0);
	CHECK_EQ(c.powered, 7);
	/* any order and position, controller 1 */
	c = parse_ok("wel2.usb.powered=0x7 wel2.hold=1 wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb=host");
	CHECK_EQ(c.mode, WEL2_USB_HOST);
	CHECK_EQ(c.ctl, 1);
	CHECK(c.gate_g2);
	/* probe never carries the gate */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	CHECK(!c.gate_g2);
}

static void t_parse_refusals(void)
{
	const char *e;

	/* host without its gate token, dma always: refused, the message names the missing gate */
	e = parse_err("wel2.usb=host wel2.usb.powered=0x7");
	CHECK(strstr(e, "G2") && strstr(e, "refused"));
	e = parse_err("wel2.usb=dma wel2.usb.powered=0x7");
	CHECK(strstr(e, "G3") && strstr(e, "not implemented"));
	e = parse_err("wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x7");
	CHECK(strstr(e, "refused") != NULL);
	e = parse_err("wel2.usb=dma wel2.usb.gate=G2 wel2.usb.powered=0x7");
	CHECK(strstr(e, "refused") != NULL);
	e = parse_err("wel2.usb.gate=G3 wel2.usb=dma wel2.usb.powered=0x7");          /* gate first: dma still refused */
	CHECK(strstr(e, "refused") != NULL);
	/* host: wrong gate value, G3 with host, repeated or empty gate, gate with probe or off or no mode */
	e = parse_err("wel2.usb=host wel2.usb.gate=G3 wel2.usb.powered=0x7");
	CHECK(strstr(e, "G3") && strstr(e, "refused"));
	parse_err("wel2.usb=host wel2.usb.gate=g2 wel2.usb.powered=0x7");
	parse_err("wel2.usb=host wel2.usb.gate= wel2.usb.powered=0x7");
	parse_err("wel2.usb=host wel2.usb.gate=G2x wel2.usb.powered=0x7");
	parse_err("wel2.usb=host wel2.usb.gate=G2 wel2.usb.gate=G2 wel2.usb.powered=0x7");
	e = parse_err("wel2.usb=probe wel2.usb.gate=G2 wel2.usb.powered=0x7");       /* a gate token with probe: refused, never guessed */
	CHECK(strstr(e, "gate") != NULL);
	parse_err("wel2.usb=off wel2.usb.gate=G2");
	parse_err("wel2.usb.gate=G2");
	/* host: the powered mask must carry all three blocks, and must be given */
	e = parse_err("wel2.usb=host wel2.usb.gate=G2");
	CHECK(strstr(e, "powered") != NULL);
	for (unsigned m = 0; m < 7; m++) {
		char buf[96];

		snprintf(buf, sizeof(buf), "wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x%x", m);
		e = parse_err(buf);
		CHECK(strstr(e, "powered") != NULL);
	}
	parse_err("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0xf");
	parse_err("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x");               /* truncated mask */
	parse_err("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0");
	/* probe without the loader's power mask */
	e = parse_err("wel2.usb=probe");
	CHECK(strstr(e, "powered") != NULL);
	e = parse_err("wel2.usb=probe wel2.usb.ctl=1");
	CHECK(strstr(e, "powered") != NULL);
	/* bad values, repeats, unknown options, options without a mode */
	parse_err("wel2.usb=bogus");
	parse_err("wel2.usb=");
	parse_err("wel2.usb=probe wel2.usb.ctl=2 wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.ctl= wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.ctl=01 wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.powered=");
	parse_err("wel2.usb=probe wel2.usb.powered=0x");
	parse_err("wel2.usb=probe wel2.usb.powered=0xg");
	parse_err("wel2.usb=probe wel2.usb.powered=0x8");                             /* a bit outside the three blocks */
	parse_err("wel2.usb=probe wel2.usb.powered=0x100000007");                     /* too long */
	parse_err("wel2.usb=probe wel2.usb=probe wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.ctl=0 wel2.usb.ctl=0 wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.powered=0x7");
	parse_err("wel2.usb=probe wel2.usb.powered=0x7 wel2.usbx=1");
	parse_err("wel2.usb.dma=1");
	parse_err("wel2.usb.ctl=1");                                                  /* no mode */
	parse_err("wel2.usb.powered=0x7");
	parse_err("wel2.usb=off wel2.usb.powered=0x7");
	/* a command line truncated at 255 characters in the middle of a token never parses as a valid probe */
	parse_err("wel2.usb=pr");
	parse_err("wel2.usb=probe wel2.usb.powered=0x");
	/* a different key with the same prefix is not ours */
	{
		struct wel2_usb_cfg c;

		CHECK(usb_windows_parse("wel2.usbfoo", &c) != NULL);                  /* starts with wel2.usb: unknown option, never ignored */
		CHECK(usb_windows_parse("wel2.us=probe", &c) == NULL);
	}
}

static void t_table(void)
{
	/* every window 16 KB aligned, non-empty, non-overlapping; ctl 1 = the +0x1_8000_0000 twins */
	for (unsigned c = 0; c < 2; c++)
		for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
			const struct wel2_usb_win *w = usb_windows_table(c, i);

			CHECK(w != NULL);
			CHECK_EQ(w->base & 0x3fff, 0);
			CHECK(w->size && !(w->size & 0x3fff));
			CHECK_EQ(w->block, i);
			CHECK_EQ(w->base, usb_windows_table(0, i)->base + (c ? 0x180000000ULL : 0));
			for (unsigned d = 0; d < 2; d++)
				for (unsigned j = 0; j < WEL2_USB_NWIN; j++) {
					const struct wel2_usb_win *v = usb_windows_table(d, j);

					if (v != w)
						CHECK(w->base + w->size <= v->base || v->base + v->size <= w->base);
				}
		}
	CHECK_EQ(usb_windows_table(0, 0)->base, 0x382280000ULL);
	CHECK_EQ(usb_windows_table(0, 0)->size, 0x10000);
	CHECK_EQ(usb_windows_table(0, 1)->base, 0x382f00000ULL);
	CHECK_EQ(usb_windows_table(0, 2)->base, 0x382f80000ULL);
	CHECK_EQ(usb_windows_table(1, 0)->base, 0x502280000ULL);
	CHECK_EQ(usb_windows_table(1, 1)->base, 0x502f00000ULL);
	CHECK_EQ(usb_windows_table(1, 2)->base, 0x502f80000ULL);
	CHECK(usb_windows_table(2, 0) == NULL && usb_windows_table(0, 3) == NULL);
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

static void t_off_is_untouched(void)
{
	struct wel2_pt a, b;
	struct wel2_usb_cfg off;
	unsigned ub = 99, ua = 99;

	m1_tables(&a, POOL);
	m1_tables(&b, POOL2);
	off = parse_ok("");
	CHECK_EQ(usb_windows_map(&b, &off, &ub, &ua), 0);
	CHECK_EQ(ub, ua);
	CHECK_EQ(b.used, a.used);
	/* the table pools, byte for byte (the root and every level-3 table the builder took): U1 at the host level */
	CHECK(memcmp(POOL, POOL2, sizeof(POOL)) == 0);
	/* the same for an explicit off and for a controller 1 default */
	off = parse_ok("wel2.usb=off");
	m1_tables(&b, POOL2);
	CHECK_EQ(usb_windows_map(&b, &off, NULL, NULL), 0);
	CHECK(memcmp(POOL, POOL2, sizeof(POOL)) == 0);
	/* and the FDT input: a zeroed member */
	{
		struct wel2_gfdt_usb u;

		CHECK_EQ(usb_windows_gfdt_fill(&u, &off), 0);
		CHECK_EQ(u.nwin, 0);
	}
}

static void t_probe_maps_read_only(void)
{
	struct wel2_pt pt;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	unsigned ub = 0, ua = 0;
	uint64_t base, at;

	m1_tables(&pt, POOL);
	CHECK(leaf(&pt, 0x382280000ULL) == ~0ULL);                    /* the M1 map has no device windows to begin with */
	CHECK_EQ(usb_windows_map(&pt, &c, &ub, &ua), 0);
	CHECK(ua >= ub);
	CHECK(ua - ub <= 2);                                          /* one 32 MB block holds all three windows: one new level-3 table */
	CHECK(ua < NTAB);
	/* DWC3: four granules, read-only Device, never executable */
	for (base = 0x382280000ULL; base < 0x382290000ULL; base += 0x4000) {
		at = leaf(&pt, base);
		CHECK(at != ~0ULL);
		CHECK_EQ(S2AP(at), 1);                                /* read-only */
		CHECK_EQ(MEMATTR(at), 0);                             /* Device-nGnRnE */
		CHECK_EQ(XN(at), 1);
	}
	for (int d = 0; d < 2; d++) {
		base = d ? 0x382f80000ULL : 0x382f00000ULL;
		at = leaf(&pt, base);
		CHECK(at != ~0ULL && S2AP(at) == 1 && MEMATTR(at) == 0 && XN(at) == 1);
		CHECK(leaf(&pt, base + 0x4000) == ~0ULL);             /* nothing beyond the window */
		CHECK(leaf(&pt, base - 0x4000) == ~0ULL);
	}
	CHECK(leaf(&pt, 0x382280000ULL - 0x4000) == ~0ULL);
	CHECK(leaf(&pt, 0x382290000ULL) == ~0ULL);
	/* the other controller and the PHY/pipehandler neighbours are not there */
	CHECK(leaf(&pt, 0x502280000ULL) == ~0ULL && leaf(&pt, 0x502f00000ULL) == ~0ULL);
	CHECK(leaf(&pt, 0x382a90000ULL) == ~0ULL && leaf(&pt, 0x382a84000ULL) == ~0ULL);
	/* guest RAM keeps its read-write Normal mapping */
	at = leaf(&pt, 0x802000000ULL);
	CHECK(at != ~0ULL && S2AP(at) == 3 && MEMATTR(at) == 0xf);
	/* identity */
	{
		uint64_t pa;

		CHECK(wel2_pt_walk(&pt, 0x382280000ULL + 0xc110, &pa, 0, 0) && pa == 0x382280000ULL + 0xc110);   /* GCTL lies in the 4th granule */
	}
}

static void t_host_maps_dwc3_rw_darts_ro(struct wel2_pt *pt, unsigned ctl)
{
	struct wel2_usb_cfg c = parse_ok(ctl ? "wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb.powered=0x7"
	                                     : "wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	uint64_t d = ctl ? 0x502280000ULL : 0x382280000ULL, a0 = ctl ? 0x502f00000ULL : 0x382f00000ULL, a1 = ctl ? 0x502f80000ULL : 0x382f80000ULL;
	uint64_t base, at;

	m1_tables(pt, POOL);
	CHECK_EQ(usb_windows_map(pt, &c, NULL, NULL), 0);
	for (base = d; base < d + 0x10000; base += 0x4000) {          /* DWC3: read/write Device, never executable */
		at = leaf(pt, base);
		CHECK(at != ~0ULL);
		CHECK_EQ(S2AP(at), 3);
		CHECK_EQ(MEMATTR(at), 0);
		CHECK_EQ(XN(at), 1);
	}
	for (int k = 0; k < 2; k++) {                                 /* DARTs: still read-only */
		base = k ? a1 : a0;
		at = leaf(pt, base);
		CHECK(at != ~0ULL && S2AP(at) == 1 && MEMATTR(at) == 0 && XN(at) == 1);
		CHECK(leaf(pt, base + 0x4000) == ~0ULL && leaf(pt, base - 0x4000) == ~0ULL);
	}
	CHECK(leaf(pt, d - 0x4000) == ~0ULL && leaf(pt, d + 0x10000) == ~0ULL);
	/* no PHY / pipehandler window (decision: G2 starts without them) */
	CHECK(leaf(pt, d + 0x604000ULL) == ~0ULL);                                /* pipehandler 0x3_82a8_4000 / 0x5_02a8_4000 */
	CHECK(leaf(pt, d + 0x610000ULL) == ~0ULL);                                /* PHY block 0x3_82a9_0000 / 0x5_02a9_0000 */
	/* guest RAM unchanged */
	at = leaf(pt, 0x802000000ULL);
	CHECK(at != ~0ULL && S2AP(at) == 3 && MEMATTR(at) == 0xf);
	/* the only RW window is the DWC3 */
	{
		const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
		unsigned n = usb_windows_select(&c, sel), rw = 0;

		CHECK_EQ(n, 3);
		for (unsigned i = 0; i < n; i++)
			if (usb_windows_is_rw(&c, sel[i])) {
				rw++;
				CHECK(!strcmp(sel[i]->name, "dwc3"));
			}
		CHECK_EQ(rw, 1);
	}
}

static void t_host_maps(void)
{
	struct wel2_pt pt;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
	unsigned n;

	t_host_maps_dwc3_rw_darts_ro(&pt, 0);
	t_host_maps_dwc3_rw_darts_ro(&pt, 1);
	/* probe: nothing is read/write */
	n = usb_windows_select(&c, sel);
	for (unsigned i = 0; i < n; i++)
		CHECK(!usb_windows_is_rw(&c, sel[i]));
	/* host reaching the mapper without its gate flag (a parser bug) is refused and maps nothing */
	c = parse_ok("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	c.gate_g2 = false;
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
	CHECK(leaf(&pt, 0x382280000ULL) == ~0ULL);
	CHECK(!usb_windows_is_rw(&c, usb_windows_table(0, 0)));
	/* the RW mapper refuses a window inside RAM like the RO one */
	{
		struct wel2_range big[] = { { 0x380000000ULL, 0x100000000ULL } };

		memset(POOL, 0, sizeof(POOL));
		CHECK_EQ(wel2_pt_init(&pt, POOL, NTAB * 16384u, GRAN, 36), 0);
		CHECK_EQ(wel2_s2_build_ram(&pt, big, 1), 0);
		CHECK(wel2_s2_map_dev_rw(&pt, 0x382280000ULL, 0x10000) != 0);
		CHECK_EQ(S2AP(leaf(&pt, 0x382280000ULL)), 3);
		CHECK_EQ(MEMATTR(leaf(&pt, 0x382280000ULL)), 0xf);
	}
}

/* Every window of both controllers lies below the DRAM base, outside every guest RAM range, and no RAM-like page covers it. */
static void t_windows_clear_of_ram(void)
{
	struct wel2_pt pt;

	m1_tables(&pt, POOL);
	for (unsigned c = 0; c < 2; c++)
		for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
			const struct wel2_usb_win *w = usb_windows_table(c, i);

			CHECK(w->base + w->size <= M1_DRAM_BASE);
			for (unsigned r = 0; r < 2; r++)
				CHECK(w->base + w->size <= M1_RAM[r].base || M1_RAM[r].base + M1_RAM[r].size <= w->base);
			for (uint64_t a = w->base; a < w->base + w->size; a += 0x4000) {
				uint64_t at = leaf(&pt, a);

				CHECK(at == ~0ULL || MEMATTR(at) == 0);            /* nothing Normal (RAM) underneath */
			}
		}
}

static void t_probe_ctl1_and_masks(void)
{
	struct wel2_pt pt;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x7");

	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, 0x502280000ULL) != ~0ULL && leaf(&pt, 0x502f00000ULL) != ~0ULL && leaf(&pt, 0x502f80000ULL) != ~0ULL);
	CHECK(leaf(&pt, 0x382280000ULL) == ~0ULL && leaf(&pt, 0x382f00000ULL) == ~0ULL);   /* controller 0 untouched */

	/* a block whose bit is clear is not mapped: DWC3 only */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x1");
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, 0x382280000ULL) != ~0ULL);
	CHECK(leaf(&pt, 0x382f00000ULL) == ~0ULL && leaf(&pt, 0x382f80000ULL) == ~0ULL);
	/* the DARTs only (bit 0 clear) */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x6");
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, 0x382280000ULL) == ~0ULL && leaf(&pt, 0x382f00000ULL) != ~0ULL && leaf(&pt, 0x382f80000ULL) != ~0ULL);
	/* the second DART only */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x4");
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), 0);
	CHECK(leaf(&pt, 0x382f00000ULL) == ~0ULL && leaf(&pt, 0x382f80000ULL) != ~0ULL);
	/* nothing powered: refused, no table change at all */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x0");
	m1_tables(&pt, POOL);
	{
		unsigned before = pt.used;

		CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_NONE);
		CHECK_EQ(pt.used, before);
	}
	{
		const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];

		CHECK_EQ(usb_windows_select(&c, sel), 0);
	}
	/* a mode that reached the mapper by mistake is refused */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	c.mode = WEL2_USB_HOST;
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
	CHECK(leaf(&pt, 0x382280000ULL) == ~0ULL);
	c.mode = WEL2_USB_DMA;
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
}

static void t_probe_pool_and_ram_guards(void)
{
	struct wel2_pt pt;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	const struct wel2_range ram[] = { { 0x802000000ULL, 0x100000000ULL } };
	unsigned used;

	/* pool exhausted: the RAM map alone fills a pool of exactly its size, so the first level-3 table of the USB windows fails loudly */
	memset(POOL, 0, sizeof(POOL));
	CHECK_EQ(wel2_pt_init(&pt, POOL, 2u * 16384u, GRAN, 36), 0);                 /* root + one spare table */
	CHECK_EQ(wel2_s2_build_ram(&pt, ram, 1), 0);
	used = pt.used;
	while (pt.used < pt.ntables) {                                                  /* take the spare tables: map a few odd pages */
		static uint64_t a = 0x600000000ULL;

		(void)wel2_pt_map(&pt, a, a, 0x4000, 0x400);
		a += 0x2000000ULL;
	}
	CHECK(pt.used >= used && pt.used == pt.ntables);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_POOL);
	/* the real M1 count: 19 of 24 tables used before the USB windows; one more table leaves room */
	m1_tables(&pt, POOL);
	{
		unsigned before = pt.used, ub, ua;

		CHECK_EQ(usb_windows_map(&pt, &c, &ub, &ua), 0);
		CHECK_EQ(ub, before);
		CHECK_EQ(ua, pt.used);
		CHECK(pt.used < pt.ntables);
	}
	/* a window inside guest RAM is refused and never turns RAM read-only (a table bug or a hostile pool) */
	{
		struct wel2_range big[] = { { 0x380000000ULL, 0x100000000ULL } };

		memset(POOL, 0, sizeof(POOL));
		CHECK_EQ(wel2_pt_init(&pt, POOL, NTAB * 16384u, GRAN, 36), 0);
		CHECK_EQ(wel2_s2_build_ram(&pt, big, 1), 0);
		CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MAP);
		CHECK_EQ(S2AP(leaf(&pt, 0x382280000ULL)), 3);
		CHECK_EQ(MEMATTR(leaf(&pt, 0x382f00000ULL)), 0xf);
	}
	/* beyond the IPA range: refused */
	CHECK_EQ(wel2_pt_init(&pt, POOL, NTAB * 16384u, GRAN, 36), 0);
	CHECK(wel2_s2_map_dev_ro(&pt, 0x1000000000ULL, 0x4000) != 0);
	CHECK(wel2_s2_map_dev_ro(&pt, 0x382280000ULL, 0) != 0);
	CHECK(wel2_s2_map_dev_ro(&pt, ~0ULL - 0x1000, 0x4000) != 0);
}

/* ---- the guest FDT ---------------------------------------------------------------------------------------------- */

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

/* Golden CRC-32 of the blob for base_input() as built by the guest_fdt_build of commit 9ec06cf (before the usb member existed):
 * the zeroed member must reproduce it exactly (U1/U3: with the option off the whole guest FDT is byte-identical to today's). */
#define GOLDEN_NOUSB_SIZE 1288u
#define GOLDEN_NOUSB_CRC  0x870bae7bu

static void t_fdt_off_identical(void)
{
	struct wel2_gfdt_in in;
	uint32_t size = 0, size2 = 0;
	static uint8_t B2[WEL2_GFDT_MAX + 64];

	base_input(&in);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	printf("     blob without usb: %u bytes, crc32 0x%08x\n", (unsigned)size, crc32(BLOB, size));
	if (GOLDEN_NOUSB_SIZE) {
		CHECK_EQ(size, GOLDEN_NOUSB_SIZE);
		CHECK_EQ(crc32(BLOB, size), GOLDEN_NOUSB_CRC);
	}
	CHECK(!memmem(BLOB, size, "watari-usb", 10) && !memmem(BLOB, size, "watari,usb-host", 15));
	/* a member with junk in the strings but nwin 0 is still no node */
	in.usb.mode = "probe";
	in.usb.ctl = 1;
	in.usb.gsiv = 809;
	in.usb.powered = 7;
	CHECK_EQ(guest_fdt_build(B2, sizeof(B2), &in, &size2), 0);
	CHECK_EQ(size2, size);
	CHECK(!memcmp(BLOB, B2, size));
	/* the fill function for off, and for probe with nothing powered, yields no node either */
	{
		struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x0");
		struct wel2_gfdt_usb u;

		CHECK_EQ(usb_windows_gfdt_fill(&u, &c), 0);
		CHECK_EQ(u.nwin, 0);
		memset(&in.usb, 0, sizeof(in.usb));
		in.usb = u;
		CHECK_EQ(guest_fdt_build(B2, sizeof(B2), &in, &size2), 0);
		CHECK(size2 == size && !memcmp(BLOB, B2, size));
	}
}

static void t_fdt_probe_node(void)
{
	struct wel2_gfdt_in in;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	uint32_t size = 0, size0 = 0;
	struct col col;
	const struct pr *p;
	static uint8_t B0[WEL2_GFDT_MAX + 64];

	base_input(&in);
	CHECK_EQ(guest_fdt_build(B0, sizeof(B0), &in, &size0), 0);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	CHECK_EQ(in.usb.nwin, 3);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	CHECK(size > size0 && size <= WEL2_GFDT_MAX);
	CHECK_EQ(fdt_check(BLOB), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "watari-usb@382280000", "compatible")) && !strcmp((const char *)p->val, "watari,usb-host"));
	CHECK((p = find(&col, "watari-usb@382280000", "reg")) && p->len == 48);
	if (p && p->len == 48) {
		CHECK_EQ(be64(p->val), 0x382280000ULL);       CHECK_EQ(be64(p->val + 8), 0x10000);
		CHECK_EQ(be64(p->val + 16), 0x382f00000ULL);  CHECK_EQ(be64(p->val + 24), 0x4000);
		CHECK_EQ(be64(p->val + 32), 0x382f80000ULL);  CHECK_EQ(be64(p->val + 40), 0x4000);
	}
	CHECK((p = find(&col, "watari-usb@382280000", "reg-names")) && p->len == 5 + 6 + 6 && !memcmp(p->val, "dwc3\0dart0\0dart1\0", 17));
	CHECK((p = find(&col, "watari-usb@382280000", "watari,mode")) && !strcmp((const char *)p->val, "probe"));
	CHECK((p = find(&col, "watari-usb@382280000", "watari,ctl")) && p->len == 4 && be32(p->val) == 0);
	CHECK((p = find(&col, "watari-usb@382280000", "watari,gsiv")) && p->len == 4 && be32(p->val) == 809);
	CHECK((p = find(&col, "watari-usb@382280000", "watari,powered")) && p->len == 4 && be32(p->val) == 7);
	/* no private interrupts property (it would need an interrupt-parent) */
	CHECK(find(&col, "watari-usb@382280000", "interrupts") == NULL);
	/* the other properties of the tree are still there */
	CHECK(find(&col, "psci", "method") && find(&col, "chosen", "bootargs") == NULL && find(&col, "watari,el2", "platform"));

	/* controller 1, DART 1 not powered: two windows, node named after the first mapped window */
	c = parse_ok("wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x3");
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	CHECK_EQ(in.usb.nwin, 2);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "watari-usb@502280000", "reg")) && p->len == 32);
	CHECK((p = find(&col, "watari-usb@502280000", "watari,ctl")) && be32(p->val) == 1);
	CHECK((p = find(&col, "watari-usb@502280000", "watari,powered")) && be32(p->val) == 3);
	CHECK((p = find(&col, "watari-usb@502280000", "reg-names")) && p->len == 11 && !memcmp(p->val, "dwc3\0dart0\0", 11));
	/* the DWC3 window not powered: the node starts at the first window that is */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x6");
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	CHECK_EQ(in.usb.nwin, 2);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "watari-usb@382f00000", "reg")) && p->len == 32);
}

static void t_fdt_host_node(void)
{
	struct wel2_gfdt_in in;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	uint32_t size = 0;
	struct col col;
	const struct pr *p;

	base_input(&in);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	CHECK_EQ(in.usb.nwin, 3);
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), 0);
	memset(&col, 0, sizeof(col));
	CHECK_EQ(fdt_walk_props(BLOB, collect_cb, &col), 0);
	CHECK((p = find(&col, "watari-usb@382280000", "watari,mode")) && !strcmp((const char *)p->val, "host"));
	CHECK((p = find(&col, "watari-usb@382280000", "reg-names")) && p->len == 17 && !memcmp(p->val, "dwc3\0dart0\0dart1\0", 17));
	CHECK((p = find(&col, "watari-usb@382280000", "watari,powered")) && be32(p->val) == 7);
}

static void t_fdt_bad_usb_input(void)
{
	struct wel2_gfdt_in in;
	struct wel2_usb_cfg c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	uint32_t size;

	base_input(&in);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	in.usb.nwin = 4;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	in.usb.mode = NULL;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	in.usb.win[1].size = 0;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, &c), 0);
	in.usb.win[2].base = 0xfffffffffffff000ULL;
	in.usb.win[2].size = 0x4000;
	CHECK_EQ(guest_fdt_build(BLOB, sizeof(BLOB), &in, &size), -1);
	CHECK_EQ(usb_windows_gfdt_fill(NULL, &c), -1);
	CHECK_EQ(usb_windows_gfdt_fill(&in.usb, NULL), -1);
}

/* watari-usb U-1: THIS binary is the production build (no WEL2_USB_G3_TEST). dma must be impossible in it, by every route. */
static void t_production_refuses_dma(void)
{
	/* the ladder tokens too: refused in this build, so the PHY and pipehandler windows cannot be mapped by any route */
	parse_err("wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.phy=host");
	parse_err("wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb.rung=all");
	{
		struct wel2_usb_cfg f = parse_ok("wel2.usb=probe wel2.usb.powered=0x7 wel2.usb.ctl=1");
		const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];

		f.mode = WEL2_USB_DMA;                                       /* forged past the parser */
		f.gate_g3 = true;
		f.phy_host = true;
		CHECK_EQ(usb_windows_select(&f, sel), 3);
	}
	static const char *const lines[] = {
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.powered=0x7",
		"wel2.usb.gate=G3 wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb=dma",
		"wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=0 wel2.usb.powered=0x7 wel2.usb.dmatype=noncoherent",
		"wel2.usb=dma", "wel2.usb.gate=G3",
		"wel2.usb=dma wel2.usb.gate=G5 wel2.usb.powered=0x7",                 /* U-35: G5 is refused exactly like G3 */
		"wel2.usb.gate=G5 wel2.usb.powered=0x7 wel2.usb.ctl=1 wel2.usb=dma",
		"wel2.usb=host wel2.usb.gate=G5 wel2.usb.powered=0x7", "wel2.usb.gate=G5",
	};
	struct wel2_usb_cfg c;
	struct wel2_pt pt;
	struct wel2_gfdt_usb out;

	CHECK(!usb_windows_g3_build());
	CHECK(usb_windows_g3_marker() == NULL);
	for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); i++)
		CHECK(usb_windows_parse(lines[i], &c) != NULL);
	/* even a configuration that bypassed the parser maps nothing and gets no window read/write */
	c = parse_ok("wel2.usb=probe wel2.usb.powered=0x7");
	c.mode = WEL2_USB_DMA;
	c.gate_g3 = true;
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
	c.gate_g3 = false;
	c.gate_g5 = true;                                     /* U-35: same for a G5 cfg that bypassed the parser */
	m1_tables(&pt, POOL);
	CHECK_EQ(usb_windows_map(&pt, &c, NULL, NULL), WEL2_USB_E_MODE);
	CHECK(strstr(parse_err("wel2.usb.gate=G5"), "G5"));
	for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
		CHECK(!usb_windows_is_rw(&c, usb_windows_table(0, i)));
		CHECK(!wel2_pt_walk(&pt, usb_windows_table(0, i)->base, 0, NULL, 0));
	}
	/* host and probe carry no DMA type: their guest FDT blobs are unchanged */
	c = parse_ok("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7");
	CHECK_EQ(usb_windows_gfdt_fill(&out, &c), 0);
	CHECK(out.dma_type == NULL);
	parse_err("wel2.usb=host wel2.usb.gate=G2 wel2.usb.powered=0x7 wel2.usb.dmatype=coherent");
	/* the guest number follows the controller: each dwc3 has its own AIC line (777 / 857, vSPI = 32 + line) */
	for (unsigned ctl = 0; ctl < 2; ctl++) {
		struct wel2_usb_cfg g = parse_ok(ctl ? "wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x7"
		                                     : "wel2.usb=probe wel2.usb.ctl=0 wel2.usb.powered=0x7");

		CHECK_EQ(usb_windows_gfdt_fill(&out, &g), 0);
		CHECK_EQ(out.gsiv, ctl ? 889 : 809);
	}
}

/* U-35 (G5-ARCHITECTURE): no window of the table, for either controller, overlaps the ans/sart ranges of the t8103 fixture ADT;
 * and neither does any mapped selection in the modes this build accepts (off/probe/host, every powered mask). */
static void t_windows_clear_of_ans_sart(void)
{
	static const char *const modes[] = { "", "wel2.usb=probe", "wel2.usb=host wel2.usb.gate=G2" };

	for (unsigned c = 0; c < 2; c++)
		for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
			const struct wel2_usb_win *w = usb_windows_table(c, i);

			CHECK(!fx_hits_ans_sart(w->base, w->size));
		}
	for (unsigned m = 0; m < 3; m++)
		for (unsigned c = 0; c < 2; c++)
			for (unsigned mask = 1; mask <= WEL2_USB_POWERED_ALL; mask++) {
				char buf[128];
				struct wel2_usb_cfg cfg;

				if (m == 2 && mask != WEL2_USB_POWERED_ALL)
					continue;                      /* host requires 0x7 */
				snprintf(buf, sizeof(buf), "%s wel2.usb.ctl=%u wel2.usb.powered=0x%x", modes[m], c, mask);
				if (m == 0)
					snprintf(buf, sizeof(buf), "wel2.usb=off");
				if (usb_windows_parse(buf, &cfg) != NULL)
					continue;
				CHECK(!fx_cfg_hits(&cfg));
			}
}

/* Negative self-test: the checker is not vacuous. Deliberately overlapping fake windows must be detected. */
static void t_overlap_checker_detects(void)
{
	for (unsigned i = 0; i < FX_T8103_N; i++) {
		const struct fx_adt_range *r = &FX_T8103_ANS_SART[i];

		CHECK(fx_hits_ans_sart(r->base, r->size));               /* exact */
		CHECK(fx_hits_ans_sart(r->base + r->size - 1, 0x4000));  /* last byte inside */
		CHECK(fx_hits_ans_sart(r->base - 0x4000, 0x8000));       /* straddles the start */
	}
	CHECK(fx_hits_ans_sart(0x27bc58000ULL, 0x4000));                 /* inside sart */
	CHECK(!fx_hits_ans_sart(0x382280000ULL, 0x10000));               /* the real DWC3 window: clear */
	/* a table row moved onto sart would be caught: same predicate as the table test */
	struct wel2_usb_win fake = *usb_windows_table(0, 0);

	fake.base = 0x27bc50000ULL;
	CHECK(fx_hits_ans_sart(fake.base, fake.size));
}

int main(void)
{
	RUN(t_production_refuses_dma);
	RUN(t_parse_default_off);
	RUN(t_parse_probe);
	RUN(t_parse_host);
	RUN(t_parse_refusals);
	RUN(t_table);
	RUN(t_off_is_untouched);
	RUN(t_probe_maps_read_only);
	RUN(t_host_maps);
	RUN(t_windows_clear_of_ram);
	RUN(t_windows_clear_of_ans_sart);
	RUN(t_overlap_checker_detects);
	RUN(t_probe_ctl1_and_masks);
	RUN(t_probe_pool_and_ram_guards);
	RUN(t_fdt_off_identical);
	RUN(t_fdt_probe_node);
	RUN(t_fdt_host_node);
	RUN(t_fdt_bad_usb_input);
	TESTS_DONE();
}
