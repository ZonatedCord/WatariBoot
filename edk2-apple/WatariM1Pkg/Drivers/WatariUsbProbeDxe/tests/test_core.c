/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: WatariUsbProbeCore (watari-usb G1b). A fake register file; every read is logged; there is no write accessor to test
 * because the core has none (its only function pointer type reads 32 bits). Checks: the verdict table, the exact set of offsets read,
 * the line format (at most 79 characters, the vocabulary of DESIGN-IN-THE-SMALL 1), the unpowered case, the DWC3 core id. */
#include <stdio.h>
#include <string.h>
#include "WatariUsbProbeCore.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

struct reg { uint64_t a; uint32_t v; };
static struct reg FILE_[64];
static unsigned NREG;
static uint64_t READS[128];
static unsigned NREAD;

static void setreg(uint64_t a, uint32_t v)
{
	for (unsigned i = 0; i < NREG; i++)
		if (FILE_[i].a == a) { FILE_[i].v = v; return; }
	FILE_[NREG].a = a; FILE_[NREG].v = v; NREG++;
}

static uint32_t rd(void *ctx, uint64_t a)
{
	(void)ctx;
	READS[NREAD++] = a;
	for (unsigned i = 0; i < NREG; i++)
		if (FILE_[i].a == a) return FILE_[i].v;
	return 0xdeadbeef;                                   /* a register the test did not set: shows up in the verdicts */
}

#define D0 0x382f00000ULL
#define D1 0x382f80000ULL
#define DW 0x382280000ULL

static void fresh(void) { NREG = 0; NREAD = 0; }

static void dart(uint64_t base, uint32_t p2, uint32_t cfg, uint32_t err, uint32_t se, uint32_t tcr0, uint32_t tcr1)
{
	setreg(base + WUP_DART_PARAMS1, 0x03000f00);
	setreg(base + WUP_DART_PARAMS2, p2);
	setreg(base + WUP_DART_ERROR, err);
	setreg(base + WUP_DART_ERROR_ADDR_LO, 0x11);
	setreg(base + WUP_DART_ERROR_ADDR_HI, 0x8);
	setreg(base + WUP_DART_CONFIG, cfg);
	setreg(base + WUP_DART_STREAMS_ENABLE, se);
	setreg(base + WUP_DART_TCR(0), tcr0);
	setreg(base + WUP_DART_TCR(1), tcr1);
}

/* the same cases tools/m3a/test_ehw3.py checks for dart_verdict: inst() = params2 1, config 0, streams_enable 3, error 0, tcr 0x80/0x80 */
static WUP_DART inst(uint32_t p2, uint32_t cfg, uint32_t se, uint32_t err, uint32_t t0, uint32_t t1)
{
	WUP_DART d;

	memset(&d, 0, sizeof d);
	d.Present = 1; d.Params2 = p2; d.Config = cfg; d.StreamsEnable = se; d.Error = err; d.Tcr[0] = t0; d.Tcr[1] = t1;
	return d;
}
#define I0()            inst(1, 0, 3, 0, 0x80, 0x80)
#define IBYP()          inst(1, 0, 3, 0, 0x1100, 0x1100)

static WUP_VERDICT dec(WUP_DART a, WUP_DART b)
{
	WUP_DART d[2] = { a, b };

	return WupDecide(d);
}

static void t_decide_table(void)
{
	WUP_DART x;

	CHECK(dec(IBYP(), IBYP()) == WupVerdictAlreadyBypass);
	CHECK(dec(I0(), I0()) == WupVerdictCanSetBypass);
	CHECK(dec(inst(1, 0x8000, 3, 0, 0x80, 0x80), I0()) == WupVerdictLockedTranslating);                 /* lock on one instance */
	CHECK(dec(I0(), inst(1, 0, 3, 0x80000000u, 0x80, 0x80)) == WupVerdictErrorPending);
	CHECK(dec(I0(), inst(0, 0, 3, 0, 0x80, 0x80)) == WupVerdictNoBypassSupport);
	CHECK(dec(inst(1, 0x8000, 3, 0, 0x1100, 0x1100), IBYP()) == WupVerdictAlreadyBypass);               /* locked but already bypass */
	CHECK(dec(inst(0, 0x8000, 3, 0x80000000u, 0x80, 0x80), I0()) == WupVerdictLockedTranslating);       /* locked before error before no-bypass */
	CHECK(dec(inst(0, 0, 3, 0x80000000u, 0x80, 0x80), I0()) == WupVerdictErrorPending);                 /* error before no-bypass */
	CHECK(dec(inst(1, 0, 3, 0, 0x1100, 0x1180), IBYP()) != WupVerdictAlreadyBypass);                    /* translate bit 7 set: not bypass */
	CHECK(dec(inst(1, 0, 3, 0, 0x100, 0x100), IBYP()) != WupVerdictAlreadyBypass);                      /* BYPASS_DAPF missing */
	CHECK(dec(inst(1, 0, 3, 0, 0x1000, 0x1000), IBYP()) != WupVerdictAlreadyBypass);                    /* BYPASS_DART missing */
	CHECK(dec(inst(1, 0, 1, 0, 0x1100, 0x80), inst(1, 0, 1, 0, 0x1100, 0x1100)) == WupVerdictAlreadyBypass);   /* a stream not enabled is ignored */
	CHECK(dec(inst(1, 0, 0, 0, 0x80, 0x80), inst(1, 0, 0, 0, 0x80, 0x80)) == WupVerdictNoEnabledStream);
	CHECK(dec(inst(1, 0, 4, 0, 0x80, 0x80), inst(1, 0, 4, 0, 0x80, 0x80)) == WupVerdictNoEnabledStream);       /* streams above 1 do not count */
	CHECK(dec(inst(1, 0, 6, 0, 0x80, 0x80), inst(1, 0, 3, 0, 0x80, 0x80)) == WupVerdictCanSetBypass);          /* instance 1 has streams 0/1: relevant */
	CHECK(dec(inst(1, 0x8000, 0, 0, 0x80, 0x80), I0()) == WupVerdictLockedTranslating);                 /* lock wins over no-enabled-stream (instance 0 has none) */
	CHECK(dec(inst(0, 0, 0, 0, 0x80, 0x80), inst(0, 0, 0, 0, 0x80, 0x80)) == WupVerdictNoBypassSupport);       /* no-bypass before no-enabled-stream */
	CHECK(dec(inst(3, 0x7fff, 3, 0x7fffffff, 0x80, 0x80), I0()) == WupVerdictCanSetBypass);                    /* other bits: not lock/error */
	x = I0(); x.Present = 0;
	CHECK(dec(x, I0()) == WupVerdictNotRead);                                                            /* an unread instance: no joint verdict */
	CHECK(!strcmp(WupVerdictName(WupVerdictNoEnabledStream), "no-enabled-stream"));
	CHECK(!strcmp(WupVerdictName(WupVerdictLockedTranslating), "locked-translating"));
	CHECK(!strcmp(WupVerdictName(WupVerdictNotRead), "not-read"));
}

static void print_lines(const char *title, char L[][80], unsigned n)
{
	printf("   -- %s --\n", title);
	for (unsigned i = 0; i < n; i++)
		printf("   %s\n", L[i]);
}

static void setup_result(WUP_RESULT *r, unsigned powered, int dwc3, int d0, int d1)
{
	memset(r, 0, sizeof *r);
	r->Powered = powered;
	r->Dwc3.Base = DW; r->Dwc3.Present = dwc3;
	r->Dart[0].Base = D0; r->Dart[0].Present = d0;
	r->Dart[1].Base = D1; r->Dart[1].Present = d1;
}

static void t_probe_locked(void)
{
	WUP_RESULT r;
	char L[16][80];
	unsigned n;
	static const uint64_t want[] = {
		D0 + 0x00, D0 + 0x04, D0 + 0x40, D0 + 0x50, D0 + 0x54, D0 + 0x60, D0 + 0xfc, D0 + 0x100, D0 + 0x104,
		D1 + 0x00, D1 + 0x04, D1 + 0x40, D1 + 0x50, D1 + 0x54, D1 + 0x60, D1 + 0xfc, D1 + 0x100, D1 + 0x104,
		DW + 0xc110, DW + 0xc120, DW + 0xc140,
	};

	fresh();
	dart(D0, 1, 0x8000, 0, 3, 0x80, 0x80);
	dart(D1, 1, 0x8000, 0, 3, 0x80, 0x80);
	setreg(DW + WUP_DWC3_GCTL, 0x00002004);       /* PRTCAPDIR = 2: device mode, as m1n1 leaves it [hypothesis] */
	setreg(DW + WUP_DWC3_GSNPSID, 0x55330000 | 0x330a);
	setreg(DW + WUP_DWC3_GHWPARAMS0, 0x40204048);
	setup_result(&r, 7, 1, 1, 1);
	WupProbe(&r, rd, 0);
	CHECK(r.Combined == WupVerdictLockedTranslating);
	CHECK(r.Dwc3.PrtCapDir == 2 && !strcmp(r.Dwc3.Core, "dwc3"));
	CHECK(r.Dart[1].Tcr[0] == 0x80 && r.Dart[1].Tcr[1] == 0x80);
	/* exactly these offsets were read, nothing else: no write accessor exists and no read outside the three windows */
	CHECK(NREAD == sizeof(want) / sizeof(want[0]));
	for (unsigned i = 0; i < NREAD && i < sizeof(want) / sizeof(want[0]); i++)
		CHECK(READS[i] == want[i]);
	n = WupFormat(&r, &L[0][0], 80, 16);
	print_lines("locked, translating, device mode", L, n);
	CHECK(n == 7);
	for (unsigned i = 0; i < n; i++)
		CHECK(strlen(L[i]) <= 79 && !strncmp(L[i], "USB: ", 5));
	CHECK(!strcmp(L[0], "USB: probe ctl=0 powered=7 read-only"));
	CHECK(!strcmp(L[1], "USB: dart0 cfg=00008000 tcr0=00000080 tcr1=00000080"));
	CHECK(!strcmp(L[2], "USB: dart0 regs p1=03000f00 p2=00000001 se=00000003 err=00000000"));
	CHECK(strstr(L[5], "USB: dart verdict locked-translating") != NULL);
	CHECK(!strcmp(L[6], "USB: dwc3 id=5533330a core=dwc3 gctl=00002004 mode=device hwp0=40204048"));
}

static void t_probe_variants(void)
{
	/* the verdicts of the bench model's initial states (HF-33), end to end through the registers */
	const struct { uint32_t p2, cfg, err, t; WUP_VERDICT v; } T[] = {
		{ 1, 0x0000, 0, 0x1100, WupVerdictAlreadyBypass },
		{ 1, 0x0000, 0, 0x0080, WupVerdictCanSetBypass },
		{ 1, 0x8000, 0, 0x0080, WupVerdictLockedTranslating },
		{ 1, 0x8000, 0, 0x1100, WupVerdictAlreadyBypass },
		{ 1, 0x0000, 0x80000b08u, 0x1100, WupVerdictAlreadyBypass },   /* already bypass wins over an error (ehw3 order) */
		{ 1, 0x0000, 0x80000b08u, 0x0080, WupVerdictErrorPending },
		{ 0, 0x0000, 0, 0x0080, WupVerdictNoBypassSupport },
	};

	for (unsigned i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
		WUP_RESULT r;

		fresh();
		dart(D0, T[i].p2, T[i].cfg, T[i].err, 3, T[i].t, T[i].t);
		dart(D1, T[i].p2, T[i].cfg, T[i].err, 3, T[i].t, T[i].t);
		setreg(DW + WUP_DWC3_GCTL, 0x1004); setreg(DW + WUP_DWC3_GSNPSID, 0x3331180a); setreg(DW + WUP_DWC3_GHWPARAMS0, 1);
		setup_result(&r, 7, 1, 1, 1);
		WupProbe(&r, rd, 0);
		if (r.Combined != T[i].v)
			printf("    row %u: got %s want %s\n", i, WupVerdictName(r.Combined), WupVerdictName(T[i].v));
		CHECK(r.Combined == T[i].v);
		CHECK(!strcmp(r.Dwc3.Core, "dwc31") && r.Dwc3.PrtCapDir == 1);
	}
}

static void t_probe_error_line(void)
{
	WUP_RESULT r;
	char L[16][80];
	unsigned n;

	fresh();
	dart(D0, 1, 0, 0, 3, 0x80, 0x80);
	dart(D1, 1, 0, 0x80000b08u, 3, 0x80, 0x80);
	setreg(DW + WUP_DWC3_GCTL, 0x3004); setreg(DW + WUP_DWC3_GSNPSID, 0x3331180a); setreg(DW + WUP_DWC3_GHWPARAMS0, 1);
	setup_result(&r, 7, 1, 1, 1);
	WupProbe(&r, rd, 0);
	CHECK(r.Combined == WupVerdictErrorPending);
	n = WupFormat(&r, &L[0][0], 80, 16);
	print_lines("one DART with a pending error", L, n);
	for (unsigned i = 0; i < n; i++)
		CHECK(strlen(L[i]) <= 79);
	CHECK(n == 8);
	CHECK(!strcmp(L[5], "USB: dart1 ERROR code=00000b08 sid=0 addr=00000008:00000011"));
	CHECK(strstr(L[6], "verdict error-pending") != NULL);
}

static void t_probe_unpowered_and_unknown_core(void)
{
	WUP_RESULT r;
	char L[16][80];
	unsigned n;

	/* only the DWC3 is in the node: the DARTs are not read at all (no read of their windows) */
	fresh();
	setreg(DW + WUP_DWC3_GCTL, 0x00003004);
	setreg(DW + WUP_DWC3_GSNPSID, 0x12345678);
	setreg(DW + WUP_DWC3_GHWPARAMS0, 0);
	setup_result(&r, 1, 1, 0, 0);
	WupProbe(&r, rd, 0);
	CHECK(NREAD == 3);
	for (unsigned i = 0; i < NREAD; i++)
		CHECK(READS[i] >= DW && READS[i] < DW + 0x10000);
	CHECK(r.Combined == WupVerdictNotRead);
	CHECK(!strcmp(r.Dwc3.Core, "unknown") && r.Dwc3.PrtCapDir == 3);
	n = WupFormat(&r, &L[0][0], 80, 16);
	print_lines("DARTs not powered, unknown core id", L, n);
	CHECK(n == 5);
	CHECK(strstr(L[1], "dart0 FAIL not-mapped") && strstr(L[2], "dart1 FAIL not-mapped"));
	CHECK(strstr(L[3], "verdict not-read"));
	CHECK(strstr(L[4], "FAIL unsupported id=12345678"));

	/* one DART not powered: that one is not read, and there is no joint verdict */
	fresh();
	dart(D0, 1, 0, 0, 3, 0, 0);
	setup_result(&r, 3, 0, 1, 0);
	WupProbe(&r, rd, 0);
	for (unsigned i = 0; i < NREAD; i++)
		CHECK(READS[i] >= D0 && READS[i] < D0 + 0x4000);
	n = WupFormat(&r, &L[0][0], 80, 16);
	CHECK(strstr(L[n - 1], "dwc3 FAIL not-mapped") != NULL);
	CHECK(r.Combined == WupVerdictNotRead);

	/* the line limit is honoured when the caller gives few lines */
	n = WupFormat(&r, &L[0][0], 80, 2);
	CHECK(n == 2);
	/* and a tiny line buffer cuts, never overflows */
	{
		char small[3][12];

		n = WupFormat(&r, &small[0][0], 12, 3);
		CHECK(n == 3);
		for (unsigned i = 0; i < n; i++)
			CHECK(strlen(small[i]) < 12);
	}
}

int main(void)
{
	t_decide_table();
	t_probe_locked();
	t_probe_variants();
	t_probe_error_line();
	t_probe_unpowered_and_unknown_core();
	printf("test_core.c: %d checks, %d failed\n", t_checks, t_fail);
	return t_fail ? 1 : 0;
}
