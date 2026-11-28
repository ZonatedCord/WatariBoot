/* SPDX-License-Identifier: MIT */
/* Host tests: the framebuffer shadow (wel2_fbshadow.h, F-44): the x8r8g8b8 -> x2r10g10b10 conversion (all 256 values per channel,
 * X byte 0 and 0xff, SWAR equal to the reference, odd width, stride padding untouched, source never written), the slice
 * scheduler (covers every row, wraps, duty <= 10%, slow machines adapt, wrap-safe counter) and the placement of the shadow in
 * guest RAM (top of the highest range, every excluded region, the entry guard, fallback). */
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "wel2_fbshadow.h"
#include "wel2_fb.h"

/* ---- conversion ------------------------------------------------------------------------------------------------------- */
static uint32_t expect_px(unsigned r, unsigned g, unsigned b)
{
	return (((r << 2) | (r >> 6)) << 20) | (((g << 2) | (g >> 6)) << 10) | ((b << 2) | (b >> 6));
}

static void t_px_all_channel_values(void)
{
	static const uint32_t xs[] = { 0x00000000u, 0xff000000u, 0x80000000u, 0x01000000u };

	for (unsigned c = 0; c < 256; c++) {
		for (unsigned i = 0; i < 4; i++) {
			uint32_t p;

			p = xs[i] | (c << 16);
			CHECK_EQ(wel2_fbs_px_ref(p), expect_px(c, 0, 0));
			p = xs[i] | (c << 8);
			CHECK_EQ(wel2_fbs_px_ref(p), expect_px(0, c, 0));
			p = xs[i] | c;
			CHECK_EQ(wel2_fbs_px_ref(p), expect_px(0, 0, c));
		}
	}
	/* the facts the F-44 photos showed: white -> 0x3fffffff, black -> 0, the X byte is irrelevant */
	CHECK_EQ(wel2_fbs_px_ref(0x00ffffffu), 0x3fffffffu);
	CHECK_EQ(wel2_fbs_px_ref(0xffffffffu), 0x3fffffffu);
	CHECK_EQ(wel2_fbs_px_ref(0xff000000u), 0u);
	CHECK_EQ(wel2_fbs_px_ref(0x00ff0000u), 0x3ff00000u);   /* red, as run-fb.sh expects it in the panel */
	CHECK_EQ(wel2_fbs_px_ref(0x0000ff00u), 0x000ffc00u);
	CHECK_EQ(wel2_fbs_px_ref(0x000000ffu), 0x000003ffu);
	CHECK_EQ(wel2_fbs_px_ref(0x00ffff00u), 0x3ffffc00u);   /* yellow */
	/* it is what the layer's own palette uses: the top bits 0 */
	struct wel2_fb fb = { .fmt = WEL2_FB_X2R10G10B10 };

	CHECK_EQ(wel2_fb_pixel(&fb, 0x123456), wel2_fbs_px_ref(0x00123456u));
	CHECK_EQ(wel2_fb_pixel(&fb, 0x808080), wel2_fbs_px_ref(0xff808080u));
}

static void t_row_swar_equals_reference(void)
{
	enum { W = 257 };
	uint32_t src[W + 1], a[W + 1], b[W + 1];

	/* every 8-bit value in every channel, mixed X bytes, random fill; widths even and odd */
	srand(44);
	for (unsigned i = 0; i < W; i++)
		src[i] = ((uint32_t)rand() << 16) ^ (uint32_t)rand();
	for (unsigned c = 0; c < 256; c++)
		src[c % W] = (src[c % W] & 0xff000000u) | (c << 16) | ((255 - c) << 8) | c;
	for (unsigned w = 0; w <= W; w++) {
		memset(a, 0xa5, sizeof(a));
		memset(b, 0xa5, sizeof(b));
		wel2_fbs_row((uint8_t *)a, (const uint8_t *)src, w);
		wel2_fbs_row_ref((uint8_t *)b, (const uint8_t *)src, w);
		CHECK(!memcmp(a, b, sizeof(a)));
		for (unsigned i = w; i < W + 1; i++)
			CHECK_EQ(a[i], 0xa5a5a5a5u);       /* nothing after the last pixel is written */
	}
}

static void t_row_exhaustive_pairs_of_pixels(void)
{
	/* every (red, green, blue) triple on a coarse grid in both halves of a 64-bit word: the halves do not mix */
	uint32_t src[2], a[2], b[2];

	for (unsigned r = 0; r < 256; r += 5)
		for (unsigned g = 0; g < 256; g += 7)
			for (unsigned bl = 0; bl < 256; bl += 3) {
				src[0] = (r << 16) | (g << 8) | bl | 0xff000000u;
				src[1] = (bl << 16) | (r << 8) | g;               /* a different pixel with X = 0 */
				wel2_fbs_row((uint8_t *)a, (const uint8_t *)src, 2);
				b[0] = wel2_fbs_px_ref(src[0]);
				b[1] = wel2_fbs_px_ref(src[1]);
				if (a[0] != b[0] || a[1] != b[1]) {
					CHECK_EQ(a[0], b[0]);
					CHECK_EQ(a[1], b[1]);
					return;
				}
			}
	CHECK(1);
}

static void t_unaligned_rows(void)
{
	/* the strides need only be multiples of 4: a row that starts 4 bytes past a 8-byte boundary works too */
	uint32_t src[16] __attribute__((aligned(8))), a[16] __attribute__((aligned(8))), b[16] __attribute__((aligned(8)));

	for (unsigned i = 0; i < 16; i++)
		src[i] = 0x01234567u * (i + 1);
	memset(a, 0, sizeof(a));
	memset(b, 0, sizeof(b));
	wel2_fbs_row((uint8_t *)(a + 1), (const uint8_t *)(src + 1), 7);
	wel2_fbs_row_ref((uint8_t *)(b + 1), (const uint8_t *)(src + 1), 7);
	CHECK(!memcmp(a, b, sizeof(a)));
	CHECK_EQ(a[0], 0);
	CHECK_EQ(a[8], 0);
}

static void t_rows_stride_padding_and_source(void)
{
	enum { W = 5, SS = 32, DS = 48, H = 6 };
	uint8_t src[SS * H], dst[DS * H], dst0[DS * H], src0[SS * H];

	for (unsigned i = 0; i < sizeof(src); i++)
		src[i] = (uint8_t)(i * 37 + 11);
	memcpy(src0, src, sizeof(src));
	memset(dst, 0xcc, sizeof(dst));
	memcpy(dst0, dst, sizeof(dst));
	wel2_fbs_rows(dst, DS, src, SS, W, 2, 3);                  /* rows 2, 3, 4 only */
	CHECK(!memcmp(src, src0, sizeof(src)));                     /* the shadow is only read */
	for (unsigned y = 0; y < H; y++) {
		for (unsigned x = 0; x < DS; x++) {
			bool inside = y >= 2 && y < 5 && x < 4 * W;

			if (!inside)
				CHECK_EQ(dst[y * DS + x], dst0[y * DS + x]);   /* other rows and the padding keep 0xcc */
		}
		if (y >= 2 && y < 5)
			for (unsigned x = 0; x < W; x++) {
				uint32_t p, o;

				memcpy(&p, src + y * SS + 4 * x, 4);
				memcpy(&o, dst + y * DS + 4 * x, 4);
				CHECK_EQ(o, wel2_fbs_px_ref(p));
			}
	}
}

/* ---- scheduler -------------------------------------------------------------------------------------------------------- */
#define FREQ 24000000ull

static void t_sched_covers_all_rows_and_wraps(void)
{
	struct wel2_fbs_sched s;
	unsigned seen[1240] = { 0 };
	uint32_t r0, n;

	wel2_fbs_sched_init(&s, FREQ, 1240, 1000);
	CHECK(wel2_fbs_sched_due(&s, 1000));
	CHECK(!wel2_fbs_sched_due(&s, 999));
	CHECK(s.slice_rows >= 1 && s.slice_rows * 4 <= 1240);        /* at most a quarter of the frame per slice */
	for (unsigned i = 0; i < WEL2_FBS_SLICES; i++) {
		wel2_fbs_sched_take(&s, &r0, &n);
		CHECK(n >= 1 && r0 + n <= 1240);                         /* never across the end */
		for (uint32_t y = r0; y < r0 + n; y++)
			seen[y]++;
	}
	for (unsigned y = 0; y < 1240; y++)
		CHECK_EQ(seen[y], 1);                                    /* one frame = every row exactly once */
	CHECK_EQ(s.frames, 1);
	CHECK_EQ(s.next_row, 0);
	wel2_fbs_sched_take(&s, &r0, &n);                            /* wrapped */
	CHECK_EQ(r0, 0);
	/* odd sizes: the last slice is short, the cursor wraps exactly there */
	wel2_fbs_sched_init(&s, FREQ, 7, 0);
	unsigned total = 0;

	for (unsigned i = 0; i < 20 && s.frames == 0; i++) {
		wel2_fbs_sched_take(&s, &r0, &n);
		CHECK(r0 + n <= 7);
		total += n;
	}
	CHECK_EQ(total, 7);
	wel2_fbs_sched_init(&s, FREQ, 0, 0);                         /* nothing to do: never due */
	CHECK(!wel2_fbs_sched_due(&s, 1ull << 40));
}

/* A simulated machine: a slice costs `cost` ticks; poll every `step` ticks for `total` ticks. Returns the busy ticks. */
static uint64_t simulate(struct wel2_fbs_sched *s, uint64_t cost, uint64_t step, uint64_t total, uint64_t *starts_gap_min)
{
	uint64_t now = 0, busy = 0, last = 0;
	bool have = false;

	*starts_gap_min = ~0ull;
	while (now < total) {
		if (wel2_fbs_sched_due(s, now)) {
			uint32_t r0, n;
			uint64_t t0 = now;

			wel2_fbs_sched_take(s, &r0, &n);
			now += cost;                                      /* the slice runs */
			wel2_fbs_sched_done(s, t0, now);
			busy += cost;
			if (have && t0 - last < *starts_gap_min)
				*starts_gap_min = t0 - last;
			last = t0;
			have = true;
		}
		now += step;
	}
	return busy;
}

static void t_sched_duty_and_adaptation(void)
{
	struct wel2_fbs_sched s;
	uint64_t g;

	/* fast machine: a slice of 50 us; polled every 20 us for 2 s: about 30 frames, duty far below 10% */
	wel2_fbs_sched_init(&s, FREQ, 1240, 0);
	uint64_t busy = simulate(&s, FREQ / 20000, FREQ / 50000, 2 * FREQ, &g);

	CHECK(busy * 10 <= 2 * FREQ);
	CHECK(g >= s.min_gap);                                         /* never closer than 1/(30 x 16) s */
	CHECK(s.frames >= 55 && s.frames <= 61);                       /* ~30 Hz for 2 s */
	/* slow machine (TCG): a slice takes 40 ms: the duty stays <= 10% and slices still happen */
	wel2_fbs_sched_init(&s, FREQ, 1240, 0);
	busy = simulate(&s, FREQ / 25, FREQ / 1000, 10 * FREQ, &g);
	CHECK(busy * 10 <= 10 * FREQ + FREQ / 25);                     /* <= 10% (plus the slice that straddles the end) */
	CHECK(s.slices >= 20);
	/* the bound holds for any cost */
	for (uint64_t cost = 1; cost < 3 * FREQ / 10; cost = cost * 3 + 1) {
		wel2_fbs_sched_init(&s, FREQ, 1240, 0);
		busy = simulate(&s, cost, cost / 7 + 1, 20 * FREQ, &g);
		CHECK(busy * 10 <= 20 * FREQ + 10 * cost);       /* k slices need (k - 1) x 10 T of the time */
	}
	/* a slice that took T: the next is due no earlier than t1 + 9 T */
	wel2_fbs_sched_init(&s, FREQ, 1240, 0);
	wel2_fbs_sched_done(&s, 1000000, 1100000);
	CHECK_EQ(s.next_due, 1100000 + 9 * 100000);
	/* a zero-length slice still leaves the minimum gap */
	wel2_fbs_sched_done(&s, 5000000, 5000000);
	CHECK_EQ(s.next_due, 5000000 + s.min_gap);
	CHECK_EQ(s.min_gap, FREQ / (WEL2_FBS_HZ * WEL2_FBS_SLICES));
}

static void t_sched_counter_wrap(void)
{
	struct wel2_fbs_sched s;

	wel2_fbs_sched_init(&s, FREQ, 100, ~0ull - 5);               /* the counter is about to wrap */
	CHECK(wel2_fbs_sched_due(&s, ~0ull - 5));
	wel2_fbs_sched_done(&s, ~0ull - 5, 10);                       /* t1 is past the wrap */
	CHECK(!wel2_fbs_sched_due(&s, 11));
	CHECK(wel2_fbs_sched_due(&s, s.next_due));
}

/* ---- placement -------------------------------------------------------------------------------------------------------- */
#define MB 0x100000ull
#define GB 0x40000000ull
#define ALIGN 0x4000ull

static int place(const struct wel2_range *r, unsigned n, uint64_t size, const struct wel2_range *ex, unsigned nex, uint64_t entry,
		 uint64_t *base)
{
	struct wel2_fbs_place_in in = { r, n, size, ALIGN, ex, nex, entry };

	return wel2_fbs_place(&in, base, NULL);
}

static void t_place_top_of_highest(void)
{
	struct wel2_range r[3] = { { 0x800000000ull, 0x10000000ull }, { 0x810000000ull, 0x70000000ull }, { 0x880000000ull, 0x2000000ull } };
	uint64_t b, sz = 0;
	struct wel2_fbs_place_in in = { r, 3, 12902400, ALIGN, NULL, 0, 0 };

	CHECK_EQ(wel2_fbs_place(&in, &b, &sz), 0);
	CHECK_EQ(sz, (12902400 + ALIGN - 1) & ~(ALIGN - 1));          /* rounded up to the granule */
	CHECK_EQ(b, 0x882000000ull - sz);                              /* the top of the highest-address range */
	CHECK_EQ(b & (ALIGN - 1), 0);
	/* the range list order does not matter */
	struct wel2_range q[3] = { r[2], r[0], r[1] };

	CHECK_EQ(place(q, 3, 12902400, NULL, 0, 0, &b), 0);
	CHECK_EQ(b, 0x882000000ull - sz);
	/* a range that is too small for it is skipped */
	struct wel2_range t[2] = { { 0x800000000ull, 0x10000000ull }, { 0x880000000ull, 0x100000ull } };

	CHECK_EQ(place(t, 2, 12902400, NULL, 0, 0, &b), 0);
	CHECK(b >= 0x800000000ull && b + sz <= 0x810000000ull);
	/* a range end that is not aligned: the top is rounded down */
	struct wel2_range u[1] = { { 0x800000000ull, 0x10000000ull + 0x1000 } };

	CHECK_EQ(place(u, 1, 0x10000, NULL, 0, 0, &b), 0);
	CHECK_EQ(b, 0x810000000ull - 0x10000);
	CHECK_EQ(b & (ALIGN - 1), 0);
}

static void t_place_avoids_every_excluded_region(void)
{
	struct wel2_range r[1] = { { 0x800000000ull, 0x40000000ull } };       /* 1 GB */
	uint64_t top = 0x840000000ull, b;
	uint64_t sz = 0x1000000;                                               /* 16 MB */
	struct wel2_range e1[1] = { { top - 64 * MB, 64 * MB } };              /* a RAM disk at the very top */
	struct wel2_range e2[2] = { { top - 64 * MB, 64 * MB }, { top - 90 * MB, 20 * MB } };   /* + one that the first move runs into */
	struct wel2_range e3[1] = { { top - 8 * MB, 4 * MB } };                /* straddles the candidate */
	struct wel2_range e4[1] = { { top - 1, 1 } };                          /* the last byte only */

	CHECK_EQ(place(r, 1, sz, NULL, 0, 0, &b), 0);
	CHECK_EQ(b, top - sz);
	CHECK_EQ(place(r, 1, sz, e1, 1, 0, &b), 0);
	CHECK_EQ(b + sz, top - 64 * MB);                                       /* directly below the region */
	CHECK_EQ(place(r, 1, sz, e2, 2, 0, &b), 0);
	CHECK_EQ(b + sz, top - 90 * MB);
	CHECK_EQ(place(r, 1, sz, e3, 1, 0, &b), 0);
	CHECK_EQ(b + sz, top - 8 * MB);
	CHECK_EQ(place(r, 1, sz, e4, 1, 0, &b), 0);
	CHECK(b + sz <= top - 1);
	/* nothing overlaps whichever way: check the result against each region for a set of random layouts */
	srand(7);
	for (unsigned it = 0; it < 500; it++) {
		struct wel2_range ex[4];
		unsigned nex = 1 + (unsigned)rand() % 4;

		for (unsigned k = 0; k < nex; k++) {
			ex[k].base = r[0].base + ((uint64_t)rand() % 1000) * MB;
			ex[k].size = (1 + (uint64_t)rand() % 80) * MB;
		}
		if (place(r, 1, sz, ex, nex, 0, &b) == 0) {
			CHECK(b >= r[0].base && b + sz <= top);
			for (unsigned k = 0; k < nex; k++)
				CHECK(b + sz <= ex[k].base || ex[k].base + ex[k].size <= b);
		}
	}
}

static void t_place_entry_guard_and_fallback(void)
{
	struct wel2_range r[1] = { { 0x800000000ull, 0x20000000ull } };       /* 512 MB range: entry guard 256 MB */
	uint64_t b, sz = 0x1000000, entry = 0x800000000ull + 32 * MB;

	CHECK_EQ(place(r, 1, sz, NULL, 0, entry, &b), 0);
	CHECK_EQ(b + sz, 0x820000000ull);                                      /* the top: far above the guard */
	CHECK(b >= entry + WEL2_FBS_ENTRY_GUARD);
	/* an excluded region pushes it down until the guard stops it: then no placement (the caller falls back) */
	struct wel2_range ex[1] = { { 0x800000000ull + 200 * MB, 0x20000000ull - 200 * MB } };

	CHECK_EQ(place(r, 1, sz, ex, 1, entry, &b), -1);
	/* the entry guard applies to the range that holds the entry only: another range is free */
	struct wel2_range two[2] = { { 0x800000000ull, 0x20000000ull }, { 0x900000000ull, 0x2000000ull } };

	CHECK_EQ(place(two, 2, sz, NULL, 0, 0x800000000ull + 32 * MB, &b), 0);
	CHECK_EQ(b + sz, 0x902000000ull);
	/* the highest range is the entry's own and too small beyond the guard: it falls to the next one */
	struct wel2_range three[2] = { { 0x800000000ull, 0x40000000ull }, { 0x900000000ull, 0x8000000ull } };

	CHECK_EQ(place(three, 2, sz, NULL, 0, 0x900000000ull + MB, &b), 0);
	CHECK(b + sz <= 0x840000000ull && b >= 0x800000000ull);
	/* a range exactly as big as the shadow, no entry there */
	struct wel2_range exact[1] = { { 0x800000000ull, sz } };

	CHECK_EQ(place(exact, 1, sz, NULL, 0, 0, &b), 0);
	CHECK_EQ(b, 0x800000000ull);
	CHECK_EQ(place(exact, 1, sz + ALIGN, NULL, 0, 0, &b), -1);
	/* bad input */
	CHECK_EQ(place(r, 1, 0, NULL, 0, 0, &b), -1);
	CHECK_EQ(place(r, 0, sz, NULL, 0, 0, &b), -1);
	struct wel2_fbs_place_in bad = { r, 1, sz, 3, NULL, 0, 0 };

	CHECK_EQ(wel2_fbs_place(&bad, &b, NULL), -1);                          /* align not a power of two */
	/* the j293 shape: the 12.7 MB band shadow in the top range, the RAM disk right below it */
	struct wel2_range j[2] = { { 0x800004000ull, 0x1ff000000ull }, { 0x9a0000000ull, 0x3f610000ull & ~0x3fffull } };
	struct wel2_range rd[1] = { { 0x9a0000000ull + 0x3f610000ull - 0x4000000ull - 0x4000, 0x4000000ull } };

	CHECK_EQ(place(j, 2, 12708864, rd, 1, 0x800004000ull + 0x1000000, &b), 0);
	CHECK(b + 12708864 <= rd[0].base || rd[0].base + rd[0].size <= b);
	CHECK(b >= 0x9a0000000ull);
}

/* The statistics line is due about every WEL2_FBS_REPORT_S seconds, wrap-safe, never on an idle scheduler. */
static void t_report_rate(void)
{
	struct wel2_fbs_sched s;
	unsigned lines = 0;

	wel2_fbs_sched_init(&s, FREQ, 1240, 5000);
	CHECK(!wel2_fbs_report_due(&s, 5000));
	CHECK(!wel2_fbs_report_due(&s, 5000 + 9 * FREQ));
	CHECK(wel2_fbs_report_due(&s, 5000 + 10 * FREQ));
	CHECK(!wel2_fbs_report_due(&s, 5000 + 10 * FREQ + 1));
	for (uint64_t now = 5000 + 10 * FREQ; now < 5000 + 65 * FREQ; now += FREQ / 10)
		lines += wel2_fbs_report_due(&s, now);
	CHECK_EQ(lines, 5);                                          /* 20, 30, 40, 50, 60 s */
	wel2_fbs_sched_init(&s, FREQ, 0, 0);
	CHECK(!wel2_fbs_report_due(&s, 1ull << 40));
	wel2_fbs_sched_init(&s, FREQ, 1240, ~0ull - 5 * FREQ);        /* the counter wraps in between */
	CHECK(!wel2_fbs_report_due(&s, ~0ull - 4 * FREQ));
	CHECK(wel2_fbs_report_due(&s, 6 * FREQ));
}

int main(void)
{
	RUN(t_px_all_channel_values);
	RUN(t_row_swar_equals_reference);
	RUN(t_row_exhaustive_pairs_of_pixels);
	RUN(t_unaligned_rows);
	RUN(t_rows_stride_padding_and_source);
	RUN(t_sched_covers_all_rows_and_wraps);
	RUN(t_sched_duty_and_adaptation);
	RUN(t_sched_counter_wrap);
	RUN(t_report_rate);
	RUN(t_place_top_of_highest);
	RUN(t_place_avoids_every_excluded_region);
	RUN(t_place_entry_guard_and_fallback);
	TESTS_DONE();
}
