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

static void dart(uint64_t base, unsigned sid, uint32_t p2, uint32_t cfg, uint32_t err, uint32_t tcr)
{
	setreg(base + WUP_DART_PARAMS1, 0x03000f00);
	setreg(base + WUP_DART_PARAMS2, p2);
	setreg(base + WUP_DART_ERROR, err);
	setreg(base + WUP_DART_ERROR_ADDR_LO, 0x11);
	setreg(base + WUP_DART_ERROR_ADDR_HI, 0x8);
	setreg(base + WUP_DART_CONFIG, cfg);
	setreg(base + WUP_DART_STREAMS_ENABLE, 0x3);
	setreg(base + WUP_DART_TCR(sid), tcr);
}

static void t_decide_table(void)
{
	/* (params2, config, error, tcr) -> verdict */
	const struct { uint32_t p2, cfg, err, tcr; WUP_VERDICT v; const char *why; } T[] = {
		{ 1, 0x0000, 0, 0x0000, WupVerdictCanSetBypass, "unlocked, translate off (empty)" },
		{ 1, 0x0000, 0, 0x0080, WupVerdictCanSetBypass, "unlocked, translating" },
		{ 1, 0x8000, 0, 0x0080, WupVerdictLockedTranslating, "locked, translating (the DESIGN-IN-THE-SMALL 6 example)" },
		{ 1, 0x8000, 0, 0x0000, WupVerdictLockedTranslating, "locked, nothing enabled" },
		{ 1, 0x0000, 0, 0x1100, WupVerdictAlreadyBypass, "unlocked, both bypass bits" },
		{ 1, 0x8000, 0, 0x1100, WupVerdictAlreadyBypass, "locked, both bypass bits" },
		{ 1, 0x0000, 0, 0x0100, WupVerdictCanSetBypass, "only BYPASS_DART: not a full bypass" },
		{ 1, 0x0000, 0, 0x1000, WupVerdictCanSetBypass, "only BYPASS_DAPF: not a full bypass" },
		{ 0, 0x0000, 0, 0x0080, WupVerdictNoBypassSupport, "PARAMS2 bit 0 clear" },
		{ 0, 0x8000, 0, 0x0080, WupVerdictNoBypassSupport, "no bypass and locked: the missing feature is named first" },
		{ 0, 0x0000, 0, 0x1100, WupVerdictAlreadyBypass, "bypass bits set although PARAMS2 says no: what is set counts" },
		{ 1, 0x0000, 0x80000008u, 0x0080, WupVerdictErrorPending, "ERROR flag set, a write fault" },
		{ 1, 0x8000, 0x80000010u, 0x1100, WupVerdictErrorPending, "ERROR flag wins over bypass and lock" },
		{ 0, 0x0000, 0x80000001u, 0x0000, WupVerdictErrorPending, "ERROR flag wins over a missing feature" },
		{ 1, 0x0000, 0x00000008u, 0x0080, WupVerdictCanSetBypass, "an error code without the flag is not pending" },
		{ 3, 0x0000, 0, 0x0000, WupVerdictCanSetBypass, "other PARAMS2 bits do not matter" },
		{ 1, 0x7fff, 0, 0x0080, WupVerdictCanSetBypass, "CONFIG bits other than 15 do not lock" },
	};

	for (unsigned i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
		WUP_VERDICT v = WupDecide(T[i].p2, T[i].cfg, T[i].err, T[i].tcr);

		if (v != T[i].v)
			printf("    row %u (%s): got %s want %s\n", i, T[i].why, WupVerdictName(v), WupVerdictName(T[i].v));
		CHECK(v == T[i].v);
	}
	CHECK(!strcmp(WupVerdictName(WupVerdictLockedTranslating), "locked-translating"));
	CHECK(!strcmp(WupVerdictName(WupVerdictNotRead), "not-read"));
}

static void print_lines(const char *title, char L[][80], unsigned n)
{
	printf("   -- %s --\n", title);
	for (unsigned i = 0; i < n; i++)
		printf("   %s\n", L[i]);
}

static void t_probe_locked(void)
{
	WUP_RESULT r;
	char L[16][80];
	unsigned n;
	static const uint64_t want[] = {
		D0 + 0x00, D0 + 0x04, D0 + 0x40, D0 + 0x50, D0 + 0x54, D0 + 0x60, D0 + 0xfc, D0 + 0x100,
		D1 + 0x00, D1 + 0x04, D1 + 0x40, D1 + 0x50, D1 + 0x54, D1 + 0x60, D1 + 0xfc, D1 + 0x104,
		DW + 0xc110, DW + 0xc120, DW + 0xc140,
	};

	fresh();
	dart(D0, 0, 1, 0x8000, 0, 0x80);
	dart(D1, 1, 1, 0x8000, 0, 0x80);
	setreg(DW + WUP_DWC3_GCTL, 0x00002004);       /* PRTCAPDIR = 2: device mode, as m1n1 leaves it [hypothesis] */
	setreg(DW + WUP_DWC3_GSNPSID, 0x55330000 | 0x330a);
	setreg(DW + WUP_DWC3_GHWPARAMS0, 0x40204048);
	memset(&r, 0, sizeof r);
	r.Ctl = 0; r.Powered = 7;
	r.Dwc3.Base = DW; r.Dwc3.Present = 1;
	r.Dart[0].Base = D0; r.Dart[0].Present = 1;
	r.Dart[1].Base = D1; r.Dart[1].Present = 1;
	WupProbe(&r, rd, 0);
	CHECK(r.Dart[0].Verdict == WupVerdictLockedTranslating && r.Dart[1].Verdict == WupVerdictLockedTranslating);
	CHECK(r.Combined == WupVerdictLockedTranslating);
	CHECK(r.Dwc3.PrtCapDir == 2 && !strcmp(r.Dwc3.Core, "dwc3"));
	CHECK(r.Dart[1].Tcr == 0x80 && r.Dart[1].Sid == 1);               /* the second DART is read at stream 1 */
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
	CHECK(!strcmp(L[1], "USB: dart0 verdict locked-translating cfg=00008000 tcr0=00000080 p2=00000001"));
	CHECK(!strcmp(L[2], "USB: dart0 regs p1=03000f00 se=00000003 err=00000000"));
	CHECK(!strcmp(L[3], "USB: dart1 verdict locked-translating cfg=00008000 tcr1=00000080 p2=00000001"));
	CHECK(!strcmp(L[5], "USB: dart verdict locked-translating (worst of the DARTs read)"));
	CHECK(!strcmp(L[6], "USB: dwc3 id=5533330a core=dwc3 gctl=00002004 mode=device hwp0=40204048"));
}

static void t_probe_mixed_and_error(void)
{
	WUP_RESULT r;
	char L[16][80];
	unsigned n;

	/* DART 0 in bypass, DART 1 with a pending error: the combined verdict is the worst */
	fresh();
	dart(D0, 0, 1, 0x0000, 0, 0x1100);
	dart(D1, 1, 1, 0x0000, 0x80000b08u, 0x0080);
	setreg(DW + WUP_DWC3_GCTL, 0x00001004);
	setreg(DW + WUP_DWC3_GSNPSID, 0x3331180a);
	setreg(DW + WUP_DWC3_GHWPARAMS0, 1);
	memset(&r, 0, sizeof r);
	r.Powered = 7; r.Dwc3.Base = DW; r.Dwc3.Present = 1;
	r.Dart[0].Base = D0; r.Dart[0].Present = 1; r.Dart[1].Base = D1; r.Dart[1].Present = 1;
	WupProbe(&r, rd, 0);
	CHECK(r.Dart[0].Verdict == WupVerdictAlreadyBypass && r.Dart[1].Verdict == WupVerdictErrorPending);
	CHECK(r.Combined == WupVerdictErrorPending);
	CHECK(!strcmp(r.Dwc3.Core, "dwc31") && r.Dwc3.PrtCapDir == 1);
	n = WupFormat(&r, &L[0][0], 80, 16);
	print_lines("one in bypass, one with a pending error, host mode", L, n);
	for (unsigned i = 0; i < n; i++)
		CHECK(strlen(L[i]) <= 79);
	CHECK(n == 8);
	CHECK(!strcmp(L[5], "USB: dart1 ERROR code=00000b08 sid=0 addr=00000008:00000011"));
	CHECK(strstr(L[6], "error-pending") != NULL);
	CHECK(strstr(L[7], "core=dwc31") && strstr(L[7], "mode=host"));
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
	memset(&r, 0, sizeof r);
	r.Powered = 1; r.Dwc3.Base = DW; r.Dwc3.Present = 1;
	r.Dart[0].Base = D0; r.Dart[1].Base = D1;                  /* Present = 0 */
	WupProbe(&r, rd, 0);
	CHECK(NREAD == 3);
	for (unsigned i = 0; i < NREAD; i++)
		CHECK(READS[i] >= DW && READS[i] < DW + 0x10000);
	CHECK(r.Dart[0].Verdict == WupVerdictNotRead && r.Combined == WupVerdictNotRead);
	CHECK(!strcmp(r.Dwc3.Core, "unknown") && r.Dwc3.PrtCapDir == 3);
	n = WupFormat(&r, &L[0][0], 80, 16);
	print_lines("DARTs not powered, unknown core id", L, n);
	CHECK(n == 5);
	CHECK(strstr(L[1], "dart0 FAIL not-mapped") && strstr(L[2], "dart1 FAIL not-mapped"));
	CHECK(strstr(L[3], "verdict not-read"));
	CHECK(strstr(L[4], "FAIL unsupported id=12345678"));

	/* the DWC3 not powered: no read at all in its window */
	fresh();
	dart(D0, 0, 1, 0, 0, 0);
	memset(&r, 0, sizeof r);
	r.Powered = 2; r.Dwc3.Base = DW; r.Dart[0].Base = D0; r.Dart[0].Present = 1; r.Dart[1].Base = D1;
	WupProbe(&r, rd, 0);
	for (unsigned i = 0; i < NREAD; i++)
		CHECK(READS[i] >= D0 && READS[i] < D0 + 0x4000);
	n = WupFormat(&r, &L[0][0], 80, 16);
	CHECK(strstr(L[n - 1], "dwc3 FAIL not-mapped") != NULL);
	CHECK(r.Combined == WupVerdictCanSetBypass);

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
	t_probe_mixed_and_error();
	t_probe_unpowered_and_unknown_core();
	printf("test_core.c: %d checks, %d failed\n", t_checks, t_fail);
	return t_fail ? 1 : 0;
}
