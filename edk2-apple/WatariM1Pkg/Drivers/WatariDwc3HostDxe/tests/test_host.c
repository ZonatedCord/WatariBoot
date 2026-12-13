/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: WatariDwc3HostCore (watari-usb G2). A fake DWC3 window with a register file; every read and write is logged in order.
 * Checks: the exact write order, that nothing in the xHCI part of the window (USBCMD included) is ever written in ANY path, every
 * failure and timeout path, the refusal paths (zero accesses), the line format and the port decode. */
#include <stdio.h>
#include <string.h>
#include "WatariDwc3HostCore.h"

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
static uint32_t USBSTS_NOTREADY = 0;        /* what USBSTS reads until ready */
static uint32_t USBSTS_READY = 1;           /* HCH=1 */

static unsigned idx(uint64_t a) { return (unsigned)((a - BASE) / 4); }

static uint32_t rd(void *c, uint64_t a)
{
	(void)c;
	LOG[NLOG].w = 0; LOG[NLOG].a = a; NLOG++; NREADS++;
	if (a == BASE + (REG[0] & 0xff) + WUH_OP_USBSTS) {
		if (USBSTS_READS++ < READY_AFTER) return USBSTS_NOTREADY;
		return USBSTS_READY;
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
	READY_AFTER = 0; USBSTS_READS = 0; USBSTS_NOTREADY = 0; USBSTS_READY = 1;
	REG[0] = (0x0110u << 16) | 0x20u;                       /* HCIVERSION 1.10, CAPLENGTH 0x20 */
	REG[WUH_XHCI_HCSPARAMS1 / 4] = (2u << 24) | (4u << 8) | 16u;   /* MaxPorts 2 */
	REG[WUH_XHCI_HCCPARAMS1 / 4] = 0x0200ffc1u;             /* AC64 = 1 */
	REG[WUH_DWC3_GSNPSID / 4] = 0x5533310au;
	REG[WUH_DWC3_GCTL / 4] = 0x00002400u;                   /* PRTCAPDIR = 2 (device) and an unrelated bit that must survive */
	REG[WUH_DWC3_GUSB2PHYCFG / 4] = 0x00000140u;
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
 * and none outside the three allowed registers. */
static void check_no_xhci_write(void)
{
	for (unsigned i = 0; i < NLOG; i++) {
		if (!LOG[i].w) continue;
		uint64_t off = LOG[i].a - BASE;
		CHECK(off >= 0xc100);
		CHECK(off == WUH_DWC3_GCTL || off == WUH_DWC3_GUSB2PHYCFG || off == WUH_DWC3_GUSB3PIPECTL);
		CHECK(LOG[i].a != BASE + 0x20 + WUH_OP_USBCMD);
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
	/* exact write sequence: assert x3 (read-modify-write, other bits kept), then release x3, then PRTCAPDIR = host */
	CHECK(NWRITES == 7);
	unsigned k = 0; struct { uint64_t off; uint32_t v; } want[7] = {
		{ WUH_DWC3_GCTL, 0x00002400u | (1u << 11) },
		{ WUH_DWC3_GUSB2PHYCFG, 0x00000140u | (1u << 31) },
		{ WUH_DWC3_GUSB3PIPECTL, 0x00010000u | (1u << 31) },
		{ WUH_DWC3_GCTL, 0x00002400u },
		{ WUH_DWC3_GUSB2PHYCFG, 0x00000140u },
		{ WUH_DWC3_GUSB3PIPECTL, 0x00010000u },
		{ WUH_DWC3_GCTL, 0x00001400u },                 /* PRTCAPDIR 2 -> 1, bit 10 kept */
	};
	for (unsigned i = 0; i < NLOG; i++) if (LOG[i].w) {
		CHECK(k < 7 && LOG[i].a == BASE + want[k].off && LOG[i].v == want[k].v);
		k++;
	}
	CHECK(k == 7);
	/* the 100 ms settle sits between the assert writes and the release writes */
	CHECK(DELAY_TOTAL == WUH_RESET_SETTLE_US);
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

	printf("  reset bit stuck\n");
	for (int which = 0; which < 3; which++) {
		unsigned offs[3] = { WUH_DWC3_GCTL, WUH_DWC3_GUSB2PHYCFG, WUH_DWC3_GUSB3PIPECTL };
		uint32_t bit[3] = { 1u << 11, 1u << 31, 1u << 31 };

		fresh();
		STICKY[offs[which] / 4] = bit[which];
		WuhRun(&c, &IO, &r);
		CHECK(r.Ok == 0 && strncmp(last(&r), "USB: dwc3 host FAIL timeout dwc3-reset gctl=", 44) == 0);
		CHECK(strstr(last(&r), " u2=") && strstr(last(&r), " u3=") && strstr(last(&r), "prtcapdir=host-left") == 0);   /* before step 3: nothing left in host mode */
		CHECK(strlen(last(&r)) <= 79);
		if (which == 0) CHECK(strstr(last(&r), "gctl=00002c00"));    /* 0x2400 | bit 11 stuck: the last value read */
		if (which == 1) CHECK(strstr(last(&r), "u2=80000140"));
		CHECK(NWRITES == 6);                                /* asserts and releases, and then it stops: no PRTCAPDIR write */
		CHECK(DELAY_TOTAL <= WUH_RESET_SETTLE_US + (uint64_t)WUH_RESET_POLLS * WUH_POLL_STEP_US);
		check_no_xhci_write();
		for (unsigned i = 0; i < NLOG; i++) CHECK(LOG[i].a - BASE >= 0xc100);   /* no xHCI register touched at all, read or write */
	}
}

static void t_gctl_readback(void)
{
	WUH_CFG c = ok_cfg(); WUH_RESULT r;

	printf("  PRTCAPDIR readback wrong\n");
	fresh();
	FORCE_CLEAR[WUH_DWC3_GCTL / 4] = 3u << 12;              /* the field never takes the value */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL devfault gctl=") && has(&r, " prtcapdir=host-left"));
	CHECK(NWRITES == 7);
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
	CHECK(NWRITES == 7);                                    /* nothing after the host-mode write */
	CHECK(USBSTS_READS == WUH_READY_POLLS);
	check_no_xhci_write();
	for (unsigned i = 0; i < NLOG; i++) if (!LOG[i].w && LOG[i].a - BASE < 0xc100) CHECK(LOG[i].a - BASE == 0 || LOG[i].a - BASE == 0x24);   /* only CAPLENGTH and USBSTS */

	fresh();
	READY_AFTER = 100000; USBSTS_NOTREADY = 1u | (1u << 11);   /* HCH = 1 but CNR stuck */
	WuhRun(&c, &IO, &r);
	CHECK(r.Ok == 0 && has(&r, "FAIL timeout xhci-ready=00000801"));
	CHECK(NWRITES == 7);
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
		CHECK(NWRITES == 7);                                /* no write after the PRTCAPDIR one, and none to USBCMD */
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
		CHECK(NWRITES == 7);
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

int main(void)
{
	t_success();
	t_caplength40();
	t_gsnpsid();
	t_families();
	t_reset_timeout();
	t_gctl_readback();
	t_xhci_ready_timeout();
	t_usbcmd_devfault();
	t_caplength_bad();
	t_ports_cap();
	t_window_bad();
	t_parse();
	t_refusals();
	printf("%d checks, %d failed\n", t_checks, t_fail);
	return t_fail ? 1 : 0;
}
