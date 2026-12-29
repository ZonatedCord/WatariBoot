// SPDX-License-Identifier: MIT
// Watari EL2: photo diagnostics, the pure part (include/wel2_diag.h). Written from scratch.

#include "wel2_diag.h"

static void put_s(char *buf, unsigned cap, unsigned *n, const char *s)
{
	while (*s && *n + 1u < cap)
		buf[(*n)++] = *s++;
}

static void put_dec(char *buf, unsigned cap, unsigned *n, uint64_t v)
{
	char t[24];
	unsigned k = 0;

	do {
		t[k++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && k < sizeof(t));
	while (k && *n + 1u < cap)
		buf[(*n)++] = t[--k];
}

static void put_sdec(char *buf, unsigned cap, unsigned *n, int64_t v)
{
	if (v < 0) {
		put_s(buf, cap, n, "-");
		put_dec(buf, cap, n, (uint64_t)0 - (uint64_t)v);
	} else {
		put_dec(buf, cap, n, (uint64_t)v);
	}
}

static void put_hex(char *buf, unsigned cap, unsigned *n, uint64_t v)    // upper case, no prefix, no leading zeros
{
	char t[16];
	unsigned k = 0;

	do {
		t[k++] = "0123456789ABCDEF"[v & 15u];
		v >>= 4;
	} while (v && k < sizeof(t));
	while (k && *n + 1u < cap)
		buf[(*n)++] = t[--k];
}

static void put_call(char *buf, unsigned cap, unsigned *n, const struct wel2_psci_call *c)
{
	put_hex(buf, cap, n, c->fid);
	put_s(buf, cap, n, "/");
	put_hex(buf, cap, n, c->x1);
	put_s(buf, cap, n, "=");
	if (c->done)
		put_sdec(buf, cap, n, c->ret);
	else
		put_s(buf, cap, n, "?");
	put_s(buf, cap, n, "@");
	put_dec(buf, cap, n, c->cpu);
}

void wel2_psci_enter(struct wel2_psci_rec *r, uint32_t cpu, uint32_t fid, uint64_t x1, uint64_t x2)
{
	r->calls++;
	r->last.fid = fid;
	r->last.x1 = x1;
	r->last.x2 = x2;
	r->last.ret = 0;
	r->last.cpu = cpu;
	r->last.done = 0;
}

bool wel2_psci_leave(struct wel2_psci_rec *r, int64_t ret)
{
	r->last.ret = ret;
	r->last.done = 1;
	if (ret >= 0) {
		r->ok++;
		return false;
	}
	if (r->last.fid == WEL2_PSCI_FEATURES_FID && ret == -1) {   // NOT_SUPPORTED answer to a probe: harmless, counted apart
		r->feat_ns++;
		r->feat_last = (uint32_t)r->last.x1;
		return false;
	}
	r->refused++;
	r->bad = r->last;
	r->bad_valid = 1;
	if (r->logged < WEL2_DIAG_REFUSED_LOG) {
		r->logged++;
		return true;
	}
	return false;
}

unsigned wel2_psci_format_refused(char *buf, unsigned cap, const struct wel2_psci_call *c)
{
	unsigned n = 0;

	if (!cap)
		return 0;
	put_s(buf, cap, &n, "Watari EL2: PSCI refused fid=");
	put_hex(buf, cap, &n, c->fid);
	put_s(buf, cap, &n, " x1=");
	put_hex(buf, cap, &n, c->x1);
	put_s(buf, cap, &n, " x2=");
	put_hex(buf, cap, &n, c->x2);
	put_s(buf, cap, &n, " ret=");
	put_sdec(buf, cap, &n, c->ret);
	put_s(buf, cap, &n, " cpu=");
	put_dec(buf, cap, &n, c->cpu);
	buf[n] = 0;
	return n;
}

unsigned wel2_psci_format_row(char *buf, unsigned cap, const struct wel2_psci_rec *r)
{
	unsigned n = 0;

	if (!cap)
		return 0;
	put_s(buf, cap, &n, "PSCI N=");
	put_dec(buf, cap, &n, r->calls);
	put_s(buf, cap, &n, " REF=");
	put_dec(buf, cap, &n, r->refused);
	put_s(buf, cap, &n, " FNS=");
	put_dec(buf, cap, &n, r->feat_ns);
	put_s(buf, cap, &n, " BAD=");
	if (r->bad_valid)
		put_call(buf, cap, &n, &r->bad);
	else
		put_s(buf, cap, &n, "-");
	put_s(buf, cap, &n, " LAST=");
	if (r->calls)
		put_call(buf, cap, &n, &r->last);
	else
		put_s(buf, cap, &n, "-");
	buf[n] = 0;
	return n;
}

unsigned wel2_intr_format_row(char *buf, unsigned cap, const struct wel2_intr_sum *s)
{
	unsigned n = 0;

	if (!cap)
		return 0;
	put_s(buf, cap, &n, "IRQ DV=");
	put_dec(buf, cap, &n, s->device);
	put_s(buf, cap, &n, " TV=");
	put_dec(buf, cap, &n, s->vtimer);
	put_s(buf, cap, &n, " TP=");
	put_dec(buf, cap, &n, s->ptimer);
	put_s(buf, cap, &n, " SGI=");
	put_dec(buf, cap, &n, s->sgi);
	put_s(buf, cap, &n, " INJ=");
	put_dec(buf, cap, &n, s->inject);
	put_s(buf, cap, &n, " EV=");
	put_dec(buf, cap, &n, s->evict);
	put_s(buf, cap, &n, " UF=");
	put_dec(buf, cap, &n, s->underflow);
	put_s(buf, cap, &n, " MT=");
	put_dec(buf, cap, &n, s->maint);
	put_s(buf, cap, &n, " SP=");
	put_dec(buf, cap, &n, s->spurious);
	put_s(buf, cap, &n, " UX=");
	put_dec(buf, cap, &n, s->unexpected);
	buf[n] = 0;
	return n;
}
