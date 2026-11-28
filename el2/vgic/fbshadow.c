// SPDX-License-Identifier: MIT
// Watari EL2: framebuffer shadow, the pure part (F-44, docs/design/watari-el2/fb-shadow.md): x8r8g8b8 -> x2r10g10b10 conversion,
// the slice scheduler and the placement of the shadow in guest RAM. Written from the Arm/simple-framebuffer pixel layouts; no
// third-party code. No hardware access, no libc: host-testable and built into the layer (-mgeneral-regs-only: GPRs only).
#include "wel2_fbshadow.h"

static inline uint64_t ld64(const uint8_t *p)
{
	uint64_t v;

	__builtin_memcpy(&v, p, 8);
	return v;
}

static inline void st64(uint8_t *p, uint64_t v)
{
	__builtin_memcpy(p, &v, 8);
}

static inline uint32_t ld32(const uint8_t *p)
{
	uint32_t v;

	__builtin_memcpy(&v, p, 4);
	return v;
}

static inline void st32(uint8_t *p, uint32_t v)
{
	__builtin_memcpy(p, &v, 4);
}

static uint32_t ch10(uint32_t c8)
{
	return (c8 << 2) | (c8 >> 6);       /* replicate the top bits: 0xff -> 0x3ff, 0 -> 0 */
}

uint32_t wel2_fbs_px_ref(uint32_t p)
{
	return (ch10((p >> 16) & 0xff) << 20) | (ch10((p >> 8) & 0xff) << 10) | ch10(p & 0xff);
}

/* The same value without the per-channel helper, two pixels at a time (the masks are replicated in both halves). */
static inline uint64_t conv2(uint64_t w)
{
	return ((w & 0x00ff000000ff0000ULL) << 6) | ((w & 0x0000ff000000ff00ULL) << 4) | ((w & 0x000000ff000000ffULL) << 2) |
	       ((w >> 2) & 0x0030000000300000ULL) | ((w >> 4) & 0x00000c0000000c00ULL) | ((w >> 6) & 0x0000000300000003ULL);
}

static inline uint32_t conv1(uint32_t p)
{
	return ((p & 0xff0000u) << 6) | ((p & 0xff00u) << 4) | ((p & 0xffu) << 2) | ((p >> 2) & 0x300000u) | ((p >> 4) & 0xc00u) |
	       ((p >> 6) & 3u);
}

void wel2_fbs_row(uint8_t *dst, const uint8_t *src, uint32_t width)
{
	uint32_t x = 0;

	for (; x + 2 <= width; x += 2)
		st64(dst + 4 * (uint64_t)x, conv2(ld64(src + 4 * (uint64_t)x)));
	if (x < width)
		st32(dst + 4 * (uint64_t)x, conv1(ld32(src + 4 * (uint64_t)x)));
}

void wel2_fbs_row_ref(uint8_t *dst, const uint8_t *src, uint32_t width)
{
	for (uint32_t x = 0; x < width; x++)
		st32(dst + 4 * (uint64_t)x, wel2_fbs_px_ref(ld32(src + 4 * (uint64_t)x)));
}

void wel2_fbs_rows(uint8_t *dst, uint32_t dst_stride, const uint8_t *src, uint32_t src_stride, uint32_t width, uint32_t row0,
		   uint32_t nrows)
{
	for (uint32_t y = row0; y < row0 + nrows; y++)
		wel2_fbs_row(dst + (uint64_t)y * dst_stride, src + (uint64_t)y * src_stride, width);
}

/* ---- scheduler -------------------------------------------------------------------------------------------------------- */
void wel2_fbs_sched_init(struct wel2_fbs_sched *s, uint64_t freq, uint32_t rows, uint64_t now)
{
	*s = (struct wel2_fbs_sched){ 0 };
	if (!rows || !freq)
		return;                         /* rows 0: never due (see sched_due) */
	s->freq = freq;
	s->rows = rows;
	s->slice_rows = (rows + WEL2_FBS_SLICES - 1) / WEL2_FBS_SLICES;
	s->min_gap = freq / ((uint64_t)WEL2_FBS_HZ * WEL2_FBS_SLICES);
	if (!s->min_gap)
		s->min_gap = 1;
	s->next_due = now;
	s->report_gap = freq * WEL2_FBS_REPORT_S;
	s->next_report = now + s->report_gap;
}

bool wel2_fbs_sched_due(const struct wel2_fbs_sched *s, uint64_t now)
{
	return s->rows && (int64_t)(now - s->next_due) >= 0;
}

void wel2_fbs_sched_take(struct wel2_fbs_sched *s, uint32_t *row0, uint32_t *n)
{
	uint32_t left = s->rows - s->next_row;

	*row0 = s->next_row;
	*n = s->slice_rows < left ? s->slice_rows : left;
	s->next_row += *n;
	if (s->next_row >= s->rows) {
		s->next_row = 0;
		s->frames++;
	}
}

bool wel2_fbs_report_due(struct wel2_fbs_sched *s, uint64_t now)
{
	if (!s->report_gap || (int64_t)(now - s->next_report) < 0)
		return false;
	s->next_report = now + s->report_gap;
	return true;
}

void wel2_fbs_sched_done(struct wel2_fbs_sched *s, uint64_t t0, uint64_t t1)
{
	uint64_t t = t1 - t0, a = t1 + (uint64_t)WEL2_FBS_DUTY_MULT * t, b = t0 + s->min_gap;

	s->next_due = (int64_t)(a - b) >= 0 ? a : b;
	s->slices++;
	s->busy += t;
	if (t > s->max_slice)
		s->max_slice = t;
}

/* ---- placement -------------------------------------------------------------------------------------------------------- */
static inline uint64_t down(uint64_t v, uint64_t a)
{
	return v & ~(a - 1);
}

int wel2_fbs_place(const struct wel2_fbs_place_in *in, uint64_t *base, uint64_t *rsize)
{
	bool done[WEL2_MAX_GUEST_RANGES] = { false };
	uint64_t size;

	if (!in || !in->ranges || !in->size || !in->align || (in->align & (in->align - 1)) || in->n > WEL2_MAX_GUEST_RANGES ||
	    in->size + in->align - 1 < in->size)
		return -1;
	size = (in->size + in->align - 1) & ~(in->align - 1);
	for (unsigned pass = 0; pass < in->n; pass++) {
		unsigned best = in->n;
		uint64_t end = 0, lo, top;

		for (unsigned i = 0; i < in->n; i++) {         /* the not yet tried range with the highest end */
			uint64_t e = in->ranges[i].base + in->ranges[i].size;

			if (!done[i] && in->ranges[i].size && e >= in->ranges[i].base && (best == in->n || e > end)) {
				best = i;
				end = e;
			}
		}
		if (best == in->n)
			break;
		done[best] = true;
		lo = (in->ranges[best].base + in->align - 1) & ~(in->align - 1);
		if (in->entry && in->entry >= in->ranges[best].base && in->entry < end) {
			uint64_t g = in->entry + WEL2_FBS_ENTRY_GUARD;

			g = (g + in->align - 1) & ~(in->align - 1);
			if (g > lo)
				lo = g;
		}
		top = down(end, in->align);
		for (;;) {
			uint64_t cand, hit = 0;
			bool touch = false;

			if (top < lo + size || top < size)
				break;
			cand = top - size;
			for (unsigned k = 0; k < in->nexcl; k++) {
				uint64_t eb = in->excl[k].base, ee = eb + in->excl[k].size;

				if (!in->excl[k].size || ee < eb)
					continue;
				if (cand < ee && eb < top && (!touch || eb < hit)) {
					touch = true;
					hit = eb;
				}
			}
			if (!touch) {
				*base = cand;
				if (rsize)
					*rsize = size;
				return 0;
			}
			top = down(hit, in->align);              /* below the region, and try again */
		}
	}
	return -1;
}
