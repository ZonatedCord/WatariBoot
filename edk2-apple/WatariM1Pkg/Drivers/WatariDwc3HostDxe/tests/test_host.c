/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: WatariDwc3HostCore (watari-usb G2). A fake DWC3 window with a register file; every read and write is logged in order.
 * P-1b: the core reset is DCTL.CSFTRST (RUN_STOP cleared), not GCTL bit 11 / PHYSOFTRST; step 4 = SUSPHY after PRTCAPDIR, FLADJ/GSBUSCFG read only.
 * Checks: the exact write order, that nothing in the xHCI part of the window (USBCMD included) is ever written in ANY path, every
 * failure and timeout path, the refusal paths (zero accesses), the line format and the port decode. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariDwc3HostCore.h"
#include "WatariDwc3PortWatch.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define BASE 0x382280000ULL
#define WINDOW 0x10000u

static uint32_t REG[WINDOW / 4];
static struct { int w; uint64_t a; uint32_t v; } LOG[1024];
static unsigned NLOG, NREADS, NWRITES;
static uint64_t DELAY_TOTAL;
static unsigned NDELAY;

/* knobs */
static uint32_t STICKY[WINDOW / 4];         /* bits that stay set whatever is written (a reset bit that never clears) */
static uint32_t FORCE_CLEAR[WINDOW / 4];    /* bits that stay clear whatever is written */
static unsigned READY_AFTER;                /* USBSTS reads before HCH=1/CNR=0 appear; 0 = ready at once, 100000 = never */
static unsigned USBSTS_READS;
static unsigned DCTL_BUSY;
static uint32_t ID_AFTER;                   /* what GSNPSID reads from the second read on; 0 = unchanged */
static unsigned ID_READS;                  /* DCTL reads that still show CSFTRST after it was written (0 = clears at the first read) */
static int OPT_U3, OPT_VND;                 /* which opt-ins the test config enables (for the write-guard check) */
static uint32_t USBSTS_NOTREADY = 0;        /* what USBSTS reads until ready */
static uint32_t USBSTS_READY = 1;           /* HCH=1 */

static unsigned idx(uint64_t a) { return (unsigned)((a - BASE) / 4); }

static uint32_t rd(void *c, uint64_t a)
{
	(void)c;
	LOG[NLOG].w = 0; LOG[NLOG].a = a; NLOG++; NREADS++;
	if (a == BASE + WUH_DWC3_GSNPSID && ID_AFTER && ID_READS++ > 0) return ID_AFTER;
	if (a == BASE + (REG[0] & 0xff) + WUH_OP_USBSTS) {
		if (USBSTS_READS++ < READY_AFTER) return USBSTS_NOTREADY;
		return USBSTS_READY;
	}
	if (a == BASE + WUH_DWC3_DCTL && (REG[idx(a)] & WUH_DCTL_CSFTRST) && !(STICKY[idx(a)] & WUH_DCTL_CSFTRST)) {
		if (DCTL_BUSY > 0) { DCTL_BUSY--; return REG[idx(a)]; }
		REG[idx(a)] &= ~WUH_DCTL_CSFTRST;                  /* the reset completes */
	}
	return REG[idx(a)];
}

static void wr(void *c, uint64_t a, uint32_t v)
{
	(void)c;
	LOG[NLOG].w = 1; LOG[NLOG].a = a; LOG[NLOG].v = v; NLOG++; NWRITES++;
	REG[idx(a)] = (v & ~FORCE_CLEAR[idx(a)]) | STICKY[idx(a)];
}

static void dl(void *c, unsigned us) { (void)c; DELAY_TOTAL += us; NDELAY++; }

static const WUH_IO IO = { rd, wr, dl, 0 };

static void fresh(void)
{
	memset(REG, 0, sizeof REG); memset(STICKY, 0, sizeof STICKY); memset(FORCE_CLEAR, 0, sizeof FORCE_CLEAR);
	NLOG = NREADS = NWRITES = NDELAY = 0; DELAY_TOTAL = 0;
	ID_AFTER = 0; ID_READS = 0; READY_AFTER = 0; USBSTS_READS = 0; DCTL_BUSY = 0; OPT_U3 = OPT_VND = 0; USBSTS_NOTREADY = 0; USBSTS_READY = 1;
	REG[0] = (0x0110u << 16) | 0x20u;                       /* HCIVERSION 1.10, CAPLENGTH 0x20 */
	REG[WUH_XHCI_HCSPARAMS1 / 4] = (2u << 24) | (4u << 8) | 16u;   /* MaxPorts 2 */
	REG[WUH_XHCI_HCCPARAMS1 / 4] = 0x0200ffc1u;             /* AC64 = 1 */
	REG[WUH_DWC3_GSNPSID / 4] = 0x5533310au;
	REG[WUH_DWC3_GCTL / 4] = 0x00002400u;                   /* PRTCAPDIR = 2 (device) and an unrelated bit that must survive */
	REG[WUH_DWC3_DCTL / 4] = 0x80000300u;                   /* RUN_STOP set (must be cleared) and an unrelated bit that must survive */
	REG[WUH_DWC3_GFLADJ / 4] = 0x00000a24u; REG[WUH_DWC3_GSBUSCFG0 / 4] = 0x0000000fu; REG[WUH_DWC3_GSBUSCFG1 / 4] = 0x00000700u;
	REG[WUH_DWC3_GUSB2PHYCFG / 4] = 0x00000100u;
	REG[WUH_DWC3_GUSB3PIPECTL / 4] = 0x00010000u;
	REG[(0x20 + 0x400) / 4] = 0x00000e03u;                  /* port 0: CCS, PED, PP, speed 3 = hs */
	REG[(0x20 + 0x410) / 4] = 0x00000200u;                  /* port 1: PP only */
}

static WUH_CFG ok_cfg(void)
{
	WUH_CFG c;

	memset(&c, 0, sizeof c);
	c.ModeIsHost = 1; c.Powered = 7; c.HaveDwc3 = c.HaveDart0 = c.HaveDart1 = 1; c.Dwc3Base = BASE; c.Dwc3Len = WINDOW;
	return c;
}

/* The invariant of the whole gate: no write lands in the xHCI part of the window (offsets below the vendor block at 0xc100),
 * and none outside the allowed registers (DCTL, GCTL, GUSB2PHYCFG; GUSB3PIPECTL and 0xcd38/3c/40 only with the opt-ins). */
static void check_no_xhci_write(void)
{
	for (unsigned i = 0; i < NLOG; i++) {
		if (!LOG[i].w) continue;
		uint64_t off = LOG[i].a - BASE;
		CHECK(off >= 0xc100);
		CHECK(off == WUH_DWC3_DCTL || off == WUH_DWC3_GCTL || off == WUH_DWC3_GUSB2PHYCFG ||
		      (OPT_U3 && off == WUH_DWC3_GUSB3PIPECTL) || (OPT_VND && (off == WUH_VND_CD38 || off == WUH_VND_CD3C || off == WUH_VND_CD40)));
		CHECK(LOG[i].a != BASE + 0x20 + WUH_OP_USBCMD);
		CHECK(LOG[i].a != BASE + 0x00 + WUH_OP_USBCMD);
	}
}

static const char *last(const WUH_RESULT *r) { return r->NumLines ? r->Lines[r->NumLines - 1] : ""; }
static int has(const WUH_RESULT *r, const char *s)
{
	for (unsigned i = 0; i < r->NumLines; i++) if (strstr(r->Lines[i], s)) return 1;
	return 0;
}

static void check_lines(const WUH_RESULT *r)
{
	for (unsigned i = 0; i < r->NumLines; i++) {
		CHECK(strlen(r->Lines[i]) <= 79);
		CHECK(strncmp(r->Lines[i], "USB: ", 5) == 0);
	}
}

static void t_success(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  success path\n");
	fresh();
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && !r.Refused && r.BadWrites == 0);
	CHECK(strcmp(last(&r), "USB: dwc3 host ok") == 0);
	/* exact write sequence: DCTL (RUN_STOP cleared, CSFTRST set, other bits kept), PRTCAPDIR = host, then GUSB2PHYCFG SUSPHY.
	 * No GCTL bit 11, no PHYSOFTRST, GUSB3PIPECTL / GFLADJ / GSBUSCFG / vendor block never written. */
	CHECK(NWRITES == 3);
	unsigned k = 0; struct { uint64_t off; uint32_t v; } want[3] = {
		{ WUH_DWC3_DCTL, 0x40000300u },
		{ WUH_DWC3_GCTL, 0x00001400u },                 /* PRTCAPDIR 2 -> 1, bit 10 kept, bit 11 untouched */
		{ WUH_DWC3_GUSB2PHYCFG, 0x00000140u },          /* SUSPHY bit 6 set, after PRTCAPDIR */
	};
	for (unsigned i = 0; i < NLOG; i++) if (LOG[i].w) {
		CHECK(k < 3 && LOG[i].a == BASE + want[k].off && LOG[i].v == want[k].v);
		k++;
	}
	CHECK(k == 3);
	CHECK(REG[WUH_DWC3_GUSB3PIPECTL / 4] == 0x00010000u);   /* untouched (SUSPHY u3 is opt-in) */
	CHECK(REG[WUH_DWC3_GFLADJ / 4] == 0x00000a24u && REG[WUH_DWC3_GSBUSCFG0 / 4] == 0xfu && REG[WUH_DWC3_GSBUSCFG1 / 4] == 0x700u);
	CHECK(REG[WUH_VND_CD38 / 4] == 0 && REG[WUH_VND_CD3C / 4] == 0 && REG[WUH_VND_CD40 / 4] == 0);
	CHECK(DELAY_TOTAL == 0);                               /* CSFTRST cleared at the first read: no wait */
	CHECK(r.Dctl == 0x00000300u);
	CHECK(r.Gfladj == 0xa24u && r.Gsbuscfg0 == 0xfu && r.Gsbuscfg1 == 0x700u);
	CHECK(has(&r, "USB: dwc3 gfladj=00000a24 sbus0=0000000f sbus1=00000700"));
	CHECK(has(&r, "USB: dwc3 u2=00000140 u3=00010000"));
	/* order of the log: the three reads of step 4 come after the PRTCAPDIR write and before the SUSPHY write */
	{ int gw = -1, sw = -1, fr = -1; for (unsigned i = 0; i < NLOG; i++) {
		if (LOG[i].w && LOG[i].a == BASE + WUH_DWC3_GCTL) gw = (int)i;
		if (LOG[i].w && LOG[i].a == BASE + WUH_DWC3_GUSB2PHYCFG) sw = (int)i;
		if (!LOG[i].w && LOG[i].a == BASE + WUH_DWC3_GFLADJ) fr = (int)i; }
	  CHECK(gw >= 0 && fr > gw && sw > fr); }
	CHECK(r.Gsnpsid == 0x5533310au);
	CHECK(((r.Gctl >> 12) & 3) == 1);
	CHECK(r.CapLength == 0x20 && r.HciVersion == 0x0110 && r.MaxPorts == 2 && r.PortsRead == 2);
	CHECK(has(&r, "USB: dwc3 gsnpsid=0x5533310a usb3"));
	CHECK(has(&r, "USB: dwc3 reset ok"));
	CHECK(has(&r, "prtcapdir=host"));
	CHECK(has(&r, "HCH=1 CNR=0"));
	CHECK(has(&r, "hcsparams1=02000410"));
	CHECK(has(&r, "hccparams1=0200ffc1 AC64=1"));
	CHECK(has(&r, "USB: port0 portsc=00000e03 CCS=1 PED=1 speed=hs"));
	CHECK(has(&r, "USB: port1 portsc=00000200 CCS=0 PED=0 speed=none"));
	check_lines(&r);
	check_no_xhci_write();
	/* the port registers are read at op + 0x400 + 0x10 n with op = CAPLENGTH */
	int p0 = 0, p1 = 0;
	for (unsigned i = 0; i < NLOG; i++) { if (!LOG[i].w && LOG[i].a == BASE + 0x420) p0 = 1; if (!LOG[i].w && LOG[i].a == BASE + 0x430) p1 = 1; }
	CHECK(p0 && p1);
}

static void t_caplength40(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  CAPLENGTH 0x40, and ready only after 5 polls\n");
	fresh();
	REG[0] = (0x0100u << 16) | 0x40u;
	REG[(0x40 + 0x400) / 4] = 0x00000a03u;                  /* speed 2 = ls */
	REG[(0x40 + 0x410) / 4] = 0x00001003u;                  /* speed 4 = ss */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.CapLength == 0x40);
	CHECK(has(&r, "port0 portsc=00000a03 CCS=1 PED=1 speed=ls"));
	CHECK(has(&r, "port1 portsc=00001003 CCS=1 PED=1 speed=ss"));
	check_no_xhci_write();

	fresh();
	READY_AFTER = 5; USBSTS_NOTREADY = (1u << 11);          /* CNR = 1, HCH = 0 for five polls */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && USBSTS_READS == 6);
	check_no_xhci_write();
}

static void t_gsnpsid(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  wrong GSNPSID: nothing written\n");
	fresh();
	REG[WUH_DWC3_GSNPSID / 4] = 0x12340000u;               /* no known family */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && !r.Refused);
	CHECK(strcmp(last(&r), "USB: dwc3 host FAIL unsupported gsnpsid=12340000") == 0);
	CHECK(NWRITES == 0 && NREADS == 1 && NDELAY == 0);
	check_no_xhci_write();
}

static void t_families(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;
	struct { uint32_t id; const char *want; } t[] = {
		{ 0x33313130u, "USB: dwc3 gsnpsid=0x33313130 usb31" },   /* the M1's own value */
		{ 0x5533310au, "USB: dwc3 gsnpsid=0x5533310a usb3" },
		{ 0x33320100u, "USB: dwc3 gsnpsid=0x33320100 usb32" },
	};

	printf("  accepted GSNPSID families\n");
	for (unsigned i = 0; i < 3; i++) {
		fresh();
		REG[WUH_DWC3_GSNPSID / 4] = t[i].id;
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 1 && has(&r, t[i].want));
		check_lines(&r);
		check_no_xhci_write();
	}
	fresh();
	REG[WUH_DWC3_GSNPSID / 4] = 0x33330000u;                 /* near miss */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && NWRITES == 0);
}

static void t_reset_timeout(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  DCTL.CSFTRST stuck / slow\n");
	fresh();
	STICKY[WUH_DWC3_DCTL / 4] = WUH_DCTL_CSFTRST;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && !r.Refused && strncmp(last(&r), "USB: dwc3 host FAIL timeout dwc3-reset dctl=", 44) == 0);
	CHECK(strstr(last(&r), "dctl=40000300"));                 /* the last value read: CSFTRST still set, RUN_STOP cleared */
	CHECK(strstr(last(&r), "prtcapdir=host-left") == 0);       /* before step 3: nothing left in host mode */
	CHECK(strlen(last(&r)) <= 79);
	CHECK(NWRITES == 1);                                       /* the DCTL write only: no PRTCAPDIR, no SUSPHY */
	CHECK(NDELAY == WUH_RESET_POLLS && DELAY_TOTAL == (uint64_t)WUH_RESET_POLLS * WUH_RESET_STEP_US);   /* 10 x 20 ms, bounded */
	check_no_xhci_write();
	for (unsigned i = 0; i < NLOG; i++) CHECK(LOG[i].a - BASE >= 0xc100);   /* no xHCI register touched at all, read or write */
	CHECK(REG[WUH_DWC3_GCTL / 4] == 0x00002400u);              /* GCTL untouched, bit 11 never set */

	/* slow but finishing: CSFTRST reads set 9 times, clears on the 10th read (the last allowed) */
	fresh();
	DCTL_BUSY = WUH_RESET_POLLS - 1;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && NDELAY == WUH_RESET_POLLS - 1);
	check_no_xhci_write();
	/* one more busy read than the bound allows: timeout */
	fresh();
	DCTL_BUSY = WUH_RESET_POLLS;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL timeout dwc3-reset dctl=") && NWRITES == 1);
}

static void t_optin(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  opt-ins: USB3 SUSPHY and the vendor block (default off)\n");
	/* default off was checked in t_success (3 writes). USB3 SUSPHY alone: */
	fresh();
	c.Usb3Susphy = 1; OPT_U3 = 1;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.BadWrites == 0 && NWRITES == 4);
	{ unsigned k = 0; struct { uint64_t off; uint32_t v; } want[4] = {
		{ WUH_DWC3_DCTL, 0x40000300u }, { WUH_DWC3_GCTL, 0x00001400u }, { WUH_DWC3_GUSB2PHYCFG, 0x00000140u },
		{ WUH_DWC3_GUSB3PIPECTL, 0x00030000u } };            /* bit 17 set after PRTCAPDIR, bit 16 kept */
	  for (unsigned i = 0; i < NLOG; i++) if (LOG[i].w) { CHECK(k < 4 && LOG[i].a == BASE + want[k].off && LOG[i].v == want[k].v); k++; }
	  CHECK(k == 4); }
	check_no_xhci_write();
	/* vendor block alone: before PRTCAPDIR, after the reset; 0xcd40 read-modify-write of three fields */
	fresh();
	c = ok_cfg(); c.VendorCio = 1; OPT_VND = 1;
	REG[WUH_VND_CD40 / 4] = 0xff0000ffu;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.BadWrites == 0 && NWRITES == 6);
	{ unsigned k = 0; struct { uint64_t off; uint32_t v; } want[6] = {
		{ WUH_DWC3_DCTL, 0x40000300u }, { WUH_VND_CD38, 0x0f800f80u }, { WUH_VND_CD3C, 0x0fc00fc0u },
		{ WUH_VND_CD40, 0xff140a10u }, { WUH_DWC3_GCTL, 0x00001400u }, { WUH_DWC3_GUSB2PHYCFG, 0x00000140u } };
	  for (unsigned i = 0; i < NLOG; i++) if (LOG[i].w) { CHECK(k < 6 && LOG[i].a == BASE + want[k].off && LOG[i].v == want[k].v); k++; }
	  CHECK(k == 6); }
	check_no_xhci_write();
	/* a too short window is refused with VendorCio on too (by WUH_DWC3_MIN_LEN; the VendorCio-specific check is defence in depth and unreachable) */
	fresh();
	c = ok_cfg(); c.VendorCio = 1; c.Dwc3Len = 0x4000;
	WuhRun(&c, &IO, &r);
	CHECK(r.Refused && NREADS == 0 && NWRITES == 0);
	/* the guard itself: nothing in the xHCI block is reachable even with every opt-in on */
	fresh();
	c = ok_cfg(); c.VendorCio = 1; c.Usb3Susphy = 1; OPT_U3 = OPT_VND = 1;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.BadWrites == 0);
	check_no_xhci_write();
}

static void t_gctl_readback(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  PRTCAPDIR readback wrong\n");
	fresh();
	FORCE_CLEAR[WUH_DWC3_GCTL / 4] = 3u << 12;              /* the field never takes the value */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL devfault gctl=") && has(&r, " prtcapdir=host-left"));
	CHECK(NWRITES == 2);                                    /* DCTL and PRTCAPDIR; no SUSPHY write after a failed host readback */
	check_no_xhci_write();
	for (unsigned i = 0; i < NLOG; i++) CHECK(LOG[i].a - BASE >= 0xc100);   /* the xHCI block was not even read */
}

static void t_xhci_ready_timeout(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  HCH never 1, CNR stuck\n");
	fresh();
	READY_AFTER = 100000; USBSTS_NOTREADY = 0;              /* HCH stays 0 */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL timeout xhci-ready=") && has(&r, " prtcapdir=host-left"));
	CHECK(NWRITES == 3);                                    /* nothing after the SUSPHY write */
	CHECK(USBSTS_READS == WUH_READY_POLLS);
	check_no_xhci_write();
	for (unsigned i = 0; i < NLOG; i++) if (!LOG[i].w && LOG[i].a - BASE < 0xc100) CHECK(LOG[i].a - BASE == 0 || LOG[i].a - BASE == 0x24);   /* only CAPLENGTH and USBSTS */

	fresh();
	READY_AFTER = 100000; USBSTS_NOTREADY = 1u | (1u << 11);   /* HCH = 1 but CNR stuck */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL timeout xhci-ready=00000801"));
	CHECK(NWRITES == 3);
	check_no_xhci_write();
}

static void t_usbcmd_devfault(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;
	uint32_t bad[3] = { 1u, 4u, 5u };

	printf("  USBCMD R/S or INTE already set\n");
	for (int i = 0; i < 3; i++) {
		fresh();
		REG[0x20 / 4] = bad[i];
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && has(&r, "FAIL devfault usbcmd=") && has(&r, " prtcapdir=host-left") && strlen(last(&r)) <= 79);
		CHECK(NWRITES == 3);                                /* no write after the SUSPHY one, and none to USBCMD */
		CHECK(r.PortsRead == 0);                            /* it stops touching the hardware: no further reads either */
		CHECK(REG[0x20 / 4] == bad[i]);                     /* untouched */
		check_no_xhci_write();
		unsigned last_read_after = 0;
		for (unsigned j = 0; j < NLOG; j++) if (!LOG[j].w && LOG[j].a == BASE + 0x20 + WUH_OP_USBCMD) last_read_after = j;
		CHECK(last_read_after == NLOG - 1);                 /* the USBCMD read was the last access */
	}
}

static void t_caplength_bad(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;
	uint32_t bad[4] = { 0x00, 0x1c, 0x22, 0x200 };

	printf("  CAPLENGTH out of range\n");
	for (int i = 0; i < 4; i++) {
		fresh();
		REG[0] = (0x0110u << 16) | bad[i];
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && has(&r, "FAIL devfault caplength=") && has(&r, " prtcapdir=host-left"));
		CHECK(NWRITES == 3);
		check_no_xhci_write();
	}
}

static void t_ports_cap(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  MaxPorts 255: only 16 ports read\n");
	fresh();
	REG[WUH_XHCI_HCSPARAMS1 / 4] = 255u << 24;
	for (unsigned n = 0; n < 16; n++) REG[(0x20 + 0x400 + 0x10 * n) / 4] = 0x00001003u;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.MaxPorts == 255 && r.PortsRead == 16);
	CHECK(r.NumLines <= WUH_MAX_LINES);
	CHECK(has(&r, "ports=255") && has(&r, "port15 portsc=00001003") && !has(&r, "port16"));
	CHECK(strcmp(last(&r), "USB: dwc3 host ok") == 0);
	check_lines(&r);
	check_no_xhci_write();
}

static void t_window_bad(void)
{
	WUH_RESULT r;
	WUH_CFG c;
	struct { uint64_t base, len; } t[] = {
		{ BASE, 0xcc00 },                    /* too short for 0xc2c4 / the ADT length */
		{ BASE, 0 },
		{ BASE, 0xcd00 },                    /* long enough but not 16 KB aligned */
		{ BASE + 0x1000, 0x10000 },          /* base not aligned */
		{ 0xffffffffffffc000ULL, 0x10000 },  /* base + length overflows */
	};

	printf("  window validation: refuse with zero accesses\n");
	for (unsigned i = 0; i < 5; i++) {
		fresh();
		c = ok_cfg(); c.Dwc3Base = t[i].base; c.Dwc3Len = t[i].len;
		CHECK(WuhCheck(&c) != 0);
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && r.Refused == 1 && strcmp(last(&r), "USB: dwc3 host FAIL refused window-bad") == 0);
		CHECK(NREADS == 0 && NWRITES == 0 && NDELAY == 0);
	}
	fresh();
	c = ok_cfg(); c.Dwc3Len = 0xc000 + 0x4000;           /* exactly the smallest aligned length >= 0xcd00 */
	CHECK(WuhCheck(&c) == 0);
	c = ok_cfg(); c.ParseError = "refused node-bad-cells";
	WuhRun(&c, &IO, &r);
	CHECK(r.Refused && strcmp(last(&r), "USB: dwc3 host FAIL refused node-bad-cells") == 0 && NREADS == 0 && NWRITES == 0);
}

static void be(unsigned char *p, uint64_t base, uint64_t len)
{
	for (int i = 0; i < 8; i++) { p[i] = (unsigned char)(base >> (56 - 8 * i)); p[8 + i] = (unsigned char)(len >> (56 - 8 * i)); }
}

static void t_parse(void)
{
	unsigned char reg[48];
	WUH_CFG c;
	static const char good[] = "dwc3\0dart0\0dart1";           /* the literal's own NUL terminates the last name */

	printf("  reg / reg-names parse\n");
	be(reg, BASE, 0x10000); be(reg + 16, 0x382f00000ULL, 0x4000); be(reg + 32, 0x382f80000ULL, 0x4000);
	memset(&c, 0, sizeof c);
	CHECK(WuhParseNode(&c, reg, 48, good, sizeof good) == 0);
	CHECK(c.HaveDwc3 && c.HaveDart0 && c.HaveDart1 && c.Dwc3Base == BASE && c.Dwc3Len == 0x10000);
	{ static const char order[] = "dart1\0dwc3\0dart0"; unsigned char r2[48];
	  be(r2, 0x382f80000ULL, 0x4000); be(r2 + 16, BASE, 0x10000); be(r2 + 32, 0x382f00000ULL, 0x4000);
	  memset(&c, 0, sizeof c); CHECK(WuhParseNode(&c, r2, 48, order, sizeof order) == 0 && c.Dwc3Base == BASE && c.HaveDart0); }
	{ static const char dup[] = "dwc3\0dart0\0dwc3";           /* duplicate */
	  memset(&c, 0, sizeof c); CHECK(strcmp(WuhParseNode(&c, reg, 48, dup, sizeof dup), "refused node-dup-name") == 0); }
	{ static const char few[] = "dwc3\0dart0";                /* 2 names, 3 windows */
	  memset(&c, 0, sizeof c); CHECK(strcmp(WuhParseNode(&c, reg, 48, few, sizeof few), "refused node-bad-names") == 0); }
	{ static const char many[] = "dwc3\0dart0\0dart1\0extra"; /* 4 names, 3 windows */
	  memset(&c, 0, sizeof c); CHECK(strcmp(WuhParseNode(&c, reg, 48, many, sizeof many), "refused node-bad-names") == 0); }
	{ char unt[] = { 'd', 'w', 'c', '3', 0, 'd', 'a', 'r', 't', '0', 0, 'd', 'a', 'r', 't', '1' };   /* last name unterminated: no read past 16 */
	  memset(&c, 0, sizeof c); CHECK(strcmp(WuhParseNode(&c, reg, 48, unt, sizeof unt), "refused node-bad-names") == 0); }
	memset(&c, 0, sizeof c);
	CHECK(strcmp(WuhParseNode(&c, reg, 40, good, sizeof good), "refused node-bad-reg") == 0);   /* not a multiple of 16 bytes */
	CHECK(strcmp(WuhParseNode(&c, reg, 0, good, sizeof good), "refused node-bad-reg") == 0);
	/* a missing dart name leaves HaveDart1 clear: WuhCheck says window-missing */
	{ static const char x[] = "dwc3\0dart0\0other"; memset(&c, 0, sizeof c);
	  CHECK(WuhParseNode(&c, reg, 48, x, sizeof x) == 0 && !c.HaveDart1);
	  c.ModeIsHost = 1; c.Powered = 7; CHECK(strcmp(WuhCheck(&c), "refused window-missing") == 0); }
}

static void t_refusals(void)
{
	WUH_RESULT r;
	WUH_CFG c;

	printf("  refusals: zero MMIO accesses\n");
	for (int k = 0; k < 8; k++) {
		fresh();
		c = ok_cfg();
		switch (k) {
		case 0: c.ModeIsHost = 0; break;
		case 1: c.Powered = 0; break;
		case 2: c.Powered = 3; break;                       /* DART stream 1 not powered */
		case 3: c.Powered = 6; break;                       /* DWC3 not powered */
		case 4: c.HaveDwc3 = 0; break;
		case 5: c.HaveDart0 = 0; break;
		case 6: c.HaveDart1 = 0; break;
		case 7: c.Powered = 0x5; break;
		}
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && r.Refused == 1);
		CHECK(NREADS == 0 && NWRITES == 0 && NDELAY == 0);
		CHECK(strncmp(last(&r), "USB: dwc3 host FAIL refused ", 28) == 0);
		CHECK(r.NumLines == 1);
		check_lines(&r);
	}
	/* extra powered bits beyond the three do not matter, the three must all be set */
	fresh();
	c = ok_cfg(); c.Powered = 0xf;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1);
}

/* ---- the port watch (F-56): PORTSC read again after host init, only by the --usbhost driver ---- */
#define P1 ((0x20 + 0x400) / 4)
#define P2 ((0x20 + 0x410) / 4)
#define EMPTY  0x000002a0u                  /* PP, PLS 5 (RxDetect) */
#define HS_IN  0x000202e1u                  /* CCS, CSC, PP, PLS 7 (Polling), speed 0 before the port reset */

static WUH_WATCH W;

static int whas(const char *s)
{
	for (unsigned i = 0; i < W.NumLines; i++) if (strstr(W.Lines[i], s)) return 1;
	return 0;
}

static void wcheck_lines(void)
{
	CHECK(W.NumLines <= WUH_WATCH_MAX_LINES);
	for (unsigned i = 0; i < W.NumLines; i++) {
		CHECK(strlen(W.Lines[i]) <= 79);
		CHECK(strncmp(W.Lines[i], "USB: ", 5) == 0);
	}
}

static void start_ports(uint32_t p1, uint32_t p2, WUH_CFG *c, WUH_RESULT *r)
{
	fresh();
	REG[P1] = p1; REG[P2] = p2;
	*c = ok_cfg();
	WuhRun(c, &IO, r);
	CHECK(r->Ok == 1);
	WuwStart(c, &IO, r, &W);
}

/* a sample is reads of the two PORTSC only */
static void check_watch_reads_only(unsigned from)
{
	for (unsigned i = from; i < NLOG; i++) {
		CHECK(!LOG[i].w);
		CHECK(LOG[i].a == BASE + 0x420 || LOG[i].a == BASE + 0x430);
	}
}

/* The shared core (also linked by the G3/G5 flavours) keeps its accesses: it never reads an extended capability and reads each PORTSC
 * once. */
static void t_core_unchanged(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r; unsigned n1 = 0, x = 0;

	printf("  the core alone: no capability read, one read per port\n");
	fresh();
	WuhRun(&c, &IO, &r);
	for (unsigned i = 0; i < NLOG; i++) {
		if (LOG[i].w) continue;
		n1 += LOG[i].a == BASE + 0x420;
		x += LOG[i].a == BASE + 0x800;
	}
	CHECK(n1 == 1 && x == 0);
	CHECK(has(&r, "USB: port0 portsc=00000e03 CCS=1 PED=1 speed=hs"));
}

static void t_watch_start(void)
{
	WUH_CFG c; WUH_RESULT r;

	printf("  watch: the first block\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	CHECK(W.NumLines == r.NumLines - 2 + 4 + 1);
	CHECK(!whas("portsc=") && whas("USB: dwc3 reset ok") && whas("xhci usbcmd="));
	CHECK(strcmp(W.Lines[W.NumLines - 1], "USB: dwc3 host ok") == 0);
	CHECK(whas("USB: ports read 1 times to 0ms; longest not sampled 0-0ms"));
	CHECK(whas("USB: port1 usb? first=000002a0 latest=000002a0 no change"));
	CHECK(whas("USB: port2 CCS=0 PED=0 speed=none PLS=5 ccs-seen=0 csc-seen=0 nodata-seen=0"));
	wcheck_lines();
}

static void t_watch_late(void)
{
	WUH_CFG c; WUH_RESULT r; unsigned from, n;

	printf("  watch: connect appears late\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	from = NLOG; n = W.NumLines;
	CHECK(WuwSample(&c, &IO, &r, &W, 250) == 0);
	REG[P1] = HS_IN;
	CHECK(WuwSample(&c, &IO, &r, &W, 500) == 1);
	CHECK(WuwSample(&c, &IO, &r, &W, 750) == 0);
	CHECK(whas("port1 usb? first=000002a0 latest=000202e1 change@500ms"));
	CHECK(whas("port1 CCS=1 PED=0 speed=none PLS=7 ccs-seen=1 csc-seen=1 nodata-seen=0"));
	CHECK(whas("port2 usb? first=000002a0 latest=000002a0 no change"));
	CHECK(W.NumLines == n && NLOG - from == 6);
	check_watch_reads_only(from);
	wcheck_lines();
}

static void t_watch_drop(void)
{
	WUH_CFG c; WUH_RESULT r;

	printf("  watch: connect then disconnect; CSC from a pulse between two reads\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	REG[P2] = HS_IN;
	CHECK(WuwSample(&c, &IO, &r, &W, 500) == 2);
	REG[P2] = EMPTY | (1u << 17);
	CHECK(WuwSample(&c, &IO, &r, &W, 3500) == 2);
	CHECK(whas("port2 usb? first=000002a0 latest=000202a0 change@500ms"));      /* the FIRST change time stays */
	CHECK(whas("port2 CCS=0 PED=0 speed=none PLS=5 ccs-seen=1 csc-seen=1"));
	/* CSC already in the first read */
	start_ports(EMPTY | (1u << 17), EMPTY, &c, &r);
	CHECK(whas("port1 CCS=0 PED=0 speed=none PLS=5 ccs-seen=0 csc-seen=1"));
}

static void t_watch_gap(void)
{
	WUH_CFG c; WUH_RESULT r;

	printf("  watch: the longest interval without a read is printed\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	WuwSample(&c, &IO, &r, &W, 250);
	WuwSample(&c, &IO, &r, &W, 500);
	WuwSample(&c, &IO, &r, &W, 4200);
	WuwSample(&c, &IO, &r, &W, 4450);
	CHECK(whas("USB: ports read 5 times to 4450ms; longest not sampled 500-4200ms"));
	CHECK(whas("port1 usb? first=000002a0 latest=000002a0 no change"));
	wcheck_lines();
}

static void t_watch_never(void)
{
	WUH_CFG c; WUH_RESULT r; unsigned from;

	printf("  watch: never connects\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	from = NLOG;
	for (unsigned s = 1; s <= 80; s++) CHECK(WuwSample(&c, &IO, &r, &W, 250 * s) == 0);
	CHECK(W.ChangeMs[0] == WUH_NO_CHANGE && W.ChangeMs[1] == WUH_NO_CHANGE);
	CHECK(whas("port1 CCS=0 PED=0 speed=none PLS=5 ccs-seen=0 csc-seen=0"));
	CHECK(whas("ports read 81 times to 20000ms; longest not sampled 0-250ms"));
	CHECK(NWRITES == 3 && NLOG - from == 160);
	check_watch_reads_only(from);
	check_no_xhci_write();
}

static void t_watch_all_ones(void)
{
	WUH_CFG c; WUH_RESULT r;

	printf("  watch: all-ones is not a connect and not a change, but is remembered\n");
	start_ports(EMPTY, EMPTY, &c, &r);
	REG[P1] = 0xffffffffu;
	CHECK(WuwSample(&c, &IO, &r, &W, 500) == 1);
	CHECK(whas("port1 usb? first=000002a0 latest=ffffffff no change"));
	CHECK(whas("port1 reads all-ones (no data) ccs-seen=0 csc-seen=0 nodata-seen=1"));
	REG[P1] = EMPTY;
	CHECK(WuwSample(&c, &IO, &r, &W, 750) == 1);
	CHECK(whas("port1 usb? first=000002a0 latest=000002a0 no change"));
	CHECK(whas("port1 CCS=0 PED=0 speed=none PLS=5 ccs-seen=0 csc-seen=0 nodata-seen=1"));
	wcheck_lines();
	start_ports(0xffffffffu, EMPTY, &c, &r);
	CHECK(whas("port1 reads all-ones (no data) ccs-seen=0 csc-seen=0 nodata-seen=1"));
}

static void t_watch_not_ok(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r; unsigned from;

	printf("  watch: host init failed: the core's lines, no access\n");
	fresh();
	REG[0x20 / 4] = 1u;                                     /* USBCMD devfault */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0);
	from = NLOG;
	WuwStart(&c, &IO, &r, &W);
	CHECK(WuwSample(&c, &IO, &r, &W, 500) == 0 && NLOG == from);
	CHECK(W.NumLines == r.NumLines && memcmp(W.Lines, r.Lines, r.NumLines * WUH_LINE_SIZE) == 0);
}

static void t_watch_16(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  watch: 16 ports\n");
	fresh();
	REG[WUH_XHCI_HCSPARAMS1 / 4] = 255u << 24;
	for (unsigned n = 0; n < 16; n++) REG[(0x20 + 0x400 + 0x10 * n) / 4] = 0xfffffffeu;
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	WuwSample(&c, &IO, &r, &W, 4000000000u);
	CHECK(whas("port16 usb? first=fffffffe") && !whas("port17"));
	CHECK(strcmp(W.Lines[W.NumLines - 1], "USB: dwc3 host ok") == 0);
	wcheck_lines();
}

/* Supported Protocol capabilities: a chain at byte 0x800 (HCCPARAMS1 31:16 = 0x200 dwords, the fake's default) */
static void proto(unsigned at, unsigned major, unsigned next, unsigned first, unsigned count)
{
	REG[at / 4] = (major << 24) | (next << 8) | 2u;
	REG[at / 4 + 1] = 0x20425355u;                          /* "USB " */
	REG[at / 4 + 2] = (count << 8) | first;
}

static void t_protocols(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  Supported Protocol capabilities: labels, bad pointers, loops\n");
	fresh();
	REG[0x800 / 4] = (4u << 8) | 1u;                         /* another capability first */
	proto(0x810, 2, 4, 1, 1);
	proto(0x820, 3, 0, 2, 1);
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	CHECK(r.Ok == 1 && whas("port1 usb2 first=") && whas("port2 usb3 first="));
	check_no_xhci_write();

	/* port offset 0 is ignored; a range beyond MaxPorts is cut */
	fresh();
	proto(0x800, 2, 4, 0, 1);
	proto(0x810, 3, 0, 2, 255);
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	CHECK(r.Ok == 1 && whas("port1 usb? ") && whas("port2 usb3 ") && !whas("port3"));

	/* bad pointers: below the capability block, at or past the global registers: no read there */
	uint32_t bad[4] = { 0x0001u, 0x3040u /* 0xc100 */, 0x303fu /* 0xc0fc: the name would be past it */, 0xffffu };
	for (int i = 0; i < 4; i++) {
		unsigned n4 = 0, ng0 = 0, ng1 = 0;
		fresh();
		REG[WUH_XHCI_HCCPARAMS1 / 4] = (bad[i] << 16) | 1u;
		if (i == 2) REG[0xc0fc / 4] = (2u << 24) | 2u;       /* a protocol header whose name and ports lie in the global block */
		WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
		CHECK(r.Ok == 1 && whas("port1 usb? "));
		check_no_xhci_write();
		for (unsigned j = 0; j < NLOG; j++) {
			uint64_t off = LOG[j].a - BASE;
			CHECK(off < WINDOW);
			if (LOG[j].w) continue;
			n4 += off == 0x04; ng0 += off == WUH_DWC3_GSBUSCFG0; ng1 += off == WUH_DWC3_GSBUSCFG1;
		}
		CHECK(n4 == 1 && ng0 == 1 && ng1 == 1);              /* only the normal reads of HCSPARAMS1 and GSBUSCFG0/1 */
	}

	/* a long chain of capabilities with next = 1: the walk stops at the limit */
	fresh();
	for (unsigned a = 0x800; a < 0x1800; a += 4) REG[a / 4] = (1u << 8) | 1u;
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	{ unsigned walked = 0; for (unsigned j = 0; j < NLOG; j++) if (!LOG[j].w && LOG[j].a >= BASE + 0x800 && LOG[j].a < BASE + 0x1800) walked++;
	  CHECK(r.Ok == 1 && walked == WUH_XECP_MAX); }

	/* all-ones capability: stop at once */
	fresh();
	REG[0x800 / 4] = 0xffffffffu;
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	CHECK(r.Ok == 1 && whas("port1 usb? "));
}

/* ---- the SUSPHY trial (opt-in build only): one extra write, GUSB2PHYCFG bit 6 cleared, after phase 1 ---- */
static WUH_TRIAL T;

static void trial_start(WUH_CFG *c, WUH_RESULT *r)
{
	start_ports(EMPTY, EMPTY, c, r);
	WutInit(r, &W, &T);
}

/* read, then step, as the driver does once a second */
static int tick(WUH_CFG *c, WUH_RESULT *r, int sec, uint32_t ms)
{
	WuwSample(c, &IO, r, &W, ms);
	return WutStep(c, &IO, r, &W, &T, sec, ms);
}

/* writes made after log position `from` */
static unsigned writes_from(unsigned from, uint64_t *addr, uint32_t *val)
{
	unsigned n = 0;

	for (unsigned i = from; i < NLOG; i++) if (LOG[i].w) { n++; *addr = LOG[i].a; *val = LOG[i].v; }
	return n;
}

static void t_trial_clear(void)
{
	WUH_CFG c; WUH_RESULT r; unsigned from, lines; uint64_t a = 0; uint32_t v = 0;

	printf("  trial: one write after phase 1, bit 6 only\n");
	trial_start(&c, &r);
	lines = W.NumLines;
	CHECK(strcmp(W.Lines[W.NumLines - 1], "USB: dwc3 host ok") == 0);
	CHECK(whas("USB: susphy trial: phase 1, SUSPHY still set, no extra write yet"));
	from = NLOG;
	tick(&c, &r, -1, 500);
	for (int sec = 0; sec < WUT_CLEAR_SECOND; sec++) tick(&c, &r, sec, 1000 + 1000 * sec);
	CHECK(writes_from(from, &a, &v) == 0 && T.State == WUT_WAIT);
	CHECK(tick(&c, &r, WUT_CLEAR_SECOND, 11000) == 1);
	CHECK(writes_from(from, &a, &v) == 1 && a == BASE + WUH_DWC3_GUSB2PHYCFG && v == 0x00000100u);
	CHECK(T.State == WUT_CLEARED && T.Old == 0x140u && T.New == 0x100u && r.BadWrites == 0);
	CHECK(whas("USB: susphy trial: U2 00000140 -> 00000100, cleared at 11000ms"));
	CHECK(whas("USB: susphy trial: PP at-clear=11 now=11 ccs@none"));
	for (int sec = WUT_CLEAR_SECOND + 1; sec < 26; sec++) CHECK(tick(&c, &r, sec, 1000 + 1000 * sec) == 0);
	CHECK(writes_from(from, &a, &v) == 1 && W.NumLines == lines);
	check_no_xhci_write();
	wcheck_lines();
	/* a device that appears in phase 2 */
	REG[P2] = HS_IN;
	CHECK(tick(&c, &r, 26, 27000) == 1);
	CHECK(whas("ccs@27000ms") && whas("port2 usb? first=000002a0 latest=000202e1 change@27000ms"));
}

static void t_trial_skip(void)
{
	WUH_CFG c; WUH_RESULT r; unsigned from; uint64_t a; uint32_t v;

	printf("  trial: CCS seen in phase 1 (even if gone): no write\n");
	trial_start(&c, &r);
	from = NLOG;
	REG[P1] = HS_IN;
	CHECK(tick(&c, &r, 2, 3000) == 1);
	REG[P1] = EMPTY;
	tick(&c, &r, 3, 4000);
	CHECK(tick(&c, &r, WUT_CLEAR_SECOND, 11000) == 1);
	tick(&c, &r, WUT_CLEAR_SECOND + 1, 12000);
	CHECK(writes_from(from, &a, &v) == 0 && T.State == WUT_SKIPPED);
	CHECK(whas("USB: susphy trial: skipped, CCS seen in phase 1, no write"));
	CHECK(whas("ccs@3000ms"));
	wcheck_lines();
}

static void t_trial_bad(void)
{
	WUH_CFG c; WUH_RESULT r; unsigned from; uint64_t a = 0; uint32_t v = 0;

	printf("  trial: read-back mismatch, all-ones, failed init\n");
	trial_start(&c, &r);
	STICKY[WUH_DWC3_GUSB2PHYCFG / 4] = WUH_SUSPHY_U2;
	from = NLOG;
	tick(&c, &r, WUT_CLEAR_SECOND, 11000);
	tick(&c, &r, WUT_CLEAR_SECOND + 1, 12000);
	CHECK(writes_from(from, &a, &v) == 1 && T.State == WUT_MISMATCH);
	CHECK(whas("USB: susphy trial: U2 00000140 -> 00000140, READ-BACK MISMATCH at 11000ms"));
	wcheck_lines();

	trial_start(&c, &r);
	REG[WUH_DWC3_GUSB2PHYCFG / 4] = 0xffffffffu;
	from = NLOG;
	tick(&c, &r, WUT_CLEAR_SECOND, 11000);
	CHECK(writes_from(from, &a, &v) == 0 && T.State == WUT_NOREAD);
	CHECK(whas("USB: susphy trial: reads all-ones, no write"));

	trial_start(&c, &r);
	W.NodataSeen[0] = 1;                                    /* one port read all ones in phase 1 */
	from = NLOG;
	tick(&c, &r, WUT_CLEAR_SECOND, 11000);
	tick(&c, &r, WUT_CLEAR_SECOND + 1, 12000);
	CHECK(writes_from(from, &a, &v) == 0 && T.State == WUT_NOREAD);

	fresh();
	REG[0x20 / 4] = 1u;                                     /* USBCMD devfault */
	c = ok_cfg();
	WuhRun(&c, &IO, &r);
	WuwStart(&c, &IO, &r, &W);
	WutInit(&r, &W, &T);
	from = NLOG;
	CHECK(tick(&c, &r, WUT_CLEAR_SECOND, 11000) == 0 && NLOG == from && W.NumLines == r.NumLines);
}

/* ---- the init profiles of the ladder (docs/adr/draft-usb-host-ladder.md) ------------------------------------------------ */
typedef struct { char k; unsigned off; uint32_t v; } TR;

static void check_trace(const TR *want, unsigned n)
{
	unsigned i;

	CHECK(NLOG == n);
	for (i = 0; i < n && i < NLOG; i++) {
		int bad = (LOG[i].w != (want[i].k == 'W')) || (LOG[i].a != BASE + want[i].off) || (LOG[i].w && LOG[i].v != want[i].v);
		CHECK(!bad);
		if (bad) { printf("      at access %u: %c %04x %08x\n", i, LOG[i].w ? 'W' : 'R', (unsigned)(LOG[i].a - BASE), LOG[i].w ? LOG[i].v : 0); break; }
	}
}

static void print_trace(const char *name)
{
	if (!getenv("TRACE")) return;
	printf("TRACE %s\n", name);
	for (unsigned i = 0; i < NLOG; i++)
		if (LOG[i].w) printf("  W %04x %08x\n", (unsigned)(LOG[i].a - BASE), LOG[i].v);
		else printf("  R %04x\n", (unsigned)(LOG[i].a - BASE));
}

/* Profile 0: the whole access list, generated with the core as it was before the profiles (commit 23f90a3): G2 and G5 keep it. */
static void t_profile0_trace(void)
{
#define PRE   {'R',0xc120,0},{'R',0xc704,0},{'W',0xc704,0x40000300u},{'R',0xc704,0}
#define VND   {'W',0xcd38,0x0f800f80u},{'W',0xcd3c,0x0fc00fc0u},{'R',0xcd40,0},{'W',0xcd40,0x00140a10u}
#define MID   {'R',0xc110,0},{'W',0xc110,0x00001400u},{'R',0xc110,0},{'R',0xc630,0},{'R',0xc100,0},{'R',0xc104,0},{'R',0xc200,0},{'W',0xc200,0x00000140u}
#define U3W   {'R',0xc2c0,0},{'W',0xc2c0,0x00030000u}
#define POST  {'R',0xc200,0},{'R',0xc2c0,0},{'R',0,0},{'R',0x24,0},{'R',0x20,0},{'R',0x04,0},{'R',0x10,0},{'R',0x420,0},{'R',0x430,0}
	static const TR plain[] = { PRE, MID, POST };
	static const TR u3[]    = { PRE, MID, U3W, POST };
	static const TR vnd[]   = { PRE, VND, MID, POST };
	static const TR both[]  = { PRE, VND, MID, U3W, POST };
	const TR *want[4] = { plain, u3, vnd, both };
	unsigned n[4] = { sizeof plain / sizeof plain[0], sizeof u3 / sizeof u3[0], sizeof vnd / sizeof vnd[0], sizeof both / sizeof both[0] };

	printf("  profile 0: register trace unchanged\n");
	for (int v = 0; v < 4; v++) {
		WUH_CFG c = ok_cfg(); WUH_RESULT r;

		fresh(); c.Usb3Susphy = v & 1; c.VendorCio = v >> 1;
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 1 && r.BadWrites == 0);
		check_trace(want[v], n[v]);
	}
}

static void uboot_regs(void)
{
	fresh();
	REG[WUH_DWC3_GCTL / 4] = 0x30c12000u | 0x39u;          /* device mode; SCALEDOWN, DISSCRAMBLE and DSBLCLKGTNG set */
	REG[WUH_DWC3_GUSB2PHYCFG / 4] = 0x00002440u;           /* SUSPHY set as found */
	REG[WUH_DWC3_GUSB3PIPECTL / 4] = 0x010e0002u;
	REG[WUH_DWC3_GHWPARAMS1 / 4] = 1u << 24;               /* clock gating offered */
}

static void t_profile_uboot(void)
{
	static const TR want[] = {
		{'R',0xc120,0},
		{'R',0xc110,0},{'W',0xc110,0x30c12839u},           /* CORESOFTRESET */
		{'R',0xc2c0,0},{'W',0xc2c0,0x810e0002u},
		{'R',0xc200,0},{'W',0xc200,0x80002440u},
		{'R',0xc2c0,0},{'W',0xc2c0,0x010e0002u},
		{'R',0xc200,0},{'W',0xc200,0x00002440u},
		{'R',0xc110,0},{'W',0xc110,0x30c12039u},
		{'R',0xc2c0,0},{'R',0xc200,0},{'R',0xc110,0},{'R',0xc120,0},
		{'R',0xc144,0},
		{'R',0xc110,0},{'W',0xc110,0x30c12000u},           /* SCALEDOWN, DISSCRAMBLE, DSBLCLKGTNG cleared */
		{'R',0xc110,0},
		{'R',0xc110,0},{'W',0xc110,0x30c11000u},           /* PRTCAPDIR = host */
		{'R',0xc110,0},
		{'R',0xc630,0},{'R',0xc100,0},{'R',0xc104,0},
		{'R',0xc200,0},{'R',0xc2c0,0},                     /* SUSPHY as found: no write */
		{'R',0,0},{'R',0x24,0},{'R',0x20,0},{'R',0x04,0},{'R',0x10,0},{'R',0x420,0},{'R',0x430,0},
	};
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  profile UBOOT: order, bits, delays\n");
	c.Profile = WUH_PROFILE_UBOOT;
	uboot_regs();
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.BadWrites == 0);
	check_trace(want, sizeof want / sizeof want[0]);
	print_trace("rung A (UBOOT)");
	CHECK(NDELAY == 2 && DELAY_TOTAL == 200000);
	CHECK(REG[WUH_DWC3_DCTL / 4] == 0x80000300u);          /* no DCTL.CSFTRST */
	check_lines(&r);
	/* no clock gating offered: DSBLCLKGTNG stays */
	uboot_regs(); REG[WUH_DWC3_GHWPARAMS1 / 4] = 0;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && (REG[WUH_DWC3_GCTL / 4] & 0x39u) == 0x01u);
}

static void t_profile_linux(void)
{
	static const TR want[] = {
		PRE, {'R',0xc120,0},
		{'R',0xc144,0},{'R',0xc110,0},{'W',0xc110,0x00002400u},{'R',0xc110,0},   /* GCTL init as in rung A */
		VND, {'R',0xcd38,0}, {'R',0xcd3c,0}, {'R',0xcd40,0}, MID, U3W, POST
	};
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  profile LINUX: profile 0 + vendor block + both SUSPHY + ID check\n");
	c.Profile = WUH_PROFILE_LINUX;
	fresh();
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && r.BadWrites == 0);
	check_trace(want, sizeof want / sizeof want[0]);
	print_trace("rung B (LINUX)");
	/* the same GCTL bits as rung A, from a dirty GCTL */
	uboot_regs();
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && (REG[WUH_DWC3_GCTL / 4] & 0x39u) == 0);
	CHECK(!has(&r, "mismatch") && !has(&r, "susphy"));
	/* a vendor word that reads back wrong is said, and is not a stop */
	uboot_regs(); FORCE_CLEAR[WUH_VND_CD38 / 4] = 0xffffffffu;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 1 && has(&r, "dwc3 vendor mismatch cd38=00000000 cd3c=0fc00fc0 cd40="));
	check_lines(&r);
	/* a SUSPHY bit that does not stick is a stop */
	uboot_regs(); FORCE_CLEAR[WUH_DWC3_GUSB2PHYCFG / 4] = WUH_SUSPHY_U2;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "dwc3 host FAIL susphy read-back u2="));
	check_lines(&r);
	uboot_regs(); FORCE_CLEAR[WUH_DWC3_GUSB3PIPECTL / 4] = WUH_SUSPHY_U3;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "susphy read-back"));
}

static void t_prologue(void)
{
	static const TR want[] = {
		{'R',0xc200,0},{'W',0xc200,0x00002400u},{'R',0xc2c0,0},{'W',0xc2c0,0x010c0002u},
		{'R',0xc110,0},{'W',0xc110,0x30c12000u},{'R',0xc200,0},{'R',0xc2c0,0},{'R',0xc110,0},
	};
	WUH_CFG c = ok_cfg();

	printf("  prologue: SUSPHY cleared, PRTCAPDIR = device\n");
	uboot_regs();
	REG[WUH_DWC3_GCTL / 4] = 0x30c11000u;
	CHECK(WuhPrologue(&c, &IO) == 1);
	check_trace(want, sizeof want / sizeof want[0]);
	print_trace("prologue");
	uboot_regs(); STICKY[WUH_DWC3_GUSB2PHYCFG / 4] = WUH_SUSPHY_U2;
	CHECK(WuhPrologue(&c, &IO) == 0);
}

static void t_profile_failures(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;
	int p;

	printf("  profiles: wrong ID after reset, reset bits that stick, short window, unknown profile\n");
	for (p = WUH_PROFILE_UBOOT; p <= WUH_PROFILE_LINUX; p++) {
		c.Profile = p;
		uboot_regs(); ID_AFTER = 0xffffffffu;
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && strstr(last(&r), "gsnpsid-after-reset=ffffffff") != 0);
		CHECK((REG[WUH_DWC3_GCTL / 4] & WUH_GCTL_PRTCAPDIR_MASK) == 0x2000u);   /* never switched to host */
	}
	c.Profile = WUH_PROFILE_UBOOT;
	uboot_regs(); STICKY[WUH_DWC3_GUSB2PHYCFG / 4] = WUH_PHYSOFTRST;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && strstr(last(&r), "devfault reset-bits") != 0);
	uboot_regs(); STICKY[WUH_DWC3_GCTL / 4] = WUH_GCTL_CORESOFTRESET;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && strstr(last(&r), "devfault reset-bits") != 0);
	uboot_regs(); STICKY[WUH_DWC3_GCTL / 4] = WUH_GCTL_DISSCRAMBLE;
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && strstr(last(&r), "devfault gctl-init") != 0);
	check_lines(&r);

	c = ok_cfg(); c.Profile = WUH_PROFILE_LINUX; c.Dwc3Len = 0xcd00; fresh();
	WuhRun(&c, &IO, &r);
	CHECK(r.Refused && NLOG == 0);
	c.Profile = 3; c.Dwc3Len = WINDOW; fresh();
	WuhRun(&c, &IO, &r);
	CHECK(r.Refused && NLOG == 0 && strstr(last(&r), "bad-profile") != 0);
}

/* The guard, mutation style: each profile refuses the registers and bits of the others. */
static void t_guard(void)
{
	WUH_CFG d = ok_cfg(), u = ok_cfg(), l = ok_cfg();

	printf("  write guard per profile\n");
	u.Profile = WUH_PROFILE_UBOOT; l.Profile = WUH_PROFILE_LINUX;
	u.VendorCio = u.Usb3Susphy = 1;                        /* the opt-ins open nothing in UBOOT */
	CHECK(!WuhWriteAllowed(&d, WUH_DWC3_GCTL, 0, WUH_GCTL_CORESOFTRESET));
	CHECK(!WuhWriteAllowed(&l, WUH_DWC3_GCTL, 0, WUH_GCTL_CORESOFTRESET));
	CHECK(WuhWriteAllowed(&u, WUH_DWC3_GCTL, 0, WUH_GCTL_CORESOFTRESET));
	CHECK(!WuhWriteAllowed(&u, WUH_DWC3_GCTL, 0, 1u << 16));
	CHECK(!WuhWriteAllowed(&d, WUH_DWC3_GUSB2PHYCFG, 0, WUH_PHYSOFTRST));
	CHECK(!WuhWriteAllowed(&l, WUH_DWC3_GUSB2PHYCFG, 0, WUH_PHYSOFTRST));
	CHECK(WuhWriteAllowed(&u, WUH_DWC3_GUSB2PHYCFG, 0, WUH_PHYSOFTRST));
	CHECK(!WuhWriteAllowed(&u, WUH_DWC3_GUSB2PHYCFG, 0, WUH_SUSPHY_U2));
	CHECK(!WuhWriteAllowed(&d, WUH_DWC3_GUSB3PIPECTL, 0, WUH_SUSPHY_U3));
	CHECK(WuhWriteAllowed(&l, WUH_DWC3_GUSB3PIPECTL, 0, WUH_SUSPHY_U3));
	CHECK(WuhWriteAllowed(&u, WUH_DWC3_GUSB3PIPECTL, 0, WUH_PHYSOFTRST));
	CHECK(!WuhWriteAllowed(&u, WUH_DWC3_GUSB3PIPECTL, 0, WUH_SUSPHY_U3));
	CHECK(!WuhWriteAllowed(&u, WUH_DWC3_DCTL, 0, WUH_DCTL_CSFTRST));
	CHECK(!WuhWriteAllowed(&d, WUH_VND_CD38, 0, 0) && !WuhWriteAllowed(&u, WUH_VND_CD38, 0, 0) && WuhWriteAllowed(&l, WUH_VND_CD38, 0, 0));
	CHECK(!WuhWriteAllowed(&l, WUH_VND_CD40, 0, 0xff000000u));
	CHECK(!WuhWriteAllowed(&u, 0x20, 0, 1) && !WuhWriteAllowed(&l, 0x20, 0, 1) && !WuhWriteAllowed(&l, WUH_DWC3_GFLADJ, 0, 1));
}

/* The Windows path's two guards around the reset (rung A's, moved to where the --usbboot firmware can use them). */
static void t_reset_guard(void)
{
	static const struct { uint32_t cmd, sts, gctl; int ok; const char *say; } k[] = {
		{ 0,          1, 0x2000, 1, 0 },                      /* halted */
		{ 0,          1, 0x1000, 1, 0 },                      /* halted, host mode */
		{ 0,          0, 0x2000, 1, "device mode, R/S=0" },   /* the M1 as m1n1 leaves it: not halted, device mode */
		{ 0,          0, 0x1000, 0, "not halted: no reset" }, /* host mode and not halted */
		{ 1,          0, 0x2000, 0, "not halted: no reset" }, /* running */
		{ 0xffffffff, 1, 0x2000, 0, "not halted: no reset" }, /* nothing answers */
	};
	WUH_CFG c = ok_cfg(); static WUH_RESULT r; unsigned i;

	printf("  reset guard: a controller that is not halted is not reset\n");
	c.Profile = WUH_PROFILE_UBOOT;
	for (i = 0; i < sizeof k / sizeof k[0]; i++) {
		fresh();
		REG[WUH_DWC3_GCTL / 4] = k[i].gctl;
		REG[(0x20 + WUH_OP_USBCMD) / 4] = k[i].cmd;
		USBSTS_READY = k[i].sts;
		memset(&r, 0, sizeof r);
		CHECK(WuhResetAllowed(&c, &IO, &r) == k[i].ok);
		CHECK(NWRITES == 0);
		CHECK(r.NumLines == (k[i].say ? 1u : 0u));
		if (k[i].say) CHECK(strstr(r.Lines[0], k[i].say) != 0 && strlen(r.Lines[0]) < 80);
		if (!k[i].ok) CHECK(strstr(r.Lines[0], "FAIL") != 0);
	}
	fresh(); REG[0] = 0xffffffffu; memset(&r, 0, sizeof r);      /* no readable capability register */
	CHECK(WuhResetAllowed(&c, &IO, &r) == 0 && NWRITES == 0);
	/* device mode with the xHCI block reading 0 (model HF-56; the ladder's rung A reads USBCMD / USBSTS = 0 there and goes on) */
	fresh(); REG[0] = 0; USBSTS_READY = 0; memset(&r, 0, sizeof r);
	REG[(0x20 + WUH_OP_USBCMD) / 4] = 0;
	CHECK(WuhResetAllowed(&c, &IO, &r) == 1 && NWRITES == 0);
	fresh(); REG[0] = 0; USBSTS_READY = 0; REG[WUH_DWC3_GCTL / 4] = 0x1000u; memset(&r, 0, sizeof r);
	CHECK(WuhResetAllowed(&c, &IO, &r) == 0);                 /* the same words in host mode: refused */
}

static void t_power_ports(void)
{
	WUH_CFG c = ok_cfg(); static WUH_RESULT r;

	printf("  port power: only unpowered ports, only PP and the sticky bits, read back\n");
	fresh();
	REG[(0x20 + 0x400) / 4] = 0x00020ee3u;                      /* powered, CCS, a change bit */
	REG[(0x20 + 0x410) / 4] = 0x000202a0u & ~0x200u;            /* PP = 0, a change bit and PLS */
	memset(&r, 0, sizeof r);
	CHECK(WuhPowerPorts(&c, &IO, &r) == 0);
	CHECK(NWRITES == 1 && REG[(0x20 + 0x410) / 4] == 0x000002a0u);  /* no RW1C bit, no PED */
	CHECK(r.NumLines == 1 && strstr(r.Lines[0], "port power ports=2 set=1 fail=0") != 0);
	CHECK(DELAY_TOTAL == 20000);
	fresh(); memset(&r, 0, sizeof r);                           /* both already powered: nothing written */
	CHECK(WuhPowerPorts(&c, &IO, &r) == 0 && NWRITES == 0 && strstr(r.Lines[0], "set=0 fail=0") != 0);
	fresh(); REG[(0x20 + 0x410) / 4] = 0; FORCE_CLEAR[(0x20 + 0x410) / 4] = 0x200u; memset(&r, 0, sizeof r);
	CHECK(WuhPowerPorts(&c, &IO, &r) == 1 && strstr(r.Lines[0], "fail=1") != 0 && strstr(r.Lines[0], "FAIL") != 0);
	fresh(); REG[WUH_XHCI_HCSPARAMS1 / 4] = 0; memset(&r, 0, sizeof r);
	CHECK(WuhPowerPorts(&c, &IO, &r) == 1 && NWRITES == 0 && strstr(r.Lines[0], "FAIL") != 0);
}

int main(void)
{
	t_reset_guard();
	t_power_ports();
	t_profile0_trace();
	t_profile_uboot();
	t_profile_linux();
	t_prologue();
	t_profile_failures();
	t_guard();
	t_success();
	t_caplength40();
	t_gsnpsid();
	t_families();
	t_reset_timeout();
	t_optin();
	t_gctl_readback();
	t_xhci_ready_timeout();
	t_usbcmd_devfault();
	t_caplength_bad();
	t_ports_cap();
	t_window_bad();
	t_parse();
	t_refusals();
	t_core_unchanged();
	t_watch_start();
	t_watch_late();
	t_watch_drop();
	t_watch_gap();
	t_watch_never();
	t_watch_all_ones();
	t_watch_not_ok();
	t_watch_16();
	t_protocols();
	t_trial_clear();
	t_trial_skip();
	t_trial_bad();
	printf("%d checks, %d failed\n", t_checks, t_fail);
	return t_fail ? 1 : 0;
}
