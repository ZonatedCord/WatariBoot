/* SPDX-License-Identifier: MIT */
/* Host tests: photo diagnostics (include/wel2_diag.h): the PSCI record, the interrupt row, and the two panel rows of the fb. */
#include <string.h>
#include "test.h"
#include "wel2_diag.h"
#include "wel2_fb.h"

#define FID_VERSION  0x84000000u
#define FID_SUSPEND  0xC4000001u
#define FID_CPU_ON   0xC4000003u
#define FID_FEATURES 0x8400000Au

static struct wel2_psci_rec R;

static bool call(uint32_t cpu, uint32_t fid, uint64_t x1, uint64_t x2, int64_t ret)
{
	wel2_psci_enter(&R, cpu, fid, x1, x2);
	return wel2_psci_leave(&R, ret);
}

static void t_empty(void)
{
	char b[WEL2_DIAG_LINE_MAX];

	memset(&R, 0, sizeof(R));
	wel2_psci_format_row(b, sizeof(b), &R);
	CHECK(!strcmp(b, "PSCI N=0 REF=0 FNS=0 BAD=- LAST=-"));
}

static void t_success_counted(void)
{
	char b[WEL2_DIAG_LINE_MAX];

	memset(&R, 0, sizeof(R));
	CHECK(!call(0, FID_VERSION, 0, 0, 0x10001));
	CHECK(!call(0, FID_CPU_ON, 0x100, 0x80000000ull, 0));
	CHECK_EQ(R.calls, 2);
	CHECK_EQ(R.ok, 2);
	CHECK_EQ(R.refused, 0);
	CHECK(!R.bad_valid);
	wel2_psci_format_row(b, sizeof(b), &R);
	CHECK(!strcmp(b, "PSCI N=2 REF=0 FNS=0 BAD=- LAST=C4000003/100=0@0"));
}

static void t_refused_kept_and_logged(void)
{
	char b[WEL2_DIAG_LINE_MAX + 32];

	memset(&R, 0, sizeof(R));
	CHECK(call(1, FID_CPU_ON, 0x10101, 0x80001000ull, -2));      /* INVALID_PARAMETERS: the first refused call is logged */
	CHECK_EQ(R.refused, 1);
	CHECK(R.bad_valid);
	CHECK_EQ(R.bad.fid, FID_CPU_ON);
	CHECK_EQ(R.bad.x1, 0x10101);
	CHECK_EQ(R.bad.x2, 0x80001000ull);
	CHECK_EQ(R.bad.ret, -2);
	CHECK_EQ(R.bad.cpu, 1);
	wel2_psci_format_refused(b, sizeof(b), &R.bad);
	CHECK(!strcmp(b, "Watari EL2: PSCI refused fid=C4000003 x1=10101 x2=80001000 ret=-2 cpu=1"));
	/* a later success moves LAST but keeps BAD */
	CHECK(!call(0, FID_VERSION, 0, 0, 0x10001));
	wel2_psci_format_row(b, sizeof(b), &R);
	CHECK(!strcmp(b, "PSCI N=2 REF=1 FNS=0 BAD=C4000003/10101=-2@1 LAST=84000000/0=65537@0"));
}

static void t_features_probe_apart(void)
{
	memset(&R, 0, sizeof(R));
	CHECK(!call(0, FID_FEATURES, 0xC4000001u, 0, -1));          /* probe for CPU_SUSPEND: NOT_SUPPORTED, not a refusal */
	CHECK(!call(0, FID_FEATURES, 0x84000013u, 0, -1));
	CHECK_EQ(R.feat_ns, 2);
	CHECK_EQ(R.feat_last, 0x84000013u);
	CHECK_EQ(R.refused, 0);
	CHECK(!R.bad_valid);
	CHECK(call(0, FID_CPU_ON, 0x103, 0x80000000ull, -9));        /* a refused CPU_ON is still seen after the probes */
	CHECK_EQ(R.refused, 1);
	CHECK_EQ(R.feat_ns, 2);
	/* FEATURES answering anything else negative is a refusal */
	CHECK(call(0, FID_FEATURES, 0, 0, -2));
	CHECK_EQ(R.refused, 2);
}

static void t_unknown_and_suspend(void)
{
	memset(&R, 0, sizeof(R));
	CHECK(call(2, FID_SUSPEND, 1, 0x80000000ull, -1));          /* CPU_SUSPEND: NOT_SUPPORTED is a refusal (it is not a FEATURES probe) */
	CHECK(call(2, 0xC3000009u, 0, 0, -1));                      /* an unknown function id */
	CHECK_EQ(R.refused, 2);
	CHECK_EQ(R.bad.fid, 0xC3000009u);
}

static void t_log_budget(void)
{
	int logs = 0;

	memset(&R, 0, sizeof(R));
	for (unsigned i = 0; i < 40; i++)
		logs += call(0, FID_CPU_ON, i, 0, -4);
	CHECK_EQ(logs, WEL2_DIAG_REFUSED_LOG);
	CHECK_EQ(R.refused, 40);
	CHECK_EQ(R.bad.x1, 39);                                     /* the record keeps going after the log stops */
}

static void t_not_returned(void)
{
	char b[WEL2_DIAG_LINE_MAX];

	memset(&R, 0, sizeof(R));
	call(0, FID_VERSION, 0, 0, 0x10001);
	wel2_psci_enter(&R, 3, 0x84000009u, 0, 0);                  /* SYSTEM_RESET: never leaves */
	CHECK_EQ(R.calls, 2);
	wel2_psci_format_row(b, sizeof(b), &R);
	CHECK(!strcmp(b, "PSCI N=2 REF=0 FNS=0 BAD=- LAST=84000009/0=?@3"));
}

static void t_row_fits_and_cut(void)
{
	char b[WEL2_DIAG_LINE_MAX];
	unsigned n;

	memset(&R, 0, sizeof(R));
	R.calls = 4000000000u;
	R.refused = 4000000000u;
	R.feat_ns = 4000000000u;
	R.bad_valid = 1;
	R.bad = (struct wel2_psci_call){ 0xC4000003u, ~0ull, 0, -9, 7, 1 };
	R.last = R.bad;
	n = wel2_psci_format_row(b, sizeof(b), &R);
	CHECK(n < sizeof(b));
	CHECK_EQ(strlen(b), n);
	CHECK(!strncmp(b, "PSCI N=4000000000 REF=4000000000 FNS=4000000000 BAD=C4000003/FFFFFFFFFFFFFFFF=-9@7 ", 80));
	CHECK_EQ(wel2_psci_format_row(b, 0, &R), 0);
	CHECK_EQ(wel2_psci_format_row(b, 8, &R), 7);                /* cut, still NUL terminated */
	CHECK(!strcmp(b, "PSCI N="));
}

static void t_int64_min(void)
{
	char b[WEL2_DIAG_LINE_MAX + 32];
	struct wel2_psci_call c = { 0x84000003u, 0, 0, INT64_MIN, 0, 1 };

	wel2_psci_format_refused(b, sizeof(b), &c);
	CHECK(strstr(b, "ret=-9223372036854775808 cpu=0") != NULL);
}

static void t_intr_row(void)
{
	char b[WEL2_DIAG_LINE_MAX];
	struct wel2_intr_sum s = { 0 };

	wel2_intr_format_row(b, sizeof(b), &s);
	CHECK(!strcmp(b, "IRQ DV=0 TV=0 TP=0 SGI=0 INJ=0 EV=0 UF=0 MT=0 SP=0 UX=0"));
	s = (struct wel2_intr_sum){ 1234, 5, 678, 9012, 3, 2, 11, 4, 1, 77 };
	wel2_intr_format_row(b, sizeof(b), &s);
	CHECK(!strcmp(b, "IRQ DV=77 TV=1234 TP=5 SGI=678 INJ=9012 EV=3 UF=2 MT=11 SP=4 UX=1"));
	s = (struct wel2_intr_sum){ 9999999999ull, 9999999999ull, 9999999999ull, 9999999999ull, 9999999999ull, 9999999999ull,
	                            9999999999ull, 9999999999ull, 9999999999ull, 9999999999ull };
	CHECK(wel2_intr_format_row(b, sizeof(b), &s) < sizeof(b));
	CHECK_EQ(strlen(b), strlen("IRQ DV=9999999999 TV=9999999999 TP=9999999999 SGI=9999999999 INJ=9999999999 EV=9999999999 UF=9999999999 MT=9999999999 SP=9999999999 UX=9999999999") > 95 ? 95 : 0);
}

/* The panel: the two rows are part of the catch area, drawn by the same repaint, and cost WEL2_FB_CATCH_ROWS rows. */
static uint32_t pix[2560 * 1600];

static void t_fb_rows(void)
{
	struct wel2_fb fb;

	memset(&fb, 0, sizeof(fb));
	CHECK_EQ(wel2_fb_setup(&fb, (uint64_t)(uintptr_t)pix, 2560, 1600, 2560 * 4, "x2r10g10b10", 12), 0);
	CHECK_EQ(WEL2_FB_DIAG_ROWS, 2);
	wel2_fb_catch_enable(&fb);
	CHECK(fb.catch_on);
	wel2_fb_catch_set_diag(&fb, "psci n=1", "irq tv=2");
	CHECK(!strcmp(fb.diag_psci, "PSCI N=1"));                    /* upper case, kept */
	CHECK(!strcmp(fb.diag_intr, "IRQ TV=2"));
	wel2_fb_catch_redraw(&fb);                                  /* draws without crashing; rows are inside the area */
	CHECK_EQ(fb.text_y - fb.catch_y - 4u, WEL2_FB_CATCH_ROWS * 27u + WEL2_FB_DIAG_ROWS * 18u);   /* 4 rows at scale 3, 2 at scale 2 */
	wel2_fb_catch_set_diag(&fb, 0, 0);
	CHECK(!fb.diag_psci[0] && !fb.diag_intr[0]);
}

static void t_fb_no_area(void)
{
	struct wel2_fb fb;

	memset(&fb, 0, sizeof(fb));                                 /* no framebuffer (QEMU): everything is a no-op */
	wel2_fb_catch_set_diag(&fb, "a", "b");
	wel2_fb_catch_redraw(&fb);
	CHECK(!fb.diag_psci[0]);
}

int main(void)
{
	RUN(t_empty);
	RUN(t_success_counted);
	RUN(t_refused_kept_and_logged);
	RUN(t_features_probe_apart);
	RUN(t_unknown_and_suspend);
	RUN(t_log_budget);
	RUN(t_not_returned);
	RUN(t_row_fits_and_cut);
	RUN(t_int64_min);
	RUN(t_intr_row);
	RUN(t_fb_rows);
	RUN(t_fb_no_area);
	TESTS_DONE();
}
