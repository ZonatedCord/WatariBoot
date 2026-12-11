/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host test of the on-screen result block (F-46). A fake GOP framebuffer stands in for the screen: the block is blitted into its
 * dedicated bottom rows as OnReadyToBoot does, then unrelated output (a one-row "ticker" at the top, a scrolling "console" over the
 * whole screen including the block's rows) happens during the hold, and the next repaint must leave the verdict row as the last
 * content of its rows. Checks: the verdict line is in the block, rows are exactly where WupBlockHeight says, repaint restores
 * damaged rows, the footer countdown touches only the footer row, the scale picker and the no-fit case. */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "WatariUsbProbeBlock.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define W 800u
#define H 600u
#define LS 80u

static uint32_t FB[W * H];                          /* the fake screen */

/* EfiBltBufferToVideo of a packed Width x BlockH buffer at (0, Y). */
static void blt(const uint32_t *buf, unsigned y, unsigned bh)
{
	memcpy(&FB[y * W], buf, (size_t)W * bh * sizeof(uint32_t));
}

static void scribble(unsigned y0, unsigned rows, uint32_t v)
{
	for (unsigned i = 0; i < W * rows; i++)
		FB[y0 * W + i] = v;
}

static unsigned fill_result(char L[16][LS])
{
	WUP_RESULT r;

	memset(&r, 0, sizeof r);
	memset(L, 0, 16 * LS);
	r.Ctl = 2; r.Powered = 7;
	r.Dwc3.Present = 1; r.Dwc3.Core = "dwc3";
	r.Combined = WupVerdictCanSetBypass;
	return WupFormat(&r, &L[0][0], LS, 16);
}

/* Row index (within the block) of the first line containing Needle, or -1. */
static int find_line(char L[16][LS], unsigned n, const char *Needle)
{
	for (unsigned i = 0; i < n; i++)
		if (strstr(L[i], Needle))
			return (int)i;
	return -1;
}

int main(void)
{
	static char L[16][LS];
	unsigned n = fill_result(L), scale, bh, top;
	uint32_t *blk, *ref;
	int vl;

	vl = find_line(L, n, "dart verdict can-set-bypass");
	CHECK(vl >= 0);

	scale = WupBlockScale(W, H, n, LS - 1, 3);
	CHECK(scale >= 1);
	bh = WupBlockHeight(n, scale);
	CHECK(bh == (n + 2) * 9 * scale);
	CHECK(bh <= H);
	top = H - bh;

	blk = malloc((size_t)W * bh * 4);
	ref = malloc((size_t)W * bh * 4);

	/* hold start: paint the block with the first footer */
	WupBlockRender(blk, W, scale, "TITLE", &L[0][0], LS, n, "USB: PROBE DONE, HOLDING 20 S");
	scribble(0, H, 0x00123456u);                    /* whatever the screen had */
	blt(blk, top, bh);
	CHECK(memcmp(&FB[top * W], blk, (size_t)W * bh * 4) == 0);

	/* the verdict row has lit pixels, the rows around the text are background (the block really draws text) */
	{
		unsigned row0 = top + (unsigned)(1 + vl) * 9 * scale, lit = 0;

		for (unsigned i = 0; i < 9 * scale * W; i++)
			lit += (FB[row0 * W + i] == WUP_BLOCK_FG);
		CHECK(lit > 100);
		/* what is lit is exactly what a render of only that line would light: compare with a one-line block */
		{
			char one[1][LS];
			uint32_t *o = malloc((size_t)W * WupBlockHeight(1, scale) * 4);

			memset(one, 0, sizeof one);
			strcpy(one[0], L[vl]);
			WupBlockRender(o, W, scale, "", &one[0][0], LS, 1, "");
			CHECK(memcmp(&FB[row0 * W], &o[(9 * scale) * W], (size_t)9 * scale * W * 4) == 0);
			free(o);
		}
	}

	/* the F-46 scenario: unrelated output during the hold. A ticker row at the top, DEBUG chatter lines in the middle, and a
	 * console scroll that damages the block's own rows. The USB rows must be restored by the next repaint and be the last content. */
	scribble(0, 9 * scale, 0x00AA0000u);
	scribble(100, 40, 0x0000BB00u);
	scribble(top + 3, 2 * 9 * scale, 0x000000CCu);  /* damage inside the block (console scrolled over it) */
	CHECK(memcmp(&FB[top * W], blk, (size_t)W * bh * 4) != 0);
	blt(blk, top, bh);                              /* the repaint of the next tick */
	CHECK(memcmp(&FB[top * W], blk, (size_t)W * bh * 4) == 0);
	/* the unrelated output elsewhere is untouched by the repaint (the block never paints outside its rows) */
	CHECK(FB[0] == 0x00AA0000u);
	CHECK(FB[100 * W] == 0x0000BB00u);
	CHECK(FB[(top - 1) * W + 5] == 0x00123456u);

	/* countdown: only the footer row changes between two footers */
	WupBlockRender(ref, W, scale, "TITLE", &L[0][0], LS, n, "USB: PROBE DONE, HOLDING 19 S");
	{
		unsigned foot = (1 + n) * 9 * scale;

		CHECK(memcmp(blk, ref, (size_t)foot * W * 4) == 0);          /* title and every result line identical */
		CHECK(memcmp(&blk[foot * W], &ref[foot * W], (size_t)9 * scale * W * 4) != 0);
	}

	/* the last repaint of the hold keeps the verdict and the "HOLDING 0 S" footer */
	WupBlockRender(blk, W, scale, "TITLE", &L[0][0], LS, n, "USB: PROBE DONE, HOLDING 0 S");
	blt(blk, top, bh);
	CHECK(memcmp(&FB[top * W], blk, (size_t)W * bh * 4) == 0);

	/* scale picking and the no-fit case */
	CHECK(WupBlockScale(2560, 1240, n, 79, 3) == 3);
	CHECK(WupBlockScale(480, 600, n, 79, 3) == 1);       /* 79 * 6 = 474 + margin 4 = 478 fits at scale 1 only */
	CHECK(WupBlockScale(400, 600, n, 79, 3) == 0);       /* too narrow even at scale 1 */
	CHECK(WupBlockScale(800, 40, n, 79, 3) == 0);       /* too short */

	free(blk);
	free(ref);
	printf("test_block.c: %d checks, %d failed\n", t_checks, t_fail);
	return t_fail ? 1 : 0;
}
