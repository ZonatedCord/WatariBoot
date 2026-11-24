/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - framebuffer output: checkpoint squares and a small text console (task T5b, PLAN S4/S5).
 *
 * The framebuffer is the one the loader (m1n1) describes in the FDT as /chosen/framebuffer@<base> with
 * compatible "simple-framebuffer" and the properties reg, width, height, stride (bytes) and format
 * [verified: DESIGN.md section 7 citing m1n1 src/kboot.c:180-240, 218-232]. On the j293: 2560 x 1600, base
 * 0x9e2570000, format "x2r10g10b10" [verified: re/m3a-ehw0-measurements.md, HW boot log]. The simple-framebuffer
 * binding also defines "x8r8g8b8" [verified: the Devicetree simple-framebuffer binding text; no code reused].
 *
 * Every call is a no-op while fb->fmt == WEL2_FB_NONE (QEMU has no framebuffer). All pixel stores are aligned,
 * volatile 32-bit stores (base and stride are required to be multiples of 4), so the drawing runs with the MMU
 * off (Device memory: unaligned or merged accesses would fault) and under the Normal non-cacheable stage-1 map
 * alike. Nothing here allocates or takes a lock; the caller serialises text output (puts_ does).
 *
 * Screen layout, top to bottom (T6h: readable from a phone photo of the panel; S = text scale = width / 400, 1..6,
 * so S = 6 and about 70 columns on the 2560-wide j293; cell = 6S x 9S pixels, the 5 x 7 font drawn at S x S):
 *   1. the checkpoint row, WEL2_FB_CPROW pixels high: squares of WEL2_FB_CP_SIZE pixels every WEL2_FB_CP_PITCH
 *      pixels, square n at x = WEL2_FB_MARGIN + n * pitch (0-15 the layer's steps, 16+ the guest's checks);
 *   2. the status band, 3 text lines on a dark blue background, never scrolled (line 1 also carries the core count from column
 *      WEL2_FB_CORES_COL on once a guest CPU_ON happened, "CPU_ON OK <n> REF <m> UP <cores>"; wel2_fb_layout lists all regions):
 *        "WATARI EL2  RUNG L<n> STEP <s>", "CHECKPOINT <n> <STATE>", "GUEST PASS <p> FAIL <f> SKIP <k>";
 *   3. the last-error area, 2 text lines: "LAST ERROR: <text>" in red, or "LAST ERROR: NONE" in grey; never scrolled;
 *   4. a 4 pixel grey rule, then the scrolling text area (white on black; when it fills it is cleared and restarts at
 *      the top; the legend of the squares is printed at the top of it, again after each clear when the area is
 *      big enough).
 * The first call of any drawing function wipes the whole screen to black and draws all of the above (lazily, so a
 * panel with no calls is left alone). Everything is drawn with aligned volatile 32-bit stores, clipped to the screen.
 */
#ifndef WEL2_FB_H
#define WEL2_FB_H

#include <stdbool.h>
#include <stdint.h>

enum wel2_fb_fmt {
	WEL2_FB_NONE = 0,
	WEL2_FB_X8R8G8B8,        /* 32 bit: X[31:24] R[23:16] G[15:8] B[7:0] */
	WEL2_FB_X2R10G10B10,     /* 32 bit: X[31:30] R[29:20] G[19:10] B[9:0] (depth 30) */
};

#define WEL2_FB_MARGIN    8u
#define WEL2_FB_CP_SIZE   24u
#define WEL2_FB_CP_PITCH  28u
#define WEL2_FB_CPROW     32u      /* height of the checkpoint row; the status band starts at this y */
#define WEL2_FB_SCALE_MAX 6u
#define WEL2_FB_ERR_MAX   128u     /* bytes kept of the last-error text (including the NUL) */
#define WEL2_FB_LABEL_MAX 32u
/* Catch area (wel2.catch=1, wel2_fb_catch_enable): WEL2_FB_CATCH_ROWS text rows, drawn at half the text scale (at least 1), between
 * the last-error area and the rule: "FIRST <line>", "LAST <line>" (the newest distinct catch) and the guest exception. */
#define WEL2_FB_CATCH_ROWS 4u    /* FIRST, LAST, the status row (wel2_fb_catch_status), the guest exception */
/* Photo-diagnostic rows (PSCI record, interrupt counters: INTERFACES 7.6), drawn below those at two thirds of the catch scale
 * (3 -> 2 on the j293: 36 pixel rows in all), so that the guest keeps at least 1080 rows with wel2.fb=band. */
#define WEL2_FB_DIAG_ROWS  2u
#define WEL2_FB_CATCH_LEN  96u
#define WEL2_FB_GUEST_BASE 16u     /* squares from here on are guest checks (WEL2_CHK_SQUARE_BASE) */
#define WEL2_FB_GUEST_N    32u     /* guest checks counted: squares 16..47 */

/* Largest geometry accepted (a sanity bound on what the FDT says). */
#define WEL2_FB_MAX_DIM     16384u
#define WEL2_FB_MAX_STRIDE  65536u

/* Checkpoint colours, 0xRRGGBB. */
#define WEL2_RGB_GREEN   0x00c800u    /* reached / passed */
#define WEL2_RGB_RED     0xe00000u    /* fatal error / failed */
#define WEL2_RGB_AMBER   0xe0a000u    /* running */
#define WEL2_RGB_GREY    0x808080u    /* skipped */
#define WEL2_RGB_BLACK   0x000000u
#define WEL2_RGB_WHITE   0xffffffu

struct wel2_fb {
	uint64_t base;            /* physical address = address used by the layer (identity map) */
	uint32_t width, height;   /* pixels */
	uint32_t stride;          /* bytes per line */
	uint32_t fmt;             /* enum wel2_fb_fmt */
	/* text console state */
	uint32_t scale, cols, rows, cx, cy;
	uint32_t cleared;         /* screen wiped and band drawn yet (done lazily by the first drawing call) */
	int32_t cp;               /* last checkpoint painted, -1 = none */
	/* layout (pixels), set by setup */
	uint32_t band_y, err_y, text_y;
	/* status band; the all-zero value of every field means "nothing yet" (stage1 re-zeroes the struct) */
	uint32_t cp_state;        /* enum wel2_fb_cpstate of the last checkpoint */
	uint32_t rung1, step1;    /* rung / step + 1, 0 = not set */
	uint32_t pass_m, fail_m, skip_m;   /* guest checks (square - 16) by outcome */
	uint32_t err_kind;        /* 0 none, 1 automatic text (may be replaced by the next automatic one), 2 explicit */
	/* E9 hand-over (wel2.fb=band|guest): 0 = the layer owns the whole panel (today's behaviour), see wel2_fb_handover */
	uint32_t hand;            /* enum wel2_fb_hand */
	uint32_t band_rows;       /* band hand-over: rows [0, band_rows) stay the layer's; every store is clipped to them */
	uint32_t tcol, tfresh;    /* band hand-over: ticker column, and "the next character starts a new line" */
	char label[WEL2_FB_LABEL_MAX];
	char err[WEL2_FB_ERR_MAX];
	/* catch area (wel2_fb_catch_*): off unless enabled; the text is kept even when the area is off or muted */
	uint32_t catch_on, catch_y;            /* the area is drawn / its top pixel row */
	uint32_t catch_tried;                  /* wel2_fb_catch_enable already decided (yes or no): later calls change nothing */
	uint32_t gexc_set;
	char catch_first[WEL2_FB_CATCH_LEN];
	char catch_last[WEL2_FB_CATCH_LEN];
	char catch_status[WEL2_FB_CATCH_LEN];  /* the fixed status row (empty until the first wel2_fb_catch_status) */
	char gexc[WEL2_FB_CATCH_LEN];
	/* core count (wel2_fb_cpu_on): guest PSCI CPU_ON results, shown on the first band line; all-zero = no call yet (nothing drawn) */
	uint32_t cpu_calls;                    /* CPU_ON calls seen */
	uint32_t cpu_ok_m;                     /* bit n: core n accepted */
	uint32_t cpu_ref;                      /* calls refused (any reason, an unknown core included) */
	char diag_psci[WEL2_FB_CATCH_LEN];     /* photo diagnostics (INTERFACES 7.6): the PSCI record row */
	char diag_intr[WEL2_FB_CATCH_LEN];     /* ... and the interrupt activity row */
};

/* ---- E9: framebuffer hand-over (DESIGN watari-edk2-m1 8.2, 8.3; ADR draft-edk2-m1-platform decision 6) ------------------
 * wel2.fb=layer (default): the layer draws everything, the guest gets no panel pixel (nothing below changes).
 * wel2.fb=band : at the eret the layer keeps rows [0, B) (checkpoints, status band, last-error area, a rule and ONE ticker
 *                line with the latest console text) and the guest gets rows [B, height) as a framebuffer of height - B rows.
 *                B is at least the height of that status area (text_y + one text line: about 360 rows on the j293, scale 6,
 *                not the 48 of DESIGN 8.1, which predates the T6h layout) and is rounded UP so that B x stride is a whole
 *                number of stage-2 pages (4 KB and 16 KB alike): the guest part then starts on a page boundary, which is what
 *                lets stage 2 hold the band unmapped and the guest part mapped.
 * wel2.fb=guest: at the eret the guest gets the whole panel; the layer draws nothing more (state is still kept).
 * fatal() takes the panel back (wel2_fb_take_back, called by wel2_fb_checkpoint_fail): the layer's EL2 view was never
 * unmapped, so it can always print its dump over whatever is there. */
enum wel2_fb_mode { WEL2_FBM_LAYER = 0, WEL2_FBM_BAND, WEL2_FBM_GUEST };
enum wel2_fb_hand { WEL2_FBH_NONE = 0, WEL2_FBH_BAND, WEL2_FBH_GUEST };

struct wel2_fb_plan {
	uint32_t mode;            /* enum wel2_fb_mode */
	uint32_t band_rows;       /* rows the layer keeps (0 for layer and guest) */
	uint32_t guest_rows;      /* rows of the guest's framebuffer (0 for layer) */
	uint64_t band_bytes;      /* band_rows * stride, a multiple of the stage-2 page */
	uint64_t guest_base;      /* guest physical address of its first pixel: fb base + band_bytes */
	uint64_t guest_bytes;     /* guest_rows * stride */
};

/* Rows of the layer's status area plus one ticker line: the smallest band the layout can use. 0 when the layout does not
 * fit the screen (no text columns, or fewer rows than the status area). */
uint32_t wel2_fb_band_min_rows(const struct wel2_fb *fb);
/* Pure arithmetic. Works out what the guest gets for `mode` with the stage-2 granule 1 << gshift:
 *  layer: out = { mode } and 0;
 *  guest: the whole buffer; the base and the size (height x stride) must be multiples of the page, else -1;
 *  band : the smallest B >= wel2_fb_band_min_rows with B x stride a multiple of the page and B < height (so that at least
 *         one row is left for the guest), else -1; the base must be page aligned.
 * -1 also for a buffer that is absent (fmt NONE) in band/guest mode. *out is zeroed first. */
int wel2_fb_plan(const struct wel2_fb *fb, unsigned mode, unsigned gshift, struct wel2_fb_plan *out);
/* The switch at the eret. band: wipes the ticker line and the rest of the band to the status colour, then every store is
 * clipped to rows [0, band_rows) and the text goes to the one-line ticker; guest: nothing is drawn any more (the state
 * of checkpoints, counters and error text is still tracked). layer / no framebuffer: no-op. */
void wel2_fb_handover(struct wel2_fb *fb, unsigned mode, uint32_t band_rows);
/* Back to the layer owning the whole panel and repaint of the band and the error area (fatal()). No-op without hand-over. */
void wel2_fb_take_back(struct wel2_fb *fb);

enum wel2_fb_cpstate { WEL2_CPS_NONE = 0, WEL2_CPS_RUNNING, WEL2_CPS_OK, WEL2_CPS_FAIL, WEL2_CPS_SKIP };

/* Fill fb from the values the FDT gave. Returns 0 and sets everything, or -1 and leaves fb all-zero (fmt NONE)
 * when the geometry is unusable: zero or oversized dimensions, stride < 4 * width or not a multiple of 4,
 * base not 4-aligned, base + size wrapping, or an unknown format. `format` is the property string as it
 * appears in the FDT ("x8r8g8b8", "x2r10g10b10"), `flen` its length including the NUL. */
int wel2_fb_setup(struct wel2_fb *fb, uint64_t base, uint32_t width, uint32_t height, uint32_t stride,
		  const char *format, uint32_t flen);

/* Bytes of the framebuffer (height * stride), 0 when absent. */
uint64_t wel2_fb_bytes(const struct wel2_fb *fb);

/* Pixel value for 8-bit-per-channel 0xRRGGBB in the framebuffer's format. */
uint32_t wel2_fb_pixel(const struct wel2_fb *fb, uint32_t rgb);

/* Paint checkpoint square `index` in `rgb`. Out of range (the square would leave the screen): no-op. Records
 * `index` as the current checkpoint and updates the status band: the colour gives the state (WEL2_RGB_AMBER running,
 * GREEN ok, RED fail, GREY skip; anything else counts as running), and for squares 16..47 the guest counters
 * (each square counts once, in its latest state; running is not counted). A red square also sets the automatic
 * error text "CHECKPOINT <n> FAILED" unless an explicit one is set. Aligned 32-bit stores only; safe with the MMU
 * off. */
void wel2_fb_checkpoint(struct wel2_fb *fb, unsigned index, uint32_t rgb);
/* Repaint the current checkpoint red (square 0 when none was painted yet) and show "FATAL AT CHECKPOINT <n>" in the
 * error area unless an explicit text was set with wel2_fb_set_error. */
void wel2_fb_checkpoint_fail(struct wel2_fb *fb);   /* also takes the panel back after a hand-over (E9) */

/* Status band (T6h). `rung` is the hardware ladder rung 0..5 (L0..L5), `step` the wel2.step value / boot step;
 * shown as "RUNG L<rung> STEP <step>". Boot code should call it once the values are known. */
void wel2_fb_set_rung(struct wel2_fb *fb, unsigned rung, unsigned step);
/* Extra words after the checkpoint line ("CHECKPOINT 3 OK <label>"), kept until replaced; NULL or "" clears it.
 * Upper case, at most WEL2_FB_LABEL_MAX - 1 characters are kept. Not touched by later checkpoints. */
void wel2_fb_checkpoint_text(struct wel2_fb *fb, const char *label);
/* The last-error area: `msg` (NULL or "" clears it) in red, up to 2 lines; explicit text is never replaced by an
 * automatic one. Call it from fatal()/fatal_msg() with the message. */
void wel2_fb_set_error(struct wel2_fb *fb, const char *msg);
/* Like set_error, but automatic: it never replaces an explicit text, and the next set_error (a fatal reason) replaces it. */
void wel2_fb_set_error_auto(struct wel2_fb *fb, const char *msg);
/* Catch area (wel2.catch=1). enable inserts WEL2_FB_CATCH_ROWS text rows (half the scale of the rest: 3 on the j293, 81 pixel rows)
 * between the last-error area and the rule, so the scrolling text area starts lower and never overwrites them; if the
 * screen is too small for them, or a hand-over already happened, nothing changes and the area stays off; the first call decides
 * for good (a later call, e.g. from main.c after stage1.c declined, changes nothing). Call it before the
 * hand-over (band_min_rows then includes the area). It repaints the whole panel once (the log so far is lost). note() keeps
 * `line` as the first catch (once) and as the last one; guest_exc() shows one row. Upper case is drawn, long lines are cut at the width. All no-ops without framebuffer. */
void wel2_fb_catch_enable(struct wel2_fb *fb);
void wel2_fb_catch_note(struct wel2_fb *fb, const char *line);
void wel2_fb_catch_guest_exc(struct wel2_fb *fb, const char *line);
/* The fixed status row (third row of the area: MDCR / HACR / catch count): replaces its text and repaints the area. Rate limiting is the caller's job. */
void wel2_fb_catch_status(struct wel2_fb *fb, const char *line);
/* Core count: one guest PSCI CPU_ON call finished (`cpu` = the layer's core index, any value when it is not a known core;
 * `accepted` = it returned success). Shown on the first band line, right of "WATARI EL2  RUNG .. STEP ..", from column
 * WEL2_FB_CORES_COL on: "CPU_ON OK <distinct cores accepted> REF <refused calls> UP <indexes of the cores up, 0 = boot core>".
 * It has its own place (not the ticker, which the next console line overwrites, nor the catch rows). Repaints the band. */
#define WEL2_FB_CORES_COL 32u    /* first text column of the field; the rung / step text must end before it, else the field is not drawn */
void wel2_fb_cpu_on(struct wel2_fb *fb, unsigned cpu, int accepted);
/* The screen layout as a table of rectangles [x0, x1) x [y0, y1) (pixels) that must never overlap: checkpoint squares, the three
 * band lines (the first one split in the rung / step text and the core-count field), the error area, the catch rows when the
 * area is on, the rule and the ticker / scrolling text start. Returns the number of entries written (at most `max`). */
struct wel2_fb_region {
	const char *name;
	uint32_t x0, x1, y0, y1;
};
unsigned wel2_fb_layout(const struct wel2_fb *fb, struct wel2_fb_region *r, unsigned max);
/* The two photo-diagnostic rows (fifth and sixth of the area: PSCI record, interrupt counters). set_diag only keeps the texts
 * (upper case, cut at WEL2_FB_CATCH_LEN - 1); the next repaint of the area (any catch_* call, or catch_redraw) shows them. */
void wel2_fb_catch_set_diag(struct wel2_fb *fb, const char *psci, const char *intr);
void wel2_fb_catch_redraw(struct wel2_fb *fb);
/* Guest counters shown in the band. */
unsigned wel2_fb_guest_pass(const struct wel2_fb *fb);
unsigned wel2_fb_guest_fail(const struct wel2_fb *fb);
unsigned wel2_fb_guest_skip(const struct wel2_fb *fb);

/* Text: '\n' starts a new line, '\r' is ignored, a line wraps at the right edge, and when the last line is full
 * the scrolling text area is cleared and output restarts at its top. Lower case is drawn as upper case; a character the
 * font does not have is drawn as a blank cell. */
void wel2_fb_putc(struct wel2_fb *fb, char c);     /* after a band hand-over: the ticker (the latest line, cut at the width) */
/* T17: make sure `lines` text rows are free below the cursor: when fewer are left (and the area can hold them at all,
 * lines + 2 legend rows <= rows), the scrolling area is cleared and the legend reprinted first, so the next `lines`
 * lines are never cut by a scroll. Call it at the start of a line (cx == 0). */
void wel2_fb_reserve(struct wel2_fb *fb, unsigned lines);
void wel2_fb_puts(struct wel2_fb *fb, const char *s);

#endif
