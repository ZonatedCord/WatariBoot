/* SPDX-License-Identifier: MIT */
/* Host tests: the framebuffer back end (wel2_fb.h, vgic/fb.c): pixel formats, bounds, checkpoint squares, 5 x 7 text
 * (glyph patterns, scaling, wrap, scroll by clearing), the /chosen/framebuffer@* lookup (fdt_get_framebuffer) on
 * synthetic FDTs, and the Normal non-cacheable stage-1 mapping (wel2_s1_map_fb). The drawing runs on a host buffer
 * surrounded by canary words: a store outside [base, base + height * stride) or into the line padding fails. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "wel2_fb.h"
#include "wel2_hvc.h"
#include "wel2_maps.h"
#include "fdt.h"
#include "fdt_build.h"
#include "../vgic/font5x7.h"        /* the font table: glyph patterns are checked against it */

#define CANARY   0xdeadbeefu
#define GUARD    64u                    /* canary words before and after the pixels */

struct screen {
	uint32_t *mem;                  /* GUARD words, pixels, GUARD words */
	uint32_t *pix;
	uint32_t w, h, stride_words;
	struct wel2_fb fb;
};

static const char *fmt_str(unsigned fmt)
{
	return fmt == WEL2_FB_X2R10G10B10 ? "x2r10g10b10" : "x8r8g8b8";
}

/* stride_pad: extra words at the end of every line (stride > 4 * width) */
static void scr_new(struct screen *s, unsigned fmt, uint32_t w, uint32_t h, uint32_t stride_pad)
{
	size_t n = (size_t)(w + stride_pad) * h;

	s->w = w;
	s->h = h;
	s->stride_words = w + stride_pad;
	s->mem = malloc((n + 2 * GUARD) * 4);
	for (size_t i = 0; i < n + 2 * GUARD; i++)
		s->mem[i] = CANARY;
	s->pix = s->mem + GUARD;
	CHECK_EQ(wel2_fb_setup(&s->fb, (uint64_t)(uintptr_t)s->pix, w, h, s->stride_words * 4, fmt_str(fmt),
			       (uint32_t)strlen(fmt_str(fmt)) + 1), 0);
}

static void scr_free(struct screen *s)
{
	free(s->mem);
}

/* All canaries intact: guards, line padding. Pixels may be anything. */
static bool scr_canaries_ok(const struct screen *s)
{
	size_t n = (size_t)s->stride_words * s->h;

	for (unsigned i = 0; i < GUARD; i++)
		if (s->mem[i] != CANARY || s->mem[GUARD + n + i] != CANARY)
			return false;
	for (uint32_t y = 0; y < s->h; y++)
		for (uint32_t x = s->w; x < s->stride_words; x++)
			if (s->pix[(size_t)y * s->stride_words + x] != CANARY)
				return false;
	return true;
}

static uint32_t at(const struct screen *s, uint32_t x, uint32_t y)
{
	return s->pix[(size_t)y * s->stride_words + x];
}

/* Fill every pixel (not the padding) with `v`, as the previous screen content (m1n1's last image). */
static void scr_paint(struct screen *s, uint32_t v)
{
	for (uint32_t y = 0; y < s->h; y++)
		for (uint32_t x = 0; x < s->w; x++)
			s->pix[(size_t)y * s->stride_words + x] = v;
}

static const unsigned FMTS[2] = { WEL2_FB_X8R8G8B8, WEL2_FB_X2R10G10B10 };

/* ---- pixel formats --------------------------------------------------------------------------------------------- */
static void t_pixel_formats(void)
{
	struct wel2_fb a, b;

	CHECK_EQ(wel2_fb_setup(&a, 0x1000, 64, 64, 256, "x8r8g8b8", 9), 0);
	CHECK_EQ(wel2_fb_setup(&b, 0x1000, 64, 64, 256, "x2r10g10b10", 12), 0);
	CHECK_EQ(wel2_fb_pixel(&a, 0xff0000), 0x00ff0000u);
	CHECK_EQ(wel2_fb_pixel(&a, 0x00ff00), 0x0000ff00u);
	CHECK_EQ(wel2_fb_pixel(&a, 0x0000ff), 0x000000ffu);
	CHECK_EQ(wel2_fb_pixel(&a, 0x123456), 0x00123456u);
	CHECK_EQ(wel2_fb_pixel(&b, 0xff0000), 0x3ff00000u);          /* R at [29:20] */
	CHECK_EQ(wel2_fb_pixel(&b, 0x00ff00), 0x000ffc00u);          /* G at [19:10] */
	CHECK_EQ(wel2_fb_pixel(&b, 0x0000ff), 0x000003ffu);          /* B at [9:0] */
	CHECK_EQ(wel2_fb_pixel(&b, 0xffffff), 0x3fffffffu);          /* X (bits 31:30) stays 0 */
	CHECK_EQ(wel2_fb_pixel(&b, 0x000000), 0u);
	CHECK_EQ(wel2_fb_pixel(&b, 0x808080), (0x202u << 20) | (0x202u << 10) | 0x202u);   /* 0x80 -> 10 bits: 0x202 */
}

static void t_setup_validation(void)
{
	struct wel2_fb f;

	CHECK_EQ(wel2_fb_setup(&f, 0x9e2570000ULL, 2560, 1600, 10240, "x2r10g10b10", 12), 0);
	CHECK_EQ(f.fmt, WEL2_FB_X2R10G10B10);
	CHECK_EQ(f.scale, 6);                                        /* 2560 / 400 */
	CHECK_EQ(f.cols, 70);                                        /* (2560 - 16) / 36 */
	CHECK_EQ(f.band_y, 32); CHECK_EQ(f.err_y, 32 + 3 * 54); CHECK_EQ(f.text_y, 194 + 2 * 54 + 4);   /* 306 */
	CHECK_EQ(f.rows, 23);                                        /* (1600 - 306) / 54 */
	CHECK_EQ(wel2_fb_bytes(&f), 1600ull * 10240);
	/* every refusal leaves an all-zero structure (format NONE, nothing drawable) */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 0, 100, 400, "x8r8g8b8", 9), -1);
	CHECK_EQ(f.fmt, WEL2_FB_NONE); CHECK_EQ(wel2_fb_bytes(&f), 0);
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 0, 400, "x8r8g8b8", 9), -1);
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 399, "x8r8g8b8", 9), -1);     /* stride < 4 * width */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 402, "x8r8g8b8", 9), -1);     /* stride not a multiple of 4 */
	CHECK_EQ(wel2_fb_setup(&f, 0x1002, 100, 100, 400, "x8r8g8b8", 9), -1);     /* base not 4-aligned */
	CHECK_EQ(wel2_fb_setup(&f, ~0ull - 0x100, 100, 100, 400, "x8r8g8b8", 9), -1);   /* wraps */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100000, 100, 400000, "x8r8g8b8", 9), -1);    /* oversized */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 400, "a8r8g8b8", 9), -1);          /* unknown format */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 400, "x8r8g8b8", 8), -1);          /* no NUL inside the property */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 400, "r5g6b5", 7), -1);            /* 16 bpp: not supported */
	CHECK_EQ(wel2_fb_setup(&f, 0x1000, 100, 100, 400, NULL, 0), -1);
	CHECK_EQ(f.fmt, WEL2_FB_NONE);
}

/* ---- checkpoints ------------------------------------------------------------------------------------------------ */
static void t_checkpoint(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;
		uint32_t green, red;

		scr_new(&s, FMTS[k], 400, 120, 8);
		green = wel2_fb_pixel(&s.fb, WEL2_RGB_GREEN);
		red = wel2_fb_pixel(&s.fb, WEL2_RGB_RED);
		wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
		wel2_fb_checkpoint(&s.fb, 3, WEL2_RGB_GREEN);
		/* square n: x in [8 + 28n, 8 + 28n + 24), y in [0, 24); the rest of the row was wiped to black */
		for (uint32_t y = 0; y < WEL2_FB_CPROW; y++)
			for (uint32_t x = 0; x < 400; x++) {
				bool in0 = x >= 8 && x < 32 && y < 24;
				bool in3 = x >= 92 && x < 116 && y < 24;

				CHECK_EQ(at(&s, x, y), in0 || in3 ? green : 0u);
			}
		CHECK_EQ(s.fb.cp, 3);
		wel2_fb_checkpoint_fail(&s.fb);                              /* the current one (3) turns red */
		CHECK_EQ(at(&s, 92, 0), red); CHECK_EQ(at(&s, 115, 23), red);
		CHECK_EQ(at(&s, 8, 0), green);                               /* others unchanged */
		CHECK_EQ(at(&s, 116, 0), 0u);
		/* the last square that fits: x = 8 + 28 * 13 = 372, ends at 396; index 14 would end at 424 > 400 */
		wel2_fb_checkpoint(&s.fb, 13, WEL2_RGB_AMBER);
		CHECK_EQ(at(&s, 372, 0), wel2_fb_pixel(&s.fb, WEL2_RGB_AMBER)); CHECK_EQ(at(&s, 395, 23), wel2_fb_pixel(&s.fb, WEL2_RGB_AMBER));
		wel2_fb_checkpoint(&s.fb, 14, WEL2_RGB_RED);
		wel2_fb_checkpoint(&s.fb, 100000, WEL2_RGB_RED);
		wel2_fb_checkpoint(&s.fb, 0xffffffffu, WEL2_RGB_RED);
		CHECK_EQ(s.fb.cp, 13);                                        /* refused calls do not move the current one */
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

static void t_checkpoint_fail_without_any(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 200, 100, 0);
	wel2_fb_checkpoint_fail(&s.fb);                                  /* nothing painted yet: square 0 */
	CHECK_EQ(at(&s, 8, 0), wel2_fb_pixel(&s.fb, WEL2_RGB_RED));
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
}

static void t_checkpoint_screen_too_small(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 100, 20, 0);                       /* shorter than a square */
	scr_paint(&s, 0x22222222u);
	wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
	CHECK_EQ(at(&s, 8, 0), 0x22222222u);
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
}

/* ---- no framebuffer -------------------------------------------------------------------------------------------- */
static void t_no_fb_is_noop(void)
{
	struct wel2_fb f;

	memset(&f, 0, sizeof(f));
	f.cp = -1;
	wel2_fb_checkpoint(&f, 0, WEL2_RGB_GREEN);
	wel2_fb_checkpoint_fail(&f);
	wel2_fb_set_rung(&f, 1, 2);
	wel2_fb_set_error(&f, "X");
	wel2_fb_checkpoint_text(&f, "X");
	wel2_fb_putc(&f, 'A');
	wel2_fb_puts(&f, "hello\n");
	CHECK_EQ(f.fmt, WEL2_FB_NONE); CHECK_EQ(f.cp, -1); CHECK_EQ(f.cx, 0); CHECK_EQ(f.cy, 0); CHECK_EQ(f.cleared, 0);
	CHECK_EQ(f.rung1, 0); CHECK_EQ(f.err_kind, 0); CHECK_EQ(f.err[0], 0); CHECK_EQ(f.label[0], 0);
}

/* ---- text ------------------------------------------------------------------------------------------------------- */
/* Expected 5 x 7 patterns written out independently of the font table (X = lit). */
static const char *GLYPH_I[7] = { ".XXX.", "..X..", "..X..", "..X..", "..X..", "..X..", ".XXX." };
static const char *GLYPH_L[7] = { "X....", "X....", "X....", "X....", "X....", "X....", "XXXXX" };
static const char *GLYPH_7[7] = { "XXXXX", "....X", "...X.", "..X..", ".X...", ".X...", ".X..." };
static const char *GLYPH_DOT[7] = { ".....", ".....", ".....", ".....", ".....", ".XX..", ".XX.." };

/* Does the cell (col, row) show the pattern at integer scale `sc`? Also checks the sixth column and the two rows
 * below the glyph (the gap of the 6 x 9 cell) are background. */
static bool cell_shows(const struct screen *s, uint32_t col, uint32_t row, const char *const pat[7])
{
	uint32_t sc = s->fb.scale, x0 = 8 + col * 6 * sc, y0 = s->fb.text_y + row * 9 * sc;
	uint32_t fg = wel2_fb_pixel(&s->fb, WEL2_RGB_WHITE), bg = wel2_fb_pixel(&s->fb, WEL2_RGB_BLACK);

	for (uint32_t cy = 0; cy < 9 * sc; cy++)
		for (uint32_t cx = 0; cx < 6 * sc; cx++) {
			uint32_t gx = cx / sc, gy = cy / sc;
			bool lit = gx < 5 && gy < 7 && pat[gy][gx] == 'X';

			if (at(s, x0 + cx, y0 + cy) != (lit ? fg : bg))
				return false;
		}
	return true;
}

static bool cell_blank(const struct screen *s, uint32_t col, uint32_t row)
{
	static const char *const blank[7] = { ".....", ".....", ".....", ".....", ".....", ".....", "....." };

	return cell_shows(s, col, row, blank);
}

static void t_glyphs_scale1(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;

		scr_new(&s, FMTS[k], 640, 200, 4);                           /* 640 / 800 = scale 1 */
		scr_paint(&s, 0x33333333u);                                  /* old image: must be wiped by the first drawing */
		CHECK_EQ(s.fb.scale, 1);
		wel2_fb_putc(&s.fb, ' ');                                    /* first drawing: wipe, band, legend */
		s.fb.cx = 0;
		/* 640 wide = 105 columns: the two legend lines come first (rows 0 and 1) */
		CHECK_EQ(s.fb.cx, 0); CHECK_EQ(s.fb.cy, 2);
		wel2_fb_puts(&s.fb, "IL7.i ~\n");
		CHECK(cell_shows(&s, 0, 2, GLYPH_I));
		CHECK(cell_shows(&s, 1, 2, GLYPH_L));
		CHECK(cell_shows(&s, 2, 2, GLYPH_7));
		CHECK(cell_shows(&s, 3, 2, GLYPH_DOT));
		CHECK(cell_shows(&s, 4, 2, GLYPH_I));
		CHECK(cell_blank(&s, 5, 2));                                 /* space */
		CHECK(cell_blank(&s, 6, 2));                                 /* unknown character -> blank */
		CHECK_EQ(s.fb.cx, 0); CHECK_EQ(s.fb.cy, 3);
		/* the old image is gone everywhere (the whole screen was wiped, the checkpoint row included) */
		CHECK_EQ(at(&s, 0, 0), wel2_fb_pixel(&s.fb, WEL2_RGB_BLACK)); CHECK_EQ(at(&s, 639, 31), wel2_fb_pixel(&s.fb, WEL2_RGB_BLACK));
		CHECK_EQ(at(&s, 639, 199), wel2_fb_pixel(&s.fb, WEL2_RGB_BLACK));
		CHECK_EQ(at(&s, 0, s.fb.text_y), wel2_fb_pixel(&s.fb, WEL2_RGB_BLACK));
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

static void t_glyphs_scale2_and_3(void)
{
	static const uint32_t widths[2] = { 800, 1200 };                /* scale 2 and 3 */

	for (int k = 0; k < 2; k++) {
		struct screen s;

		scr_new(&s, WEL2_FB_X2R10G10B10, widths[k], 400, 0);
		CHECK_EQ(s.fb.scale, 2 + k);
		wel2_fb_putc(&s.fb, ' ');
		CHECK_EQ(s.fb.cy, 2);                                        /* the legend took rows 0 and 1 */
		s.fb.cx = 0;
		wel2_fb_puts(&s.fb, "L\nI");
		CHECK(cell_shows(&s, 0, 2, GLYPH_L));
		CHECK(cell_shows(&s, 0, 3, GLYPH_I));
		CHECK(cell_blank(&s, 1, 2));
		/* one lit pixel of the 'L' at scale 2/3 covers a scale x scale block, and nothing leaks to the next block */
		uint32_t sc = s.fb.scale, fg = wel2_fb_pixel(&s.fb, WEL2_RGB_WHITE);
		uint32_t ty = s.fb.text_y + 2 * 9 * sc;                      /* row 2: the 'L' (top-left pixel lit, 2nd pixel dark) */
		CHECK_EQ(at(&s, 8, ty), fg); CHECK_EQ(at(&s, 8 + sc - 1, ty + sc - 1), fg);
		CHECK(at(&s, 8 + sc, ty) != fg);
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

static void t_cr_ignored_and_lf_newline(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 300, 200, 0);                      /* 49 columns: no legend, text from row 0 */
	wel2_fb_puts(&s.fb, "I\r\nL\r\n");                               /* what the UART path sends for "\n" */
	CHECK(cell_shows(&s, 0, 0, GLYPH_I));
	CHECK(cell_shows(&s, 0, 1, GLYPH_L));
	CHECK_EQ(s.fb.cx, 0); CHECK_EQ(s.fb.cy, 2);
	scr_free(&s);
}

static void t_wrap(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 100, 200, 3);                      /* cols = (100 - 16) / 6 = 14 */
	CHECK_EQ(s.fb.cols, 14);
	for (int i = 0; i < 14; i++)
		wel2_fb_putc(&s.fb, 'L');
	CHECK_EQ(s.fb.cx, 0); CHECK_EQ(s.fb.cy, 1);                      /* the 14th character wrapped the cursor */
	wel2_fb_putc(&s.fb, 'I');
	CHECK(cell_shows(&s, 13, 0, GLYPH_L));
	CHECK(cell_shows(&s, 0, 1, GLYPH_I));
	CHECK_EQ(s.fb.cx, 1); CHECK_EQ(s.fb.cy, 1);
	/* the last cell ends at x = 8 + 14 * 6 = 92 <= 100: nothing was drawn past the right edge */
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
}

static void t_scroll_by_clearing(void)
{
	struct screen s;
	uint32_t bg, fg;

	scr_new(&s, WEL2_FB_X8R8G8B8, 200, 81 + 9 * 3, 0);                // three text rows (text_y = 81 at scale 1)
	bg = wel2_fb_pixel(&s.fb, WEL2_RGB_BLACK);
	fg = wel2_fb_pixel(&s.fb, WEL2_RGB_WHITE);
	CHECK_EQ(s.fb.text_y, 81); CHECK_EQ(s.fb.rows, 3);
	wel2_fb_puts(&s.fb, "L\nL\nL\n");                                // fills rows 0..2, the third newline overflows
	CHECK_EQ(s.fb.cy, 0); CHECK_EQ(s.fb.cx, 0);
	for (uint32_t y = 81; y < 81 + 27; y++)                          // the text area was cleared
		for (uint32_t x = 0; x < 200; x++)
			CHECK_EQ(at(&s, x, y), bg);
	wel2_fb_putc(&s.fb, 'I');                                        // and output restarts at the top
	CHECK(cell_shows(&s, 0, 0, GLYPH_I));
	CHECK_EQ(at(&s, 8 + 2, 81), fg);
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
}

static void t_checkpoints_survive_text(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X2R10G10B10, 640, 120, 0);
	wel2_fb_checkpoint(&s.fb, 1, WEL2_RGB_GREEN);
	wel2_fb_puts(&s.fb, "HELLO\nWORLD\nAGAIN\nAND AGAIN\nAND AGAIN\n");   // forces a scroll
	CHECK_EQ(at(&s, 36, 0), wel2_fb_pixel(&s.fb, WEL2_RGB_GREEN));    // the squares are never part of the text area
	CHECK_EQ(at(&s, 59, 23), wel2_fb_pixel(&s.fb, WEL2_RGB_GREEN));
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
}

/* A long fuzz-like run over odd geometries: no store outside the buffer, whatever the text. */
static void t_bounds_odd_geometry(void)
{
	static const uint32_t dims[][3] = { { 17, 50, 0 }, { 40, 49, 5 }, { 60, 60, 1 }, { 641, 130, 3 }, { 9, 9, 0 }, { 300, 100, 2 }, { 2560, 100, 0 }, { 800, 330, 7 } };

	for (unsigned d = 0; d < sizeof(dims) / sizeof(dims[0]); d++)
		for (int k = 0; k < 2; k++) {
			struct screen s;

			scr_new(&s, FMTS[k], dims[d][0], dims[d][1], dims[d][2]);
			for (int i = 0; i < 3000; i++)
				wel2_fb_putc(&s.fb, (char)(i * 7 + (i >> 3)));       // all byte values, including > 127
			for (unsigned c = 0; c < 60; c++)
				wel2_fb_checkpoint(&s.fb, c, c % 5 == 0 ? WEL2_RGB_GREY : c % 3 ? WEL2_RGB_GREEN : WEL2_RGB_RED);
			wel2_fb_set_rung(&s.fb, 5, 4000000000u);
			wel2_fb_checkpoint_text(&s.fb, "A LABEL MUCH LONGER THAN THE STORED LIMIT OF THIRTY ONE");
			wel2_fb_set_error(&s.fb, "AN ERROR TEXT THAT IS FAR LONGER THAN THE SCREEN CAN POSSIBLY SHOW IN TWO LINES OF A NARROW PANEL");
			wel2_fb_checkpoint_fail(&s.fb);
			CHECK(scr_canaries_ok(&s));
			scr_free(&s);
		}
}

/* Looked at by eye: WEL2_FB_PPM=<file> make -C el2 test writes a 8-bit PPM of a sample screen (not a check). */
static void t_ppm_sample(void)
{
	const char *path = getenv("WEL2_FB_PPM");
	struct screen s;
	FILE *f;

	if (!path)
		return;
	scr_new(&s, WEL2_FB_X2R10G10B10, 800, 160, 0);
	for (unsigned i = 0; i < 6; i++)
		wel2_fb_checkpoint(&s.fb, i, i == 5 ? WEL2_RGB_RED : WEL2_RGB_GREEN);
	wel2_fb_puts(&s.fb, "WATARI EL2: HELLO FROM EL2\nABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789\n.:=-_X/,;()[]<>+*!?'\"%#|@\\\n");
	f = fopen(path, "wb");
	CHECK(f != NULL);
	if (f) {
		fprintf(f, "P6\n%u %u\n255\n", s.w, s.h);
		for (uint32_t y = 0; y < s.h; y++)
			for (uint32_t x = 0; x < s.w; x++) {
				uint32_t p = at(&s, x, y);
				unsigned char rgb[3] = { (unsigned char)(p >> 22), (unsigned char)(p >> 12), (unsigned char)(p >> 2) };

				fwrite(rgb, 1, 3, f);
			}
		fclose(f);
	}
	scr_free(&s);
}


/* ---- status band, error line, legend (T6h) -------------------------------------------------------------------- */
/* Colours as drawn (0xRRGGBB): the band background, the white text, the state colours, the error line. */
#define C_BAND   0x14284bu
#define C_OK     0x40ff40u
#define C_RUN    0xffc020u
#define C_FAILT  0xff6060u
#define C_ERR    0xff4040u
#define C_NOERR  0x909090u
#define C_RULE   0x606060u

static const uint8_t *font_rows(char c)
{
	static const uint8_t blank[7];

	if (c >= 'a' && c <= 'z')
		c = (char)(c - 'a' + 'A');
	for (unsigned i = 0; i < sizeof(font5x7) / sizeof(font5x7[0]); i++)
		if (font5x7[i].c == c)
			return font5x7[i].row;
	return blank;
}

/* Does the text line whose top is at pixel row y0 show exactly `str` (the glyphs of the font table, in fg on bg),
 * followed by background up to the last column? */
static bool line_is(const struct screen *s, uint32_t y0, const char *str, uint32_t fg_rgb, uint32_t bg_rgb)
{
	uint32_t sc = s->fb.scale, fg = wel2_fb_pixel(&s->fb, fg_rgb), bg = wel2_fb_pixel(&s->fb, bg_rgb);
	size_t len = strlen(str);

	for (uint32_t col = 0; col < s->fb.cols; col++) {
		const uint8_t *g = font_rows(col < len ? str[col] : ' ');

		for (uint32_t cy = 0; cy < 9 * sc; cy++)
			for (uint32_t cx = 0; cx < 6 * sc; cx++) {
				uint32_t gx = cx / sc, gy = cy / sc;
				bool lit = gx < 5 && gy < 7 && (g[gy] & (1u << (4 - gx)));

				if (at(s, 8 + col * 6 * sc + cx, y0 + cy) != (lit ? fg : bg))
					return false;
			}
	}
	return true;
}

#define L0(s) ((s)->fb.band_y)
#define L1(s) ((s)->fb.band_y + 9 * (s)->fb.scale)
#define L2(s) ((s)->fb.band_y + 18 * (s)->fb.scale)
#define E0(s) ((s)->fb.err_y)
#define E1(s) ((s)->fb.err_y + 9 * (s)->fb.scale)

static void write_ppm(const struct screen *s, const char *path)
{
	FILE *f = fopen(path, "wb");

	CHECK(f != NULL);
	if (!f)
		return;
	fprintf(f, "P6\n%u %u\n255\n", s->w, s->h);
	for (uint32_t y = 0; y < s->h; y++)
		for (uint32_t x = 0; x < s->w; x++) {
			uint32_t p = at(s, x, y);
			unsigned char rgb[3];

			if (s->fb.fmt == WEL2_FB_X2R10G10B10) {
				rgb[0] = (unsigned char)(p >> 22); rgb[1] = (unsigned char)(p >> 12); rgb[2] = (unsigned char)(p >> 2);
			} else {
				rgb[0] = (unsigned char)(p >> 16); rgb[1] = (unsigned char)(p >> 8); rgb[2] = (unsigned char)p;
			}
			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
}

/* Does the text line at pixel row y0 show `str`, drawn at integer scale sc (the catch area runs at half the text scale)? */
static bool line_is_sc(const struct screen *s, uint32_t y0, const char *str, uint32_t fg_rgb, uint32_t bg_rgb, uint32_t sc)
{
	uint32_t fg = wel2_fb_pixel(&s->fb, fg_rgb), bg = wel2_fb_pixel(&s->fb, bg_rgb);
	uint32_t cols = s->fb.cols * s->fb.scale / sc;
	size_t len = strlen(str);

	for (uint32_t col = 0; col < cols; col++) {
		const uint8_t *g = font_rows(col < len ? str[col] : ' ');

		for (uint32_t cy = 0; cy < 9 * sc; cy++)
			for (uint32_t cx = 0; cx < 6 * sc; cx++) {
				uint32_t gx = cx / sc, gy = cy / sc;
				bool lit = gx < 5 && gy < 7 && (g[gy] & (1u << (4 - gx)));

				if (at(s, 8 + col * 6 * sc + cx, y0 + cy) != (lit ? fg : bg))
					return false;
			}
	}
	return true;
}

/* Catch area (wel2.catch=1): enabling moves the scrolling text down by three half-scale rows; the first catch, the last catch and
 * the guest exception are drawn there and never overwritten by the scrolling area; the hand-over band includes the area. */
static void t_catch_area(void)
{
	struct screen s;
	uint32_t chh, cch, cy0, ty_old;

	scr_new(&s, WEL2_FB_X8R8G8B8, 2560, 1600, 0);
	chh = 54;
	cch = 27;                                                       /* a catch row: scale 6 / 2 = 3 */
	ty_old = s.fb.text_y;
	CHECK_EQ(ty_old, 306);
	wel2_fb_catch_note(&s.fb, "CATCH R S3_3_C9_C12_0 PMCR_EL0 PC=0x10 core=0 count=1");      /* before enable: kept, nothing drawn */
	CHECK(at(&s, 100, 100) == CANARY);
	wel2_fb_catch_enable(&s.fb);
	CHECK_EQ(s.fb.catch_on, 1);
	CHECK_EQ(s.fb.catch_y, ty_old - 4);
	CHECK_EQ(s.fb.text_y, ty_old + WEL2_FB_CATCH_ROWS * cch + WEL2_FB_DIAG_ROWS * 18);   /* the two photo-diagnostic rows: scale 3 * 2 / 3 = 2, 18 pixels each */
	CHECK_EQ(s.fb.text_y, ty_old + 108 + 36);
	CHECK_EQ(s.fb.rows, (1600 - s.fb.text_y) / chh);
	cy0 = s.fb.catch_y;
	wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
	CHECK_EQ(at(&s, 0, s.fb.text_y - 4), wel2_fb_pixel(&s.fb, C_RULE));           /* the rule moved below the area */
	CHECK(line_is_sc(&s, cy0, "FIRST CATCH R S3_3_C9_C12_0 PMCR_EL0 PC=0X10 CORE=0 COUNT=1", 0xffd040u, 0x301800u, 3));
	CHECK(line_is_sc(&s, cy0 + cch, "LAST  CATCH R S3_3_C9_C12_0 PMCR_EL0 PC=0X10 CORE=0 COUNT=1", 0xffd040u, WEL2_RGB_BLACK, 3));
	CHECK(line_is_sc(&s, cy0 + 3 * cch, "GUEST EXCEPTION: NONE", C_NOERR, WEL2_RGB_BLACK, 3));
	CHECK(line_is_sc(&s, cy0 + 2 * cch, "", 0xffd040u, WEL2_RGB_BLACK, 3));        /* the status row is empty until set */
	wel2_fb_catch_status(&s.fb, "MDCR STUCK=0x60 HACR=0x100000000000000 CATCH N=3 LAST=PMCCNTR_EL0");
	CHECK(line_is_sc(&s, cy0 + 2 * cch, "MDCR STUCK=0X60 HACR=0X100000000000000 CATCH N=3 LAST=PMCCNTR_EL0", 0xffd040u, WEL2_RGB_BLACK, 3));
	/* more catches: the first stays, the last row shows the newest */
	wel2_fb_catch_note(&s.fb, "TWO");
	wel2_fb_catch_note(&s.fb, "THREE");
	CHECK(line_is_sc(&s, cy0, "FIRST CATCH R S3_3_C9_C12_0 PMCR_EL0 PC=0X10 CORE=0 COUNT=1", 0xffd040u, 0x301800u, 3));
	CHECK(line_is_sc(&s, cy0 + cch, "LAST  THREE", 0xffd040u, WEL2_RGB_BLACK, 3));
	wel2_fb_catch_guest_exc(&s.fb, "GUEST EXCEPTION ESR 0x02000000 ELR 0x0000000000001000 FAR 0x0000000000002000");
	CHECK(line_is_sc(&s, cy0 + 3 * cch, "GUEST EXCEPTION ESR 0X02000000 ELR 0X0000000000001000 FAR 0X0000000000002000", WEL2_RGB_WHITE, 0xa00000u, 3));
	/* the scrolling text starts below the area and never touches it, even when it wraps and clears several times */
	for (int i = 0; i < 200; i++)
		wel2_fb_puts(&s.fb, "SCROLLING LINE\n");
	CHECK(line_is_sc(&s, cy0 + 3 * cch, "GUEST EXCEPTION ESR 0X02000000 ELR 0X0000000000001000 FAR 0X0000000000002000", WEL2_RGB_WHITE, 0xa00000u, 3));
	CHECK(line_is_sc(&s, cy0, "FIRST CATCH R S3_3_C9_C12_0 PMCR_EL0 PC=0X10 CORE=0 COUNT=1", 0xffd040u, 0x301800u, 3));
	CHECK(s.fb.cy < s.fb.rows);
	CHECK(scr_canaries_ok(&s));
	/* the band hand-over keeps the area: band_min_rows counts it */
	CHECK(wel2_fb_band_min_rows(&s.fb) >= s.fb.text_y + chh);
	scr_free(&s);
}

/* Core count (wel2_fb_cpu_on): its own field on the first band line, right of the rung / step text; never under the ticker, the
 * catch rows or the squares, whatever the console prints afterwards. */
static void t_core_count_field(void)
{
	struct screen s;
	uint32_t y0;

	scr_new(&s, WEL2_FB_X8R8G8B8, 2560, 1600, 0);
	wel2_fb_set_rung(&s.fb, 5, 5);
	wel2_fb_catch_enable(&s.fb);
	CHECK_EQ(s.fb.catch_on, 1);
	y0 = L0(&s);
	CHECK(line_is(&s, y0, "WATARI EL2  RUNG L5 STEP 5", WEL2_RGB_WHITE, C_BAND));        /* nothing before the first call */
	wel2_fb_cpu_on(&s.fb, 1, 1);
	wel2_fb_cpu_on(&s.fb, 3, 1);
	wel2_fb_cpu_on(&s.fb, 2, 0);                                                          /* a refusal is counted, no core is up */
	CHECK(line_is(&s, y0, "WATARI EL2  RUNG L5 STEP 5      CPU_ON OK 2 REF 1 UP 013", WEL2_RGB_WHITE, C_BAND));
	wel2_fb_cpu_on(&s.fb, 1, 1);                                                          /* the same core twice: still one core */
	CHECK(line_is(&s, y0, "WATARI EL2  RUNG L5 STEP 5      CPU_ON OK 2 REF 1 UP 013", WEL2_RGB_WHITE, C_BAND));
	wel2_fb_cpu_on(&s.fb, 99, 1);                                                         /* not a known core: no bit, no crash */
	CHECK_EQ(s.fb.cpu_calls, 5);
	/* console text after a band hand-over only ever touches the ticker line below the catch area */
	wel2_fb_handover(&s.fb, WEL2_FBM_BAND, wel2_fb_band_min_rows(&s.fb));
	for (int i = 0; i < 50; i++)
		wel2_fb_puts(&s.fb, "Watari EL2: catch status: SRC=PMC0 D=2064853 MDCR STUCK=0X60 HACR=0X1 CATCH N=1497889\n");
	CHECK(line_is(&s, y0, "WATARI EL2  RUNG L5 STEP 5      CPU_ON OK 2 REF 1 UP 013", WEL2_RGB_WHITE, C_BAND));
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
	/* a long rung / step text that would reach the field: the field is dropped, not drawn over it */
	scr_new(&s, WEL2_FB_X8R8G8B8, 2560, 1600, 0);
	wel2_fb_set_rung(&s.fb, 5, 4000000000u);
	wel2_fb_cpu_on(&s.fb, 1, 1);
	CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L5 STEP 4000000000", WEL2_RGB_WHITE, C_BAND));
	scr_free(&s);
}

/* Layout table: no two rectangles of the screen layout overlap, with and without the catch area, on the j293 and smaller panels. */
static void t_layout_no_overlap(void)
{
	static const uint32_t dims[][2] = { { 2560, 1600 }, { 1920, 1200 }, { 1280, 800 }, { 800, 600 } };

	for (unsigned d = 0; d < 4; d++)
		for (int catch = 0; catch < 2; catch++) {
			struct screen s;
			struct wel2_fb_region r[32];
			unsigned n;

			scr_new(&s, WEL2_FB_X8R8G8B8, dims[d][0], dims[d][1], 0);
			if (catch)
				wel2_fb_catch_enable(&s.fb);
			n = wel2_fb_layout(&s.fb, r, 32);
			CHECK(n >= (catch ? 12u : 8u));
			for (unsigned i = 0; i < n; i++) {
				CHECK(r[i].x0 < r[i].x1 && r[i].y0 < r[i].y1);
				CHECK(r[i].x1 <= s.fb.width && r[i].y1 <= s.fb.height);
				for (unsigned j = i + 1; j < n; j++) {
					bool ov = r[i].x0 < r[j].x1 && r[j].x0 < r[i].x1 && r[i].y0 < r[j].y1 && r[j].y0 < r[i].y1;

					if (ov)
						printf("overlap: %s / %s (%ux%u catch=%d)\n", r[i].name, r[j].name, dims[d][0], dims[d][1], catch);
					CHECK(!ov);
				}
			}
			if (catch && s.fb.catch_on) {
				/* the area is exactly the catch rows then the diagnostic rows (two thirds of the catch scale), contiguous, ending where the rule starts */
				unsigned cs = s.fb.scale > 1 ? s.fb.scale / 2 : 1, ds = cs * 2 / 3 ? cs * 2 / 3 : 1, first = 0, nc = 0, nd = 0;

				for (unsigned i = 0; i < n; i++) {
					if (!strcmp(r[i].name, "catch row")) {
						if (!nc++)
							first = i;
					} else if (!strcmp(r[i].name, "diag row")) {
						nd++;
					}
				}
				CHECK_EQ(nc, WEL2_FB_CATCH_ROWS);
				CHECK_EQ(nd, WEL2_FB_DIAG_ROWS);
				CHECK_EQ(r[first].y0, s.fb.catch_y);
				for (unsigned i = 0; i < WEL2_FB_CATCH_ROWS; i++)
					CHECK_EQ(r[first + i].y1 - r[first + i].y0, 9 * cs);
				for (unsigned i = 0; i < WEL2_FB_DIAG_ROWS; i++) {
					CHECK_EQ(r[first + WEL2_FB_CATCH_ROWS + i].y1 - r[first + WEL2_FB_CATCH_ROWS + i].y0, 9 * ds);
					CHECK_EQ(r[first + WEL2_FB_CATCH_ROWS + i].y0, r[first + WEL2_FB_CATCH_ROWS + i - 1].y1);   /* no gap, no overlap */
				}
				CHECK_EQ(r[first + WEL2_FB_CATCH_ROWS + WEL2_FB_DIAG_ROWS - 1].y1 + 4, s.fb.text_y);
				CHECK(!strcmp(r[n - 1].name, "ticker") && r[n - 1].y0 == s.fb.text_y);
			}
			/* the squares (0..47) end before the right edge of the first band line's field: they live in other rows */
			CHECK(WEL2_FB_MARGIN + 47 * WEL2_FB_CP_PITCH + WEL2_FB_CP_SIZE <= WEL2_FB_MARGIN + 48 * WEL2_FB_CP_PITCH);
			scr_free(&s);
		}
}

/* The catch area must not eat the guest's framebuffer: on the j293 (2560 x 1600, stride 10240, scale 6) the guest keeps at least
 * 1080 rows with wel2.fb=band, for 4 KB and 16 KB stage-2 pages. (Before: 7 full-scale rows = 378 pixel rows.) */
static void t_catch_area_j293_guest_height(void)
{
	struct wel2_fb_plan p;
	struct wel2_fb fb;

	CHECK_EQ(wel2_fb_setup(&fb, 0x9e2570000ull, 2560, 1600, 10240, "x2r10g10b10", 12), 0);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p), 0);
	CHECK_EQ(p.guest_rows, 1240);                                    /* without the catch area */
	wel2_fb_catch_enable(&fb);
	CHECK_EQ(fb.catch_on, 1);
	for (unsigned g = 12; g <= 14; g += 2) {
		CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, g, &p), 0);
		CHECK(p.guest_rows >= 1080);
		CHECK_EQ(p.guest_bytes, (uint64_t)p.guest_rows * 10240);
		CHECK_EQ(p.band_bytes % (1ull << g), 0);                      /* base alignment logic unchanged */
		CHECK_EQ(p.guest_base % (1ull << g), 0);
		CHECK_EQ(p.band_rows + p.guest_rows, 1600);
	}
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p), 0);
	CHECK_EQ(p.band_rows, 504);                                      /* text_y 450 (306 + 108 catch + 36 photo-diagnostic rows) + 54, rounded up to 8 rows; was 472 before the diagnostic rows */
	CHECK_EQ(p.guest_rows, 1096);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 12, &p), 0);
	CHECK_EQ(p.guest_rows, 1096);
}

/* Too small a panel for the area: nothing changes, the text is still kept; the first decision is final. */
static void t_catch_area_too_small(void)
{
	struct screen s;
	uint32_t ty;

	scr_new(&s, WEL2_FB_X8R8G8B8, 640, 100, 0);
	ty = s.fb.text_y;
	wel2_fb_catch_enable(&s.fb);
	CHECK_EQ(s.fb.catch_on, 0);
	CHECK_EQ(s.fb.text_y, ty);
	wel2_fb_catch_note(&s.fb, "X");
	CHECK(!strcmp(s.fb.catch_first, "X"));
	s.fb.height = 400;                                              /* it would fit now: stage1 declined, main.c must not enable */
	wel2_fb_catch_enable(&s.fb);
	CHECK_EQ(s.fb.catch_on, 0);
	CHECK_EQ(s.fb.text_y, ty);
	scr_free(&s);
}

/* The guest exception must never hide a later fatal: its text is automatic (kind 1) and any explicit one replaces it. */
static void t_error_auto(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 800, 600, 0);
	wel2_fb_set_error_auto(&s.fb, "guest exception ESR 0x1");
	CHECK_EQ(s.fb.err_kind, 1);
	CHECK(!strcmp(s.fb.err, "GUEST EXCEPTION ESR 0X1"));
	wel2_fb_set_error_auto(&s.fb, "second");                        /* automatic replaces automatic */
	CHECK(!strcmp(s.fb.err, "SECOND"));
	wel2_fb_set_error(&s.fb, "unexpected exception");               /* a fatal always draws its reason */
	CHECK_EQ(s.fb.err_kind, 2);
	CHECK(!strcmp(s.fb.err, "UNEXPECTED EXCEPTION"));
	wel2_fb_set_error_auto(&s.fb, "late guest exception");          /* ... and no automatic text replaces it */
	CHECK(!strcmp(s.fb.err, "UNEXPECTED EXCEPTION"));
	CHECK_EQ(s.fb.err_kind, 2);
	scr_free(&s);
}

/* The band texts that docs/procedures/m3a-day3-hardware.md quotes for the final held screens (the panel is not in any UART
 * log, so this is where they are checked): D1 (test guest, L5, 13 checks, last checkpoint = guest check 12 = G11, which runs
 * after G12 = check 13) and D2/D3 (EDK2: layer squares 0-8 only). */
static void t_day3_band_texts(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;

		scr_new(&s, FMTS[k], 2560, 1600, 0);
		wel2_fb_set_rung(&s.fb, 5, 5);
		for (unsigned i = 0; i <= 8; i++)
			wel2_fb_checkpoint(&s.fb, i, WEL2_RGB_GREEN);
		for (unsigned i = 17; i <= 29; i++)
			wel2_fb_checkpoint(&s.fb, i, WEL2_RGB_GREEN);
		wel2_fb_checkpoint(&s.fb, 28, WEL2_RGB_GREEN);              /* G11 reports last */
		wel2_fb_checkpoint_text(&s.fb, "HOLD: TAKE PHOTO");
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L5 STEP 5", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 28 OK (GUEST CHECK 12) HOLD: TAKE PHOTO", C_OK, C_BAND));
		CHECK(line_is(&s, L2(&s), "GUEST PASS 13 FAIL 0 SKIP 0", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, E0(&s), "LAST ERROR: NONE", C_NOERR, WEL2_RGB_BLACK));

		scr_new(&s, FMTS[k], 2560, 1600, 0);                        /* EDK2: no rung, no step, layer squares 0-8 */
		for (unsigned i = 0; i <= 8; i++)
			wel2_fb_checkpoint(&s.fb, i, WEL2_RGB_GREEN);
		wel2_fb_checkpoint_text(&s.fb, "ENTER_GUEST");
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG - STEP -", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 8 OK ENTER_GUEST", C_OK, C_BAND));
		wel2_fb_checkpoint_text(&s.fb, "HOLD: TAKE PHOTO");
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 8 OK HOLD: TAKE PHOTO", C_OK, C_BAND));
		CHECK(line_is(&s, L2(&s), "GUEST PASS 0 FAIL 0 SKIP 0", WEL2_RGB_WHITE, C_BAND));
	}
}

/* The j293 screen: 2560 x 1600, both pixel formats. The PPM fixture of the last format is written to
 * $WEL2_FB_PPM_2560 when set (looked at by eye / photographed-screen mock-up, not a check). */
static void t_band_2560(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;
		char line[16], l0[80], l1[80];

		scr_new(&s, FMTS[k], 2560, 1600, 0);
		CHECK_EQ(s.fb.scale, 6); CHECK_EQ(s.fb.cols, 70); CHECK_EQ(s.fb.rows, 23);
		/* nothing drawn yet: the panel is left alone until the first call */
		CHECK_EQ(s.fb.cleared, 0);
		CHECK(at(&s, 100, 100) == CANARY);
		wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG - STEP -", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 0 OK", C_OK, C_BAND));
		CHECK(line_is(&s, L2(&s), "GUEST PASS 0 FAIL 0 SKIP 0", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, E0(&s), "LAST ERROR: NONE", C_NOERR, WEL2_RGB_BLACK));
		CHECK(line_is(&s, E1(&s), "", C_NOERR, WEL2_RGB_BLACK));
		/* the rule, and the legend at the top of the text area (white on black) */
		CHECK_EQ(at(&s, 0, s.fb.text_y - 4), wel2_fb_pixel(&s.fb, C_RULE));
		CHECK_EQ(at(&s, 2559, s.fb.text_y - 1), wel2_fb_pixel(&s.fb, C_RULE));
		CHECK(line_is(&s, s.fb.text_y, "SQUARES 0-15: LAYER STEPS, 16+: GUEST G1-G12", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(line_is(&s, s.fb.text_y + 54, "GREEN = OK  AMBER = RUNNING  RED = FAIL  GREY = SKIP", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK_EQ(s.fb.cy, 2);

		wel2_fb_set_rung(&s.fb, 3, 2);
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L3 STEP 2", WEL2_RGB_WHITE, C_BAND));
		for (unsigned i = 1; i <= 5; i++)
			wel2_fb_checkpoint(&s.fb, i, i == 5 ? WEL2_RGB_AMBER : WEL2_RGB_GREEN);
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 5 RUNNING", C_RUN, C_BAND));
		wel2_fb_checkpoint(&s.fb, 5, WEL2_RGB_GREEN);
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 5 OK", C_OK, C_BAND));

		/* guest checks: counters follow the states, each square counted once */
		wel2_fb_checkpoint(&s.fb, 17, WEL2_RGB_AMBER);
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 17 RUNNING (GUEST CHECK 1)", C_RUN, C_BAND));
		CHECK(line_is(&s, L2(&s), "GUEST PASS 0 FAIL 0 SKIP 0", WEL2_RGB_WHITE, C_BAND));
		wel2_fb_checkpoint(&s.fb, 17, WEL2_RGB_GREEN);
		wel2_fb_checkpoint(&s.fb, 17, WEL2_RGB_GREEN);              /* repeated: still one */
		wel2_fb_checkpoint(&s.fb, 18, WEL2_RGB_GREEN);
		CHECK(line_is(&s, L2(&s), "GUEST PASS 2 FAIL 0 SKIP 0", WEL2_RGB_WHITE, C_BAND));
		wel2_fb_checkpoint(&s.fb, 19, WEL2_RGB_RED);
		wel2_fb_checkpoint(&s.fb, 20, WEL2_RGB_GREY);
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 20 SKIP (GUEST CHECK 4)", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, L2(&s), "GUEST PASS 2 FAIL 1 SKIP 1", C_FAILT, C_BAND));
		CHECK_EQ(wel2_fb_guest_pass(&s.fb), 2); CHECK_EQ(wel2_fb_guest_fail(&s.fb), 1); CHECK_EQ(wel2_fb_guest_skip(&s.fb), 1);
		wel2_fb_checkpoint(&s.fb, 17, WEL2_RGB_RED);                 /* a check changes its mind */
		CHECK(line_is(&s, L2(&s), "GUEST PASS 1 FAIL 2 SKIP 1", C_FAILT, C_BAND));
		/* the layer's own squares (0..15) are not guest checks */
		wel2_fb_checkpoint(&s.fb, 15, WEL2_RGB_RED);
		CHECK_EQ(wel2_fb_guest_fail(&s.fb), 2);
		wel2_fb_checkpoint(&s.fb, 6, WEL2_RGB_GREEN);

		/* the automatic error text, then an explicit one that is not replaced */
		CHECK(line_is(&s, E0(&s), "LAST ERROR: CHECKPOINT 15 FAILED", C_ERR, WEL2_RGB_BLACK));
		wel2_fb_checkpoint_text(&s.fb, "g4 timer");
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 6 OK G4 TIMER", C_OK, C_BAND));
		wel2_fb_set_error(&s.fb, "sync abort at EL2, ESR=0x96000045 FAR=0x00000000deadbeef; elr=0x9f0001234 spsr=0x600003c9 x0=1");
		/* upper-cased, 70 columns on the first line (12 are "LAST ERROR: "), the rest on the second, cut at 128 */
		{
			const char *t = "SYNC ABORT AT EL2, ESR=0X96000045 FAR=0X00000000DEADBEEF; ELR=0X9F0001234 SPSR=0X600003C9 X0=1";

			memcpy(l0, "LAST ERROR: ", 12); memcpy(l0 + 12, t, 58); l0[70] = 0;
			memcpy(l1, t + 58, strlen(t + 58) + 1);
			CHECK(line_is(&s, E0(&s), l0, C_ERR, WEL2_RGB_BLACK));
			CHECK(line_is(&s, E1(&s), l1, C_ERR, WEL2_RGB_BLACK));
		}
		wel2_fb_checkpoint(&s.fb, 7, WEL2_RGB_RED);                  /* automatic text must not replace it */
		wel2_fb_checkpoint_fail(&s.fb);
		CHECK_EQ(s.fb.err_kind, 2); CHECK_EQ(strncmp(s.fb.err, "SYNC ABORT", 10), 0);

		/* the error line and the band persist across scrolls; the legend comes back at the top */
		for (int i = 0; i < 100; i++) {
			snprintf(line, sizeof(line), "LINE %d\n", i);
			wel2_fb_puts(&s.fb, line);
		}
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L3 STEP 2", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, E0(&s), l0, C_ERR, WEL2_RGB_BLACK));
		CHECK(line_is(&s, E1(&s), l1, C_ERR, WEL2_RGB_BLACK));
		CHECK_EQ(s.fb.err_kind, 2);
		CHECK(line_is(&s, s.fb.text_y, "SQUARES 0-15: LAYER STEPS, 16+: GUEST G1-G12", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		/* clear the explicit error: back to NONE */
		wel2_fb_set_error(&s.fb, "");
		CHECK(line_is(&s, E0(&s), "LAST ERROR: NONE", C_NOERR, WEL2_RGB_BLACK));
		CHECK(line_is(&s, E1(&s), "", C_NOERR, WEL2_RGB_BLACK));
		CHECK(scr_canaries_ok(&s));
		if (k == 1 && getenv("WEL2_FB_PPM_2560"))
			write_ppm(&s, getenv("WEL2_FB_PPM_2560"));
		scr_free(&s);
	}
}

/* Exact text of the two lines after a scroll: the error text is the very same line, drawn once, never scrolled. */
static void t_error_persists_across_scrolls(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;
		char line[16];

		scr_new(&s, FMTS[k], 2560, 1600, 0);
		wel2_fb_set_rung(&s.fb, 0, 0);
		wel2_fb_set_error(&s.fb, "DABT AT EL2 FAR=0X1000");
		for (int i = 0; i < 200; i++) {
			snprintf(line, sizeof(line), "LINE %d\n", i);
			wel2_fb_puts(&s.fb, line);
		}
		CHECK(line_is(&s, E0(&s), "LAST ERROR: DABT AT EL2 FAR=0X1000", C_ERR, WEL2_RGB_BLACK));
		CHECK(line_is(&s, E1(&s), "", C_ERR, WEL2_RGB_BLACK));
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L0 STEP 0", WEL2_RGB_WHITE, C_BAND));
		/* 200 lines of output on a 23-row area (21 usable after the legend) scrolled several times */
		CHECK(s.fb.cy < s.fb.rows);
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

/* T17: the guest's per-check summary block (header, 13 check lines (G1-G12, E9), 2 MPIDR lines, then 2 more lines of the layer)
 * is reserved with wel2_fb_reserve: whatever the log position before it, all lines are on the panel afterwards,
 * one under the other, below the legend, inside the text area, with the band and the error line untouched. */
static void t_summary_block(void)
{
	static const char *const L[16] = {
		"WATARI EL1: SUMMARY G1-G12 PASS 12 FAIL 0",
		"WATARI EL1: G1 PASS MPIDR 0X0",
		"WATARI EL1: G2 PASS VERSION 0X10001 FEATURES CPU_ON=0 RESE",
		"WATARI EL1: G3 PASS GIC FIELD 1 PAUTH SIGN+AUTH OK TAMPER",
		"WATARI EL1: G4 PASS GICD_TYPER 0X17A001D IIDR 0X43B REDIST",
		"WATARI EL1: G5A PASS SRE 0X7 IGRPEN1 1 BPR1 7 TALL1-TRAPS",
		"WATARI EL1: G5B PASS PMR 0XF0 CTLR 0X8C00 FLIPPED 0X8C02 R",
		"WATARI EL1: G6 PASS IDLE IAR 1023 SGI 1 TAKEN, ACK INTID 1",
		"WATARI EL1: G7 PASS INTID 27 TICKS 5",
		"WATARI EL1: G8 PASS INTID 30 TICKS 5",
		"WATARI EL1: G9 PASS UP 7 SGI2 7",
		"WATARI EL1: G10 PASS CPU 1 AFFINITY_INFO=1 CPU_ON AGAIN=0",
		"WATARI EL1: G11 PASS SUMMARY PASS 11 FAIL 0 EXCEPTIONS 0 R",
		"WATARI EL1: G12 PASS X2R10G10B10 2560X1240 BAND 360 BARS RG",
		"WATARI EL1: MPIDR 0X0 0X1 0X2 0X3",
		"WATARI EL1: MPIDR 0X100 0X101 0X102 0X103",
	};
	char buf[100];

	for (unsigned pre = 0; pre < 45; pre++) {        /* every cursor position, several wraps of the log area */
		struct screen s;
		uint32_t row0;

		scr_new(&s, WEL2_FB_X2R10G10B10, 2560, 1600, 0);
		CHECK_EQ(s.fb.rows, 23);
		CHECK(WEL2_SUMMARY_LINES >= 16 + 2 && WEL2_SUMMARY_LINES + 2 <= s.fb.rows);
		wel2_fb_set_rung(&s.fb, 3, 0);
		for (unsigned i = 0; i < pre; i++)
			wel2_fb_puts(&s.fb, "FILLER LINE\n");
		wel2_fb_reserve(&s.fb, WEL2_SUMMARY_LINES);
		CHECK(s.fb.cy + WEL2_SUMMARY_LINES <= s.fb.rows);
		row0 = s.fb.cy;
		for (unsigned i = 0; i < 16; i++) {
			snprintf(buf, sizeof(buf), "%s\n", L[i]);
			wel2_fb_puts(&s.fb, buf);
		}
		/* The real tail (psci.c final_stats, util.c g_fb_mute): about 25 statistics lines go to the UART only, so
		 * the panel sees none of them; then the reset line and the HOLD line. */
		wel2_fb_puts(&s.fb, "WATARI EL2: PSCI SYSTEM_RESET -> WATCHDOG (NO FIRMWARE)\nWATARI EL2: HOLD: TAKE THE PHOTO\n");
		CHECK_EQ(s.fb.cy, row0 + 18);               /* no scroll in the middle of the block */
		for (unsigned i = 0; i < 16; i++)
			CHECK(line_is(&s, s.fb.text_y + (row0 + i) * 54, L[i], WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(line_is(&s, s.fb.text_y, "SQUARES 0-15: LAYER STEPS, 16+: GUEST G1-G12", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(line_is(&s, s.fb.text_y + (row0 + 17) * 54, "WATARI EL2: HOLD: TAKE THE PHOTO", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(line_is(&s, s.fb.text_y + (row0 + 16) * 54, "WATARI EL2: PSCI SYSTEM_RESET -> WATCHDOG (NO FIRMWARE)", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(row0 >= 2 && s.fb.text_y + (row0 + 18) * 54 <= s.h);   /* below the legend, inside the panel */
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L3 STEP 0", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, E0(&s), "LAST ERROR: NONE", C_NOERR, WEL2_RGB_BLACK));
		if (pre == 0) {                 /* control: the same 25 lines sent to the panel DO wipe the block's start */
			for (unsigned i = 0; i < 25; i++)
				wel2_fb_puts(&s.fb, "WATARI EL2: STATS: LR INJECTIONS = 0X000000000000000A\n");
			CHECK(!line_is(&s, s.fb.text_y + row0 * 54, L[0], WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		}
		if (pre == 44 && getenv("WEL2_FB_PPM_SUMMARY"))
			write_ppm(&s, getenv("WEL2_FB_PPM_SUMMARY"));
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
	/* a reserve in the middle of a line starts on a new row */
	{
		struct screen s;

		scr_new(&s, WEL2_FB_X8R8G8B8, 2560, 1600, 0);
		wel2_fb_puts(&s.fb, "PARTIAL");
		wel2_fb_reserve(&s.fb, WEL2_SUMMARY_LINES);
		CHECK_EQ(s.fb.cx, 0);
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
	/* a screen too small for the block: no reserve (no clear loop), text still works */
	{
		struct screen s;

		scr_new(&s, WEL2_FB_X8R8G8B8, 800, 200, 0);
		wel2_fb_puts(&s.fb, "A\n");
		wel2_fb_reserve(&s.fb, WEL2_SUMMARY_LINES);
		CHECK(s.fb.cy < s.fb.rows);
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

/* QEMU-like 800 x 600: scale 2, 65 columns, 26 rows; the same layout, nothing clipped. */
static void t_band_800x600(void)
{
	for (int k = 0; k < 2; k++) {
		struct screen s;

		scr_new(&s, FMTS[k], 800, 600, 16);
		CHECK_EQ(s.fb.scale, 2); CHECK_EQ(s.fb.cols, 65); CHECK_EQ(s.fb.text_y, 32 + 54 + 36 + 4); CHECK_EQ(s.fb.rows, 26);
		wel2_fb_set_rung(&s.fb, 1, 1);
		wel2_fb_checkpoint(&s.fb, 2, WEL2_RGB_GREEN);
		wel2_fb_puts(&s.fb, "HELLO\n");
		CHECK(line_is(&s, L0(&s), "WATARI EL2  RUNG L1 STEP 1", WEL2_RGB_WHITE, C_BAND));
		CHECK(line_is(&s, L1(&s), "CHECKPOINT 2 OK", C_OK, C_BAND));
		CHECK(line_is(&s, s.fb.text_y, "SQUARES 0-15: LAYER STEPS, 16+: GUEST G1-G12", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(line_is(&s, s.fb.text_y + 2 * 18, "HELLO", WEL2_RGB_WHITE, WEL2_RGB_BLACK));
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

/* Small screens: the band is clipped or left out, nothing is stored outside, text still works where it fits. */
static void t_band_small_screens(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X8R8G8B8, 64, 70, 0);                        /* band does not fit: no band, no text rows */
	CHECK_EQ(s.fb.rows, 0);
	wel2_fb_set_rung(&s.fb, 1, 1);
	wel2_fb_set_error(&s.fb, "X");
	wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
	wel2_fb_puts(&s.fb, "ABC\n");
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
	/* the first line of the band fits, the rest does not */
	scr_new(&s, WEL2_FB_X2R10G10B10, 123, 45, 1);
	wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_RED);
	wel2_fb_set_error(&s.fb, "A LONG ERROR");
	CHECK(scr_canaries_ok(&s));
	scr_free(&s);
	/* narrow: cols < 56, so no legend, and the first text row is free for the first character */
	scr_new(&s, WEL2_FB_X8R8G8B8, 300, 200, 0);
	wel2_fb_putc(&s.fb, 'I');
	CHECK(cell_shows(&s, 0, 0, GLYPH_I));
	scr_free(&s);
}

/* The squares fall on the checkpoint row and the status band stays the same when a square fails at the right edge. */
static void t_fatal_error_text(void)
{
	struct screen s;

	scr_new(&s, WEL2_FB_X2R10G10B10, 2560, 1600, 0);
	wel2_fb_checkpoint(&s.fb, 3, WEL2_RGB_GREEN);
	wel2_fb_checkpoint_fail(&s.fb);
	CHECK(line_is(&s, L1(&s), "CHECKPOINT 3 FAIL", C_FAILT, C_BAND));
	CHECK(line_is(&s, E0(&s), "LAST ERROR: FATAL AT CHECKPOINT 3", C_ERR, WEL2_RGB_BLACK));
	scr_free(&s);
}

/* ---- FDT lookup ------------------------------------------------------------------------------------------------- */
enum { FB_OK, FB_DISABLED, FB_NO_COMPAT, FB_NO_REG, FB_NO_FORMAT, FB_BAD_FORMAT, FB_UNDER_SOC, FB_NO_CHOSEN, FB_SMALL_REG, FB_RESERVED, FB_OKAY };

/* j293-shaped: root cells 2/2, /chosen with the node m1n1 fills. `serial` adds the property the code must never
 * look at. */
static void *fb_tree(struct fdtb *b, int variant, const char *format, bool serial, unsigned chosen_cells)
{
	uint8_t fmtlen = (uint8_t)(strlen(format) + 1);

	fb_init(b);
	fb_begin(b, "");
	fb_u32(b, "#address-cells", 2);
	fb_u32(b, "#size-cells", 2);
	fb_strs(b, "compatible", "apple,j293\0apple,t8103\0", 24);
	if (serial)
		fb_strs(b, "serial-number", "F5K0000SECRET\0", 14);
	fb_begin(b, "soc");
	fb_u32(b, "#address-cells", 2);
	fb_u32(b, "#size-cells", 2);
	if (variant == FB_UNDER_SOC) {
		fb_begin(b, "framebuffer@9e2570000");
		fb_strs(b, "compatible", "simple-framebuffer\0", 19);
		fb_reg(b, 2, 2, 0x9e2570000ull, 0xfa0000);
		fb_u32(b, "width", 2560); fb_u32(b, "height", 1600); fb_u32(b, "stride", 10240);
		fb_strs(b, "format", format, fmtlen);
		fb_end(b);
	}
	fb_end(b);
	fb_begin(b, "chosen");
	if (chosen_cells) {
		fb_u32(b, "#address-cells", chosen_cells);
		fb_u32(b, "#size-cells", chosen_cells);
	}
	if (variant != FB_UNDER_SOC && variant != FB_NO_CHOSEN) {
		fb_strs(b, "bootargs", "wel2.step=1\0", 12);
		fb_begin(b, "framebuffer@9e2570000");
		if (variant != FB_NO_COMPAT)
			fb_strs(b, "compatible", "simple-framebuffer\0", 19);
		else
			fb_strs(b, "compatible", "simple-bus\0", 11);
		if (variant == FB_DISABLED)
			fb_strs(b, "status", "disabled\0", 9);
		if (variant == FB_RESERVED)
			fb_strs(b, "status", "reserved\0", 9);
		if (variant == FB_OKAY)
			fb_strs(b, "status", "okay\0", 5);
		if (variant == FB_SMALL_REG) {
			fb_reg(b, 2, 2, 0x9e2570000ull, 0xfa0000 - 4);      /* one word short of the screen */
		} else if (variant != FB_NO_REG) {
			if (chosen_cells == 1)
				fb_reg(b, 1, 1, 0xe2570000ull, 0xfa0000);
			else
				fb_reg(b, 2, 2, 0x9e2570000ull, 0xfa0000);
		}
		fb_u32(b, "width", 2560);
		fb_u32(b, "height", 1600);
		fb_u32(b, "stride", 10240);
		if (variant == FB_BAD_FORMAT)
			fb_strs(b, "format", "a8r8g8b8\0", 9);
		else if (variant != FB_NO_FORMAT)
			fb_strs(b, "format", format, fmtlen);
		fb_end(b);
	}
	fb_end(b);
	fb_end(b);
	return fb_finish(b);
}

static void t_fdt_present(void)
{
	struct fdtb b;
	struct wel2_fb f;
	void *fdt = fb_tree(&b, FB_OK, "x2r10g10b10", true, 0);

	CHECK_EQ(fdt_get_framebuffer(fdt, &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_X2R10G10B10);
	CHECK_EQ(f.base, 0x9e2570000ull);
	CHECK_EQ(f.width, 2560); CHECK_EQ(f.height, 1600); CHECK_EQ(f.stride, 10240);
	CHECK_EQ(wel2_fb_bytes(&f), 0xfa0000);                          /* 16 384 000: the node's own reg size */
	CHECK_EQ(f.cp, -1);

	fdt = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	CHECK_EQ(fdt_get_framebuffer(fdt, &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_X8R8G8B8);

	fdt = fb_tree(&b, FB_OKAY, "x8r8g8b8", false, 0);              /* status "okay" is usable */
	CHECK_EQ(fdt_get_framebuffer(fdt, &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_X8R8G8B8);

	/* /chosen with its own 1/1 cells: reg is <0xe2570000 0xfa0000> */
	fdt = fb_tree(&b, FB_OK, "x8r8g8b8", false, 1);
	CHECK_EQ(fdt_get_framebuffer(fdt, &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_X8R8G8B8); CHECK_EQ(f.base, 0xe2570000ull);
}

static void t_fdt_absent_or_unusable(void)
{
	static const int variants[] = { FB_DISABLED, FB_NO_COMPAT, FB_NO_REG, FB_NO_FORMAT, FB_BAD_FORMAT, FB_UNDER_SOC, FB_SMALL_REG, FB_RESERVED,
					FB_NO_CHOSEN };
	struct fdtb b;
	struct wel2_fb f;

	for (unsigned i = 0; i < sizeof(variants) / sizeof(variants[0]); i++) {
		void *fdt = fb_tree(&b, variants[i], "x2r10g10b10", false, 0);

		memset(&f, 0xaa, sizeof(f));
		CHECK_EQ(fdt_get_framebuffer(fdt, &f), 0);                  // walked fine, nothing usable
		CHECK_EQ(f.fmt, WEL2_FB_NONE);
		CHECK_EQ(wel2_fb_bytes(&f), 0);
		CHECK_EQ(f.cp, -1);
	}
}

/* QEMU-shaped tree: no /chosen/framebuffer. */
static void t_fdt_qemu_shape(void)
{
	struct fdtb b;
	struct wel2_fb f;

	fb_init(&b);
	fb_begin(&b, "");
	fb_u32(&b, "#address-cells", 2);
	fb_u32(&b, "#size-cells", 2);
	fb_begin(&b, "chosen");
	fb_strs(&b, "bootargs", "wel2.e2h=0\0", 11);
	fb_end(&b);
	fb_begin(&b, "memory@40000000");
	fb_reg(&b, 2, 2, 0x40000000ull, 0x40000000ull);
	fb_end(&b);
	fb_end(&b);
	CHECK_EQ(fdt_get_framebuffer(fb_finish(&b), &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_NONE);
}

static void t_fdt_malformed(void)
{
	struct fdtb b;
	struct wel2_fb f;
	uint8_t *p;

	/* bad magic */
	p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	p[0] ^= 0xff;
	memset(&f, 0xaa, sizeof(f));
	CHECK_EQ(fdt_get_framebuffer(p, &f), -1);
	CHECK_EQ(f.fmt, WEL2_FB_NONE);

	/* structure block cut in the middle of the framebuffer node (size fields claim less than is needed) */
	p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	uint32_t st_len = (uint32_t)(p[36] << 24 | p[37] << 16 | p[38] << 8 | p[39]);
	for (uint32_t cut = 8; cut < st_len; cut += 36) {
		p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
		fb_put32(p + 36, st_len - cut);
		memset(&f, 0xaa, sizeof(f));
		int r = fdt_get_framebuffer(p, &f);
		CHECK(r == -1 || r == 0);                                   // never a crash or an out-of-bounds read
		if (r == -1)
			CHECK_EQ(f.fmt, WEL2_FB_NONE);
	}

	/* unknown structure token */
	p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	fb_put32(p + 64 + 8, 0x77);                                      // overwrites the first token after the root name
	CHECK_EQ(fdt_get_framebuffer(p, &f), -1);

	/* a property whose length runs past the structure block */
	p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	for (uint32_t off = 64; off + 12 < st_len + 64; off += 4)
		if (p[off + 3] == 3 && p[off] == 0 && p[off + 1] == 0 && p[off + 2] == 0) {   // a FDT_PROP token
			fb_put32(p + off + 4, 0x7fffffff);
			break;
		}
	CHECK_EQ(fdt_get_framebuffer(p, &f), -1);

	/* absurd geometry from a well-formed blob is refused by the validation, not drawn */
	p = fb_tree(&b, FB_OK, "x8r8g8b8", false, 0);
	for (uint32_t off = 64; off + 12 < st_len + 64; off += 4)        // find "width" value: 2560 = 0x0a00
		if (p[off] == 0 && p[off + 1] == 0 && p[off + 2] == 0x0a && p[off + 3] == 0x00) {
			fb_put32(p + off, 0x10000000u);
			break;
		}
	CHECK_EQ(fdt_get_framebuffer(p, &f), 0);
	CHECK_EQ(f.fmt, WEL2_FB_NONE);
}

/* ---- stage-1 mapping -------------------------------------------------------------------------------------------- */
static uint8_t pool[WEL2_S1_POOL_BYTES] __attribute__((aligned(16384)));

/* The j293 numbers: RAM at 0x8_0000_0000 up to 0x9_df61_0000 (2 MB-rounded: 0x9df600000), framebuffer 16 384 000
 * bytes at 0x9_e257_0000, which lies above the RAM. 16 KB granule, 36-bit input range. */
static void t_s1_map_fb_j293(void)
{
	for (int e2h = 0; e2h <= 1; e2h++) {
		struct wel2_pt pt;
		struct wel2_ram ram;
		struct wel2_s1_layout lay = { 0, 0, 0 };
		const uint64_t fbase = 0x9e2570000ull, fsize = 1600ull * 10240;
		uint64_t pa, at_, ap1 = e2h ? 0 : (1ULL << 6);
		unsigned lv, before;

		CHECK_EQ(wel2_ram_set(&ram, 0x800000000ull, 0x9df610000ull - 0x800000000ull, 0x800000000ull,
				      1ULL << 36), 0);
		CHECK_EQ(wel2_pt_init(&pt, pool, sizeof(pool), WEL2_GRAN_16K, wel2_s1_va_bits(WEL2_GRAN_16K)), 0);
		CHECK_EQ(wel2_s1_build(&pt, &ram, &lay, e2h != 0), 0);
		before = pt.used;
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, fbase, fsize, e2h != 0), 0);
		printf("    fb map e2h %d: %u tables before, %u after, pool %u\n", e2h, before, pt.max_used,
		       WEL2_S1_POOL_BYTES >> WEL2_GRAN_16K);
		CHECK(pt.max_used * (1ULL << WEL2_GRAN_16K) <= WEL2_S1_POOL_BYTES);

		/* first and last page: Normal non-cacheable (AttrIndx 2), accessed, outer shareable, XN */
		uint64_t xn = e2h ? ((1ULL << 53) | (1ULL << 54)) : (1ULL << 54);
		uint64_t want = (1ULL << 10) | (2ULL << 8) | ((uint64_t)WEL2_S1_ATTR_NC << 2) | ap1 | xn;

		CHECK(wel2_pt_walk(&pt, fbase & ~0x3fffULL, &pa, &at_, &lv));
		CHECK_EQ(at_, want);
		CHECK(wel2_pt_walk(&pt, fbase + fsize - 4, &pa, &at_, &lv));
		CHECK_EQ(pa, (fbase + fsize - 4)); CHECK_EQ(at_, want);
		CHECK(!wel2_pt_walk(&pt, ((fbase + fsize + 0x3fff) & ~0x3fffULL), NULL, NULL, NULL));   // page after: unmapped
		CHECK(!wel2_pt_walk(&pt, (fbase & ~0x3fffULL) - 0x4000, NULL, NULL, NULL));
		CHECK_EQ(WEL2_MAIR_EL2_VALUE & 0xff0000, 0x440000);           // Attr2 = 0x44
		CHECK_EQ((WEL2_MAIR_EL2_VALUE >> 8) & 0xff, 0xff);            // Attr1 unchanged
		CHECK_EQ(WEL2_MAIR_EL2_VALUE & 0xff, 0x00);                   // Attr0 unchanged

		/* refusals: inside the RAM, straddling its end, below it, beyond the input range, empty */
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, 0x900000000ull, 0x100000, e2h != 0), -1);
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, ram.end - 0x1000, 0x100000, e2h != 0), -1);
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, 0x700000000ull, 0x100000, e2h != 0), -1);
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, 1ULL << 40, 0x100000, e2h != 0), -1);
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, fbase, 0, e2h != 0), -1);
	}
}

static void t_s1_map_fb_both_granules(void)
{
	for (unsigned g = WEL2_GRAN_4K; g <= WEL2_GRAN_16K; g += 2) {
		struct wel2_pt pt;
		struct wel2_ram ram;
		struct wel2_s1_layout lay = { 0, 0, 0 };
		uint64_t at_;

		CHECK_EQ(wel2_ram_set(&ram, 0x40000000ull, 0x40000000ull, 0x40000000ull, 1ULL << wel2_s1_va_bits(g)), 0);
		CHECK_EQ(wel2_pt_init(&pt, pool, sizeof(pool), g, wel2_s1_va_bits(g)), 0);
		CHECK_EQ(wel2_s1_build(&pt, &ram, &lay, true), 0);
		CHECK_EQ(wel2_s1_map_fb(&pt, &ram, 0x80000000ull + 0x1230, 0x4000, true), 0);   // unaligned base: rounded out
		CHECK(wel2_pt_walk(&pt, 0x80001230ull & ~((1ull << g) - 1), NULL, &at_, NULL));   // rounded out to the page
		CHECK_EQ((at_ >> 2) & 7, WEL2_S1_ATTR_NC);
	}
}

/* ---- E9: the hand-over plan and the band / guest modes ------------------------------------------------------------- */
static struct wel2_fb fb_geo(uint64_t base, uint32_t w, uint32_t h, uint32_t stride)
{
	struct wel2_fb fb;

	CHECK_EQ(wel2_fb_setup(&fb, base, w, h, stride, "x2r10g10b10", 12), 0);
	return fb;
}

static void t_plan_rounding(void)
{
	struct wel2_fb_plan p;
	struct wel2_fb fb = fb_geo(0x9e2570000ull, 2560, 1600, 10240);       /* the j293: stride 10240, scale 6 */

	CHECK_EQ(wel2_fb_band_min_rows(&fb), 306 + 54);                      /* text_y + one text line */
	for (unsigned g = 12; g <= 14; g += 2) {
		CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, g, &p), 0);
		CHECK_EQ(p.band_rows, 360);                                  /* already a multiple of 8 (16 KB) and 2 (4 KB) */
		CHECK_EQ(p.band_bytes, 360ull * 10240);
		CHECK_EQ(p.band_bytes % (1ull << g), 0);
		CHECK_EQ(p.guest_rows, 1240);
		CHECK_EQ(p.guest_base, 0x9e2570000ull + 360ull * 10240);
		CHECK_EQ(p.guest_bytes, 1240ull * 10240);
		CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_GUEST, g, &p), 0);
		CHECK_EQ(p.band_rows, 0);
		CHECK_EQ(p.guest_base, 0x9e2570000ull);
		CHECK_EQ(p.guest_bytes, 16384000ull);
		CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_LAYER, g, &p), 0);
		CHECK_EQ(p.guest_bytes, 0);
	}
	/* 10240-byte rows: the step is 8 rows for 16 KB pages and 2 rows for 4 KB: a minimum of 361 rounds up to 368 / 362 */
	{
		struct wel2_fb odd = fb;

		odd.text_y = 307;
		CHECK_EQ(wel2_fb_plan(&odd, WEL2_FBM_BAND, 14, &p), 0);
		CHECK_EQ(p.band_rows, 368);
		CHECK_EQ(wel2_fb_plan(&odd, WEL2_FBM_BAND, 12, &p), 0);
		CHECK_EQ(p.band_rows, 362);
	}
	/* a stride that is not a multiple of the page's nice divisors: 1000 px = 4000 bytes (scale 2, minimum 144 rows):
	 * 16 KB needs a multiple of 512 rows, 4 KB of 128 */
	fb = fb_geo(0x80000000ull, 1000, 2048, 4000);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p), 0);
	CHECK_EQ(p.band_rows, 512);
	CHECK_EQ(p.band_bytes % 16384, 0);
	CHECK_EQ(p.guest_rows, 1536);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 12, &p), 0);
	CHECK_EQ(p.band_rows, 256);
	CHECK_EQ(p.band_bytes % 4096, 0);
}

static void t_plan_refusals(void)
{
	struct wel2_fb_plan p;
	struct wel2_fb fb = fb_geo(0x9e2570000ull, 2560, 1600, 10240), none = { 0 };

	CHECK(wel2_fb_plan(&none, WEL2_FBM_BAND, 14, &p) != 0);               /* no framebuffer */
	CHECK(wel2_fb_plan(&none, WEL2_FBM_GUEST, 14, &p) != 0);
	CHECK_EQ(wel2_fb_plan(&none, WEL2_FBM_LAYER, 14, &p), 0);
	CHECK(wel2_fb_plan(&fb, 7, 14, &p) != 0);                            /* unknown mode */
	fb.base += 0x1000;                                                   /* not 16 KB aligned (fine for 4 KB) */
	CHECK(wel2_fb_plan(&fb, WEL2_FBM_GUEST, 14, &p) != 0);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_GUEST, 12, &p), 0);
	fb = fb_geo(0x1000000ull, 1366, 768, 4 * 1366);                       /* 5464-byte rows: 2048 rows needed for 16 KB */
	CHECK(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p) != 0);
	CHECK(wel2_fb_plan(&fb, WEL2_FBM_GUEST, 14, &p) != 0);               /* 768 x 5464 is not a whole number of pages */
	fb = fb_geo(0x1000000ull, 640, 96, 2560);                            /* band would be 96 rows: no row left for the guest */
	CHECK(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p) != 0);
	fb = fb_geo(0x1000000ull, 640, 128, 2560);
	CHECK_EQ(wel2_fb_plan(&fb, WEL2_FBM_BAND, 14, &p), 0);
	CHECK_EQ(p.band_rows, 96);
	CHECK_EQ(p.guest_rows, 32);
}

/* Band hand-over: stores stay in the band rows, the text goes to a one-line ticker, take-back repaints. Guest hand-over: no
 * store at all. Run on a host buffer with canaries; the guest part is filled with a sentinel that must survive. */
static void t_handover_band_and_guest(void)
{
	for (unsigned mode = WEL2_FBM_BAND; mode <= WEL2_FBM_GUEST; mode++) {
		struct screen s;
		struct wel2_fb_plan p;
		const uint32_t SENT = 0x00123456u;
		size_t bytes;
		uint32_t *copy;

		scr_new(&s, WEL2_FB_X8R8G8B8, 640, 480, 0);
		{
			struct wel2_fb tmp = s.fb;

			tmp.base = 0x40000000ull;                            /* the plan needs a page-aligned base, the host buffer has none */
			CHECK_EQ(wel2_fb_plan(&tmp, mode, 14, &p), 0);
		}
		bytes = (size_t)s.stride_words * s.h * 4;
		wel2_fb_checkpoint(&s.fb, 0, WEL2_RGB_GREEN);
		wel2_fb_puts(&s.fb, "BEFORE THE HAND-OVER\nSECOND LINE\n");
		wel2_fb_handover(&s.fb, mode, p.band_rows);
		for (uint32_t y = p.band_rows; y < s.h; y++)                 /* the guest's part */
			for (uint32_t x = 0; x < s.w; x++)
				s.pix[(size_t)y * s.stride_words + x] = SENT;
		copy = malloc(bytes);
		memcpy(copy, s.pix, bytes);
		wel2_fb_puts(&s.fb, "AFTER: GUEST LOG LINE\nNEXT TICKER LINE\n");
		wel2_fb_checkpoint(&s.fb, 16 + 1, WEL2_RGB_GREEN);
		wel2_fb_checkpoint_text(&s.fb, "SOME LABEL");
		wel2_fb_set_error(&s.fb, "AN ERROR");
		wel2_fb_reserve(&s.fb, 18);
		for (uint32_t y = p.band_rows; y < s.h; y++)                 /* nothing below the band moved, either mode */
			for (uint32_t x = 0; x < s.w; x++)
				CHECK_EQ(s.pix[(size_t)y * s.stride_words + x], SENT);
		CHECK(scr_canaries_ok(&s));
		if (mode == WEL2_FBM_GUEST) {                                /* not one pixel changed in the whole panel */
			CHECK(memcmp(copy, s.pix, bytes) == 0);
		} else {                                                     /* the band did change: ticker, square, label */
			CHECK(memcmp(copy, s.pix, (size_t)s.stride_words * p.band_rows * 4) != 0);
			CHECK_EQ(s.fb.cp, 17);
		}
		free(copy);
		/* fatal(): the checkpoint-fail path gives the whole panel back and prints below the band again */
		wel2_fb_checkpoint_fail(&s.fb);
		CHECK_EQ(s.fb.hand, WEL2_FBH_NONE);
		wel2_fb_puts(&s.fb, "DUMP");
		{
			bool changed = false;

			for (uint32_t y = p.band_rows; y < s.h && !changed; y++)
				for (uint32_t x = 0; x < s.w; x++)
					if (s.pix[(size_t)y * s.stride_words + x] != SENT) {
						changed = true;
						break;
					}
			CHECK(changed);                                          /* the layer printed over the guest's picture */
		}
		CHECK(scr_canaries_ok(&s));
		scr_free(&s);
	}
}

int main(void)
{
	RUN(t_pixel_formats);
	RUN(t_setup_validation);
	RUN(t_checkpoint);
	RUN(t_checkpoint_fail_without_any);
	RUN(t_checkpoint_screen_too_small);
	RUN(t_no_fb_is_noop);
	RUN(t_glyphs_scale1);
	RUN(t_glyphs_scale2_and_3);
	RUN(t_cr_ignored_and_lf_newline);
	RUN(t_wrap);
	RUN(t_scroll_by_clearing);
	RUN(t_checkpoints_survive_text);
	RUN(t_bounds_odd_geometry);
	RUN(t_ppm_sample);
	RUN(t_band_2560);
	RUN(t_day3_band_texts);
	RUN(t_error_persists_across_scrolls);
	RUN(t_band_800x600);
	RUN(t_summary_block);
	RUN(t_band_small_screens);
	RUN(t_fatal_error_text);
	RUN(t_fdt_present);
	RUN(t_fdt_absent_or_unusable);
	RUN(t_fdt_qemu_shape);
	RUN(t_fdt_malformed);
	RUN(t_s1_map_fb_j293);
	RUN(t_s1_map_fb_both_granules);
	RUN(t_plan_rounding);
	RUN(t_plan_refusals);
	RUN(t_handover_band_and_guest);
	RUN(t_catch_area);
	RUN(t_catch_area_j293_guest_height);
	RUN(t_core_count_field);
	RUN(t_layout_no_overlap);
	RUN(t_catch_area_too_small);
	RUN(t_error_auto);
	TESTS_DONE();
}
