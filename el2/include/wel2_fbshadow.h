/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - framebuffer shadow (F-44, docs/design/watari-el2/fb-shadow.md). Host-testable: pure arithmetic and pixel
 * conversion; the hardware side (carve, stage 2, cache maintenance, the polling hook) is el2/boot/fbshadow_hw.c.
 *
 * Problem: the j293 panel is x2r10g10b10 (X[31:30] R[29:20] G[19:10] B[9:0]) but the firmware's GOP reports BGRX8, so the
 * guest's 8-bit pixels (X[31:24] R[23:16] G[15:8] B[7:0], the X byte arbitrary: 0xFF in some pixels, 0 in others) hit the
 * panel raw. The layer therefore gives the guest a SHADOW buffer, "x8r8g8b8" in guest RAM, and converts it into the real
 * panel in small slices from its exception paths. The X byte of the guest's pixel is ignored; the top 2 bits of the panel
 * pixel are written 0, which is also what the layer's own drawing uses (wel2_fb_pixel).
 *
 * Channel conversion (the same replication wel2_fb_pixel uses for the layer's palette): c10 = (c8 << 2) | (c8 >> 6),
 * 0 -> 0, 0xff -> 0x3ff. Per 32-bit pixel p = 0xXXRRGGBB:
 *   out = (p & 0xff0000) << 6 | (p & 0xff00) << 4 | (p & 0xff) << 2 | (p >> 2) & 0x300000 | (p >> 4) & 0xc00 | (p >> 6) & 3
 * The SWAR version does two pixels per 64-bit word with the same masks replicated in both halves; no mask selects a bit
 * whose shifted source lies in the other half, so the two pixels never mix.
 */
#ifndef WEL2_FBSHADOW_H
#define WEL2_FBSHADOW_H

#include <stdbool.h>
#include <stdint.h>
#include "wel2_maps.h"        /* struct wel2_range */

/* ---- pixel conversion ------------------------------------------------------------------------------------------------- */

/* One pixel, the reference version (per-channel replication). */
uint32_t wel2_fbs_px_ref(uint32_t p8);
/* One row: width pixels from src (x8r8g8b8) to dst (x2r10g10b10). Exactly width * 4 bytes of dst are written, nothing else
 * (stride padding is untouched). Any alignment of at least 4 bytes; two pixels per 64-bit access, an odd last pixel with a
 * 32-bit one. */
void wel2_fbs_row(uint8_t *dst, const uint8_t *src, uint32_t width);
/* The same through wel2_fbs_px_ref, for the tests. */
void wel2_fbs_row_ref(uint8_t *dst, const uint8_t *src, uint32_t width);
/* Rows [row0, row0 + nrows) of two buffers with their own strides; dst and src point at ROW 0 of each. */
void wel2_fbs_rows(uint8_t *dst, uint32_t dst_stride, const uint8_t *src, uint32_t src_stride, uint32_t width,
		   uint32_t row0, uint32_t nrows);

/* ---- slice scheduler (no timer: the caller asks `due` at every EL2 exit) ---------------------------------------------- */
#define WEL2_FBS_HZ            30u     /* target: every row refreshed about 30 times a second */
#define WEL2_FBS_SLICES        16u     /* slices per frame (each is 1/16 of the rows: far below the 1/4 frame ceiling) */
#define WEL2_FBS_REPORT_S      10u     /* a statistics line on the UART about every 10 s of running time */
#define WEL2_FBS_DUTY_MULT     9u      /* after a slice that took T the next one starts no earlier than 9 T later: duty <= 10% */

struct wel2_fbs_sched {
	uint64_t freq;         /* counter ticks per second */
	uint64_t min_gap;      /* ticks between two slice STARTS on a machine fast enough (frame / slices) */
	uint64_t next_due;     /* earliest counter value for the next slice */
	uint32_t rows;         /* rows of the shadow (= guest rows of the panel) */
	uint32_t slice_rows;   /* rows per slice */
	uint32_t next_row;     /* first row of the next slice */
	uint32_t frames;       /* full refreshes completed (the cursor wrapped) */
	uint64_t slices;       /* slices done */
	uint64_t busy;         /* ticks spent in slices, for the statistics */
	uint64_t max_slice;    /* longest slice, ticks */
	uint64_t report_gap;   /* ticks between two statistics lines (WEL2_FBS_REPORT_S seconds) */
	uint64_t next_report;  /* counter value of the next statistics line */
};

/* rows 0 or freq 0: the scheduler is never due. The first slice is due at `now`. */
void wel2_fbs_sched_init(struct wel2_fbs_sched *s, uint64_t freq, uint32_t rows, uint64_t now);
/* now >= next_due (wrap-safe signed difference). */
bool wel2_fbs_sched_due(const struct wel2_fbs_sched *s, uint64_t now);
/* The next slice: rows [*row0, *row0 + *n), never crossing the end of the buffer; the cursor then advances (wraps to 0). */
void wel2_fbs_sched_take(struct wel2_fbs_sched *s, uint32_t *row0, uint32_t *n);
/* True when now >= next_report (wrap-safe); then next_report = now + report_gap. Cheap: one compare. rows 0 / freq 0: never. */
bool wel2_fbs_report_due(struct wel2_fbs_sched *s, uint64_t now);
/* The slice that began at t0 ended at t1: next_due = max(t1 + 9 (t1 - t0), t0 + min_gap). */
void wel2_fbs_sched_done(struct wel2_fbs_sched *s, uint64_t t0, uint64_t t1);

/* ---- placement of the shadow in guest RAM ----------------------------------------------------------------------------- */
#define WEL2_FBS_ENTRY_GUARD 0x10000000ULL   /* in the range that holds the guest entry the shadow starts at least 256 MB above it:
					      * the first /memory range keeps >= 128 MB (PrePi, WEL2_GFDT_MIN_RANGE) and the image, the FDT and
					      * PrePi's 64 MB region at the new top of that range stay clear of it */

struct wel2_fbs_place_in {
	const struct wel2_range *ranges;   /* the guest RAM as the layer would list it (after every other cut) */
	unsigned n;
	uint64_t size;                     /* bytes wanted (rounded up to `align` here) */
	uint64_t align;                    /* granule, a power of two */
	const struct wel2_range *excl;     /* regions the shadow must not touch (RAM disk, loader FDT, pmlog, layer, EDK2 image) */
	unsigned nexcl;
	uint64_t entry;                    /* guest entry address (wel2.guest), 0 = none: the range that holds it gets the guard above */
};

/* The TOP of the highest-address range that fits: for each range by descending end, the block [top - size, top) with top
 * the range end rounded down to `align`; when it touches an excluded region or the entry guard, the top moves below that
 * region and the range is tried again. 0 and *base (aligned to `align`, size rounded up), or -1 (nothing fits, or bad
 * arguments: size 0, align not a power of two, size wraps). */
int wel2_fbs_place(const struct wel2_fbs_place_in *in, uint64_t *base, uint64_t *rsize);

#endif
