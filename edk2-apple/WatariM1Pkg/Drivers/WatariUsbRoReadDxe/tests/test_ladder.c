/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: the watari-usb G3 ladder engine (WatariUsbLadderCore) and the rung C PHY cycle (WatariUsbPhyCore). A fake
 * controller behind the callbacks; HostInit runs the real WuhRun on a small fake DWC3, so ID and read-back failures are real. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariUsbLadderCore.h"
#include "WatariUsbPhyCore.h"
#include "../WatariDwc3HostDxe/WatariDwc3HostCore.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define DWC 0x502280000ULL

/* ---- the fake ---------------------------------------------------------------------------------------------------------- */
static struct {
	/* knobs */
	int      ccs_rung;                  /* 'A' 'B' 'C', 0 = never */
	unsigned ccs_ms;                    /* after the start of that rung */
	int      no_halt_after;             /* rung whose disconnect leaves the controller running */
	int      dead_first;                /* handover: HCH=0 with PRTCAPDIR != host */
	int      host_at_entry, rs_at_entry;
	int      dart_err_after;            /* rung after whose stop the DART holds an error */
	int      dart_err_init, dart_err_running, dart_err_enum;   /* rung: after its init, during its watch, during its enumeration */
	int      flood;                     /* every op prints this many extra ordinary lines */
	int      bad_id_rung;               /* GSNPSID reads differently after the reset on this rung */
	int      start_fails, not_running, pp_off, pp_stuck, all_ones, stop_fails;
	unsigned pp_done;
	unsigned devices;
	const char *phy_fail;
	int      flap;                      /* PORTSC PLS changes every 100 ms */
	int      dead_later;                /* from the second rung's entry, stopped controller reads HCH=0 */
	/* state */
	unsigned now, start_ms, last_sample, max_gap;
	int      rung, running, watching;
	unsigned cap_dropped, n_keep;
	int      inited, enumerated, n_clear;
	int      n_register, n_release, n_start, n_stop, n_hostinit, n_prologue, n_phy, n_enum, n_ppw;
	uint32_t ppw_value;
	int      profiles[8];
	char     lines[128][WUL_LINE_SIZE];
	unsigned nlines, nlog, nreg;
	uint32_t reg[0x10000 / 4];
	int      id_reads;
	char     order[256];
} F;

static void note(const char *s) { strcat(F.order, s); }

/* The driver's screen: the same caps as its Line() (WulLineCap), and after the engine its DART post, done and result lines. */
static char     SCR[WUL_LINES_MAX][WUL_LINE_SIZE];
static unsigned NSCR;
static void scr(unsigned cap, const char *s)
{
	if (NSCR >= cap) { F.cap_dropped++; return; }
	snprintf(SCR[NSCR++], WUL_LINE_SIZE, "%s", s);
}
static void flood(void) { for (int i = 0; i < F.flood; i++) scr(WulLineCap(0), "USB: filler"); }

static uint32_t drd(void *c, uint64_t a)
{
	(void)c;
	if (a == DWC + WUH_DWC3_GSNPSID) return (F.bad_id_rung == F.rung && F.id_reads++ > 0) ? 0 : 0x33313130u;
	if (a == DWC + WUH_DWC3_DCTL) { F.reg[WUH_DWC3_DCTL / 4] &= ~WUH_DCTL_CSFTRST; }
	return F.reg[(a - DWC) / 4];
}
static void dwr(void *c, uint64_t a, uint32_t v) { (void)c; F.reg[(a - DWC) / 4] = v; }
static void ddl(void *c, unsigned us) { (void)c; F.now += us / 1000; }

static void o_regs(void *c, const char *r) { char b[96]; (void)c; F.rung = r[0]; F.id_reads = 0; F.nreg++; F.inited = 0; flood(); snprintf(b, sizeof b, "[%s]", r); note(b);
	snprintf(F.lines[F.nlines++], WUL_LINE_SIZE, "USB: %s entry regs", r); }
static int  o_hostmode(void *c) { (void)c; return F.host_at_entry; }
static void o_status(void *c, uint32_t *cmd, uint32_t *sts)
{
	(void)c;
	if (F.running) { *cmd = 1; *sts = 0; }
	else if (F.dead_later && F.rung == 'B') { *cmd = 0; *sts = 0; }
	else if (F.dead_first && F.n_start == 0) { *cmd = 0; *sts = 0; }
	else if (F.rs_at_entry && F.n_start == 0) { *cmd = 1; *sts = 0; }
	else { *cmd = 0; *sts = 1; }
}
static const char *o_phy(void *c) { (void)c; F.n_phy++; note("phy "); flood(); return F.phy_fail; }
static int  o_prologue(void *c) { (void)c; F.n_prologue++; note("prologue "); return 0; }
static int  o_hostinit(void *c, int profile)
{
	WUH_CFG cfg; WUH_IO io = { drd, dwr, ddl, 0 }; static WUH_RESULT r;

	(void)c;
	CHECK(!F.running);                                    /* never a reset while the controller runs */
	F.profiles[F.n_hostinit++ & 7] = profile; note("init ");
	memset(&cfg, 0, sizeof cfg);
	cfg.ModeIsHost = 1; cfg.Powered = 7; cfg.HaveDwc3 = cfg.HaveDart0 = cfg.HaveDart1 = 1;
	cfg.Dwc3Base = DWC; cfg.Dwc3Len = 0x10000; cfg.Profile = profile;
	F.reg[0] = 0x01100020u; F.reg[0x10 / 4] = 1; F.reg[0x24 / 4] = 1; F.reg[0x20 / 4] = 0;
	WuhRun(&cfg, &io, &r);
	flood();
	F.inited = 1;
	return !r.Ok;
}
static int  o_register(void *c) { (void)c; F.n_register++; note("register "); return 0; }
static int  o_start(void *c)
{
	(void)c; F.n_start++; note("start ");
	if (F.start_fails) return 1;
	F.running = !F.not_running; F.start_ms = F.now; F.watching = 1; F.last_sample = 0;
	return 0;
}
static unsigned o_nports(void *c) { (void)c; return 2; }
static uint32_t o_rdsc(void *c, unsigned p)
{
	uint32_t v = 0x2a0;                                   /* PP, PLS 5 */
	unsigned t = F.now - F.start_ms;

	(void)c;
	if (p == 0) { if (F.last_sample && F.now - F.last_sample > F.max_gap) F.max_gap = F.now - F.last_sample; F.last_sample = F.now; }
	if (F.pp_off && (!(F.pp_done & (1u << p)) || F.pp_stuck)) v &= ~(1u << 9);
	if (F.flap) v = (v & ~(0xfu << 5)) | (((t / 100) & 1 ? 7u : 5u) << 5);
	if (F.all_ones) return 0xffffffffu;
	if (p == 1 && F.ccs_rung == F.rung && F.running && t >= F.ccs_ms) v = 0x00020e03u | (3u << 10);
	return v;
}
static void o_wrsc(void *c, unsigned p, uint32_t v) { (void)c; F.pp_done |= 1u << p; F.n_ppw++; F.ppw_value = v; }
static unsigned o_now(void *c) { (void)c; return F.now; }
static void o_delay(void *c, unsigned ms) { (void)c; F.now += ms; }
static int  o_dart(void *c)
{
	(void)c;
	if (F.dart_err_init == F.rung && F.inited && !F.watching) return 1;
	if (F.dart_err_running == F.rung && F.running && F.watching && !F.enumerated) return 1;
	if (F.dart_err_enum == F.rung && F.enumerated) return 1;
	return F.dart_err_after == F.rung && !F.running && !F.watching && F.n_stop && F.order[strlen(F.order) - 2] == 'p';
}
static unsigned o_enum(void *c) { (void)c; F.n_enum++; CHECK(F.running); note("enum "); flood(); F.enumerated = 1; return F.devices; }
static int  o_stop(void *c)
{
	(void)c; F.n_stop++; note("stop ");
	CHECK(!F.running);                                    /* only a halted controller is disconnected */
	F.watching = 0;
	return F.stop_fails;
}
static void o_clearrun(void *c) { (void)c; F.n_clear++; if (F.no_halt_after != F.rung) F.running = 0; }
static void o_release(void *c) { (void)c; F.n_release++; note("release "); }
static void rec(const char *s) { CHECK(strlen(s) <= 79); CHECK(!strncmp(s, "USB: ", 5)); snprintf(F.lines[F.nlines++ & 127], WUL_LINE_SIZE, "%s", s); }
static void o_line(void *c, const char *s) { (void)c; rec(s); scr(WulLineCap(0), s); }
static void o_keep(void *c, const char *s) { (void)c; F.n_keep++; rec(s); scr(WulLineCap(1), s); }
static void o_log(void *c, const char *s) { (void)c; CHECK(strlen(s) <= 79); F.nlog++; }

static const WUL_OPS OPS = { o_regs, o_hostmode, o_status, o_phy, o_prologue, o_hostinit, o_register, o_start, o_nports, o_rdsc,
	o_wrsc, o_now, o_delay, o_dart, o_enum, o_stop, o_release, o_line, o_log, o_keep, o_clearrun, 0 };

static void fresh(void)
{
	memset(&F, 0, sizeof F);
	F.devices = 1;
	NSCR = 0;
	F.reg[WUH_DWC3_GCTL / 4] = 0x30c12000u;
}

static WUL_RESULT run(char only, int phy)
{
	WUL_SELECT s = { only, phy };
	WUL_RESULT r;

	memset(&r, 0, sizeof r);
	WulRun(&OPS, &s, &r);
	CHECK(strlen(r.Text) <= 79 && !strncmp(r.Text, "USB: RESULT ", 12));
	CHECK(F.n_register <= 1 && F.n_release == (r.NotHalted ? 0 : F.n_register));
	CHECK(F.n_keep <= 1);
	/* what the driver appends (WatariUsbRoReadDxe RunG3): all of it must still fit */
	{
		unsigned before = F.cap_dropped;

		scr(WUL_LINES_MAX - 2, "USB: dart0 post"); scr(WUL_LINES_MAX - 2, "USB: dart1 post");
		scr(WUL_LINES_MAX - 1, "USB: g3 done"); scr(WUL_LINES_MAX, r.Text);
		CHECK(F.cap_dropped == before && !strcmp(SCR[NSCR - 1], r.Text));
	}
	if (getenv("SCREEN")) { for (unsigned i = 0; i < F.nlines; i++) puts(F.lines[i]); puts(r.Text); puts(F.order); }
	return r;
}

static int has(const char *s) { for (unsigned i = 0; i < F.nlines && i < 128; i++) if (strstr(F.lines[i], s)) return 1; return 0; }

/* ---- the cases --------------------------------------------------------------------------------------------------------- */
static void t_winners(void)
{
	WUL_RESULT r;

	printf("  device on rung A; late on A; only on B; only on C\n");
	fresh(); F.ccs_rung = 'A'; F.ccs_ms = 40;
	r = run(0, 0);
	CHECK(r.Verdict == WulWorked && r.Rung == 0 && F.n_hostinit == 1 && F.profiles[0] == WUH_PROFILE_UBOOT && !F.n_prologue && !F.n_phy);
	CHECK(F.n_enum == 1 && !F.running);
	CHECK(!strcmp(r.Text, "USB: RESULT rung A (u-boot order) shows a device"));
	CHECK(has("USB: A port1 ") && has("ccs@40ms") && has("USB: stop Success") && has(" halted"));
	CHECK(F.now >= 10000);                                /* the full watch */
	CHECK(F.max_gap > 0 && F.max_gap <= 10);
	fresh(); F.ccs_rung = 'A'; F.ccs_ms = 9990;
	r = run(0, 0);
	CHECK(r.Verdict == WulWorked && r.Rung == 0 && F.n_start == 1);
	fresh(); F.ccs_rung = 'A'; F.ccs_ms = 10500;           /* after the watch: not seen */
	r = run(0, 0);
	CHECK(r.Verdict == WulNone && F.n_start == 2);
	fresh(); F.ccs_rung = 'B'; F.ccs_ms = 100;
	r = run(0, 1);
	CHECK(r.Verdict == WulWorked && r.Rung == 1 && F.n_start == 2 && F.n_register == 1 && F.n_phy == 0 && F.n_prologue == 1);
	CHECK(!strcmp(r.Text, "USB: RESULT rung B shows a device: confirm alone (rung=B, fresh boot)"));
	CHECK(F.profiles[1] == WUH_PROFILE_LINUX);
	CHECK(has("rung A (u-boot) CCS=no in 10 s, halted"));
	CHECK(!strcmp(F.order, "[A]init register start stop [B]prologue init start enum stop release "));
	fresh(); F.ccs_rung = 'C';
	r = run(0, 1);
	CHECK(r.Verdict == WulWorked && r.Rung == 2 && F.n_phy == 1 && F.n_prologue == 2);
	CHECK(!strcmp(F.order, "[A]init register start stop [B]prologue init start stop [C]phy prologue init start enum stop release "));
}

static void t_none_and_select(void)
{
	WUL_RESULT r;

	printf("  no device; rung C gating; one rung alone\n");
	fresh();
	r = run(0, 0);
	CHECK(r.Verdict == WulNone && F.n_start == 2 && F.n_phy == 0 && !F.n_enum);
	CHECK(!strcmp(r.Text, "USB: RESULT not fixed by these sequences: no CCS on A B"));
	CHECK(has("USB: rung C not allowed (no wel2.usb.phy=host)"));
	fresh();
	r = run(0, 1);
	CHECK(r.Verdict == WulNone && F.n_start == 3 && F.n_phy == 1 && F.n_register == 1);
	CHECK(!strcmp(r.Text, "USB: RESULT not fixed by these sequences: no CCS on A B C"));
	fresh(); F.ccs_rung = 'B';
	r = run('B', 0);
	CHECK(r.Verdict == WulWorked && F.n_start == 1 && F.profiles[0] == WUH_PROFILE_LINUX && F.n_prologue == 1);
	CHECK(!strcmp(r.Text, "USB: RESULT rung B alone shows a device"));
	fresh();
	r = run('A', 1);
	CHECK(r.Verdict == WulNone && F.n_start == 1 && F.n_phy == 0 && !strcmp(r.Text, "USB: RESULT not fixed by these sequences: no CCS on A"));
	fresh(); F.ccs_rung = 'C';
	r = run('C', 1);
	CHECK(r.Verdict == WulWorked && !strcmp(F.order, "[C]phy prologue init register start enum stop release "));
	fresh();
	r = run('C', 0);
	CHECK(r.Verdict == WulStopped && !F.n_hostinit && !F.n_phy && !F.n_register && strstr(r.Text, "rung C not allowed"));
}

static void t_stops(void)
{
	WUL_RESULT r;

	printf("  stop rules\n");
	fresh(); F.no_halt_after = 'A';                         /* RS clear does not stop it: nothing is disconnected or released */
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 0 && F.n_hostinit == 1 && r.NotHalted);
	CHECK(F.n_clear == 1 && F.n_stop == 0 && F.n_release == 0 && F.running);
	CHECK(!strcmp(r.Text, "USB: RESULT NOT HALTED: POWER OFF (A: controller did not halt)"));
	CHECK(has("no disconnect:") && has("NOT HALTED: POWER OFF") && F.now >= 10000 + WUL_HALT_MS);
	fresh(); F.stop_fails = 1;                              /* a failed disconnect counts as not halted */
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && F.n_hostinit == 1 && r.NotHalted && F.n_stop == 1 && !F.n_release && has("stop Error"));
	CHECK(strstr(r.Text, "NOT HALTED: POWER OFF"));
	fresh(); F.no_halt_after = 'A'; F.ccs_rung = 'A'; F.dart_err_enum = 'A';   /* the first reason is kept */
	r = run(0, 1);
	CHECK(r.NotHalted && !strcmp(r.Text, "USB: RESULT NOT HALTED: POWER OFF (A: DART error in enumeration)") && !F.n_stop);
	fresh(); F.rs_at_entry = 1;
	r = run(0, 0);
	CHECK(r.Verdict == WulStopped && !F.n_hostinit && !F.n_register && strstr(r.Text, "not halted: no reset"));
	CHECK(r.NotHalted && F.n_clear == 1 && !F.n_stop && has("NOT HALTED: POWER OFF"));   /* Run/Stop is cleared all the same */
	fresh(); F.dead_first = 1;                              /* device mode, as m1n1 left it: R/S = 0 passes */
	r = run(0, 0);
	CHECK(r.Verdict == WulNone && F.n_hostinit == 2 && has("device mode, R/S=0:"));
	fresh(); F.dead_first = 1; F.host_at_entry = 1;         /* host mode: HCH = 0 is a failure */
	r = run(0, 0);
	CHECK(r.Verdict == WulStopped && !F.n_hostinit && r.NotHalted);
	fresh(); F.bad_id_rung = 'A';
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 0 && !F.n_start && !F.n_register && strstr(r.Text, "DWC3 init"));
	fresh(); F.bad_id_rung = 'B';
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 1 && F.n_start == 1 && F.n_release == 1 && !F.n_phy);
	fresh(); F.dart_err_after = 'A';
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 0 && F.n_hostinit == 1 && strstr(r.Text, "DART error after stop"));
	/* every stop rule after registration stops the controller, once */
	fresh(); F.start_fails = 1;
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "ConnectController") && F.n_hostinit == 1);
	CHECK(F.n_stop == 1 && !F.running && !r.NotHalted && has("stop Success"));
	fresh(); F.not_running = 1;
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "controller not running") && F.n_hostinit == 1);
	CHECK(F.n_stop == 1 && !F.running && !r.NotHalted);
	fresh(); F.pp_off = 1; F.pp_stuck = 1;
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "PORTSC.PP read-back") && F.n_stop == 1 && !F.running && !r.NotHalted);
	fresh(); F.dart_err_running = 'A';
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "DART error while running") && F.n_stop == 1 && !F.running && !r.NotHalted);
	fresh(); F.ccs_rung = 'A'; F.dart_err_enum = 'A';
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "DART error in enumeration") && F.n_stop == 1 && !F.running && !r.NotHalted);
	fresh(); F.dart_err_init = 'A';                         /* no Start, no registration */
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "DART error after init") && !F.n_start && !F.n_register && !r.NotHalted);
	fresh(); F.dart_err_init = 'B';
	r = run(0, 1);
	CHECK(strstr(r.Text, "DART error after init") && F.n_start == 1 && F.n_release == 1 && !r.NotHalted);
	/* C alone never registers before the DWC3 was reset */
	fresh(); F.phy_fail = "PHY write refused";
	r = run('C', 1);
	CHECK(r.Verdict == WulStopped && !F.n_register && !F.n_hostinit && !r.NotHalted && !strcmp(F.order, "[C]phy "));
	fresh(); F.bad_id_rung = 'C';
	r = run('C', 1);
	CHECK(r.Verdict == WulStopped && !F.n_register && !F.n_start && F.n_hostinit == 1);
	/* the device-mode exception is for the time before anything started: after a rung, R/S = 0 with HCH = 0 does not pass */
	fresh(); F.dead_later = 1;
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 1 && F.n_hostinit == 1 && r.NotHalted && has("halt check FAIL"));
	/* the worst case: far more lines than the screen holds */
	fresh(); F.flood = 30; F.ccs_rung = 'C'; F.flap = 1;
	r = run(0, 1);
	CHECK(r.Verdict == WulWorked && F.cap_dropped > 0 && !strncmp(SCR[NSCR - 5], "USB: stop Success", 17));
	fresh(); F.phy_fail = "PHY host field read-back";
	r = run(0, 1);
	CHECK(r.Verdict == WulStopped && r.Rung == 2 && F.n_hostinit == 2 && strstr(r.Text, "PHY host field read-back"));
	fresh(); F.ccs_rung = 'A'; F.devices = 0;
	r = run(0, 1);
	CHECK(r.Verdict == WulCcsNoEnum && F.n_start == 1 && !strcmp(r.Text, "USB: RESULT rung A saw CCS but NOTHING enumerated: stopped"));
}

static void t_ports(void)
{
	WUL_RESULT r;
	uint32_t v;

	printf("  PORTSC: neutral write, PP, changes, all ones\n");
	/* every RW1C / RW1S / strobe bit is written 0, whatever it read */
	v = WulPortscPowerValue(0xffffffffu);
	CHECK(!(v & (1u << 1)) && !(v & (0x7fu << 17)) && !(v & (1u << 4)) && !(v & (1u << 16)) && !(v & (1u << 31)));
	CHECK(WulPortscPowerValue(0x000002a0u & ~0x200u) == 0x000002a0u);
	CHECK(WulPortscPowerValue(0x0e00c000u) == 0x0e00c200u);
	fresh(); F.pp_off = 1; F.ccs_rung = 'A'; F.ccs_ms = 100;
	r = run(0, 0);
	CHECK(r.Verdict == WulWorked && F.n_ppw == 2 && F.ppw_value == WulPortscPowerValue(0x0a0));
	fresh(); F.pp_off = 1; F.pp_stuck = 1;
	r = run(0, 0);
	CHECK(r.Verdict == WulStopped && strstr(r.Text, "PORTSC.PP read-back") && F.n_hostinit == 1);
	fresh(); F.all_ones = 1;
	r = run(0, 0);
	CHECK(r.Verdict == WulNone && F.n_ppw == 0 && F.nlog == 0);
	fresh(); F.flap = 1;
	r = run(0, 0);
	CHECK(r.Verdict == WulNone && F.nlog > 150 && has("USB: A p0 n=") && has(" @100 c0/p7/s0"));
	CHECK(WulSpeedName(3)[0] == 'h' && WulSpeedName(15)[0] == '?');
	CHECK(WulSlotSpeed((3u << 20) | 0x21u, 2u << 16, 2, 0x21) == 3);
	CHECK(WulSlotSpeed((3u << 20) | 0x21u, 2u << 16, 1, 0x21) == 0 && WulSlotSpeed((3u << 20) | 0x21u, 2u << 16, 2, 0x1) == 0);
	{
		char o = 'x';

		CHECK(WulParseRung(0, 0, &o) == 0 && o == 0);
		CHECK(WulParseRung("all", 4, &o) == 0 && o == 0);
		CHECK(WulParseRung("B", 2, &o) == 0 && o == 'B');
		CHECK(WulParseRung("D", 2, &o) && WulParseRung("a", 2, &o) && WulParseRung("AB", 3, &o) && WulParseRung("", 1, &o) && WulParseRung("A", 1, &o));
	}
}

/* ---- the PHY cycle ------------------------------------------------------------------------------------------------------ */
static uint32_t PIPE[0x40], PHY[0x40];
static struct { int w; uint64_t a; uint32_t v; } LOG[128];
static unsigned NLOG, PDELAY;
static uint32_t SIG_STUCK_CLEAR;

static uint32_t prd(void *c, uint64_t a)
{
	(void)c; LOG[NLOG].w = 0; LOG[NLOG++].a = a;
	if (a >= WPY_PHY_BASE && a < WPY_PHY_BASE + 0x100) return PHY[(a - WPY_PHY_BASE) / 4];
	CHECK(a >= WPY_PIPE_BASE && a < WPY_PIPE_BASE + 0x100);     /* nothing outside the two windows, ever */
	return PIPE[(a - WPY_PIPE_BASE) / 4 & 0x3f];
}
static void pwr(void *c, uint64_t a, uint32_t v)
{
	(void)c; LOG[NLOG].w = 1; LOG[NLOG].a = a; LOG[NLOG++].v = v;
	if (a >= WPY_PHY_BASE && a < WPY_PHY_BASE + 0x100) {
		if (a == WPY_PHY_BASE + WPY_SIG) v &= ~SIG_STUCK_CLEAR;
		PHY[(a - WPY_PHY_BASE) / 4] = v;
		return;
	}
	CHECK(a >= WPY_PIPE_BASE && a < WPY_PIPE_BASE + 0x100);
	PIPE[(a - WPY_PIPE_BASE) / 4 & 0x3f] = v;
}
static void pdl(void *c, unsigned us) { (void)c; PDELAY += us; }

static void phy_fresh(void)
{
	memset(PIPE, 0, sizeof PIPE); memset(PHY, 0, sizeof PHY); NLOG = 0; PDELAY = 0; SIG_STUCK_CLEAR = 0;
	PIPE[0x1c / 4] = 0x101u; PHY[0] = 0x80000002u; PHY[1] = 0x105u; PHY[2] = 0x1000u; PHY[7] = 0x1u;
}

static void t_phy(void)
{
	static const struct { int pipe; unsigned off; uint32_t v; } want[] = {
		{1,0x1c,0x100},{1,0x1c,0x110},
		{0,0x00,0x80000004u},{0,0x04,0x10d},{0,0x04,0x10f},{0,0x04,0x10f},{0,0x04,0x10b},{0,0x1c,0x60000001u},
		{0,0x08,0x100f},{0,0x04,0x103},{0,0x04,0x102},{0,0x04,0x100},{0,0x04,0x104},{0,0x1c,0x1},{0,0x00,0x2},
		{0,0x08,0x700f},
		{1,0x1c,0x100},{1,0x1c,0x101},
	};
	WPY_IO io = { prd, pwr, pdl, 0 };
	unsigned bad = 9, k = 0;
	WPY_WORDS w;

	printf("  PHY cycle: exact order, windows only, read-back failure, guard\n");
	phy_fresh();
	CHECK(WpyCycle(&io, &bad) == 0 && bad == 0);
	for (unsigned i = 0; i < NLOG; i++) if (LOG[i].w) {
		CHECK(k < 18 && LOG[i].a == (want[k].pipe ? WPY_PIPE_BASE : WPY_PHY_BASE) + want[k].off && LOG[i].v == want[k].v);
		if (getenv("TRACE")) printf("  W %09llx %08x\n", (unsigned long long)LOG[i].a, LOG[i].v);
		k++;
	}
	CHECK(k == 18 && PDELAY == 180);
	phy_fresh(); SIG_STUCK_CLEAR = 1u << 14;
	CHECK(WpyCycle(&io, &bad) == -1 && PIPE[0x1c / 4] == 0x101u);   /* released all the same */
	phy_fresh();
	WpyRead(&io, &w);
	CHECK(w.AonGen == 0x101 && w.Sig == 0x1000 && w.Usbctl == 0x80000002u);
	for (unsigned i = 0; i < NLOG; i++) CHECK(!LOG[i].w);
	CHECK(!WpyWriteAllowed(1, 0x0c, 0, 1) && !WpyWriteAllowed(1, 0x20, 0, 1) && !WpyWriteAllowed(1, 0x1c, 0, 2));
	CHECK(!WpyWriteAllowed(0, 0x10, 0, 0) && !WpyWriteAllowed(0, 0x04, 0, 0x10) && !WpyWriteAllowed(0, 0x08, 0, 1u << 16));
	CHECK(!WpyWriteAllowed(0, 0x1c, 0, 1) && !WpyWriteAllowed(0, 0x00, 0, 0x100) && WpyWriteAllowed(0, 0x00, 0x80000004u, 2));
}

int main(void)
{
	t_winners();
	t_none_and_select();
	t_stops();
	t_ports();
	t_phy();
	printf("%d checks, %d failed\n", t_checks, t_fail);
	return t_fail != 0;
}
