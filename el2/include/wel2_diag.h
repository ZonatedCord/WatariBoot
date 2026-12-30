/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - photo diagnostics (INTERFACES 7.6): the PSCI record and the interrupt activity summary, and the text of
 * the two panel rows that show them. Pure logic, no hardware access: host-tested (tests/test_diag.c).
 *
 * Why: on the real M1 the only evidence is a photo of the screen (no serial, no surviving RAM log). A refused PSCI call
 * and the interrupt traffic are the two suspects of the INTERNAL_POWER_ERROR (0xA0) stop, so both are kept in a few
 * counters and shown on the panel next to the catch rows.
 *
 * The record is updated under the big lock (psci_handle runs inside el2_exception). Nothing here allocates.
 */
#ifndef WEL2_DIAG_H
#define WEL2_DIAG_H

#include <stdbool.h>
#include <stdint.h>

#define WEL2_DIAG_LINE_MAX    96u    /* a row, including the NUL (= WEL2_FB_CATCH_LEN) */
#define WEL2_DIAG_REFUSED_LOG 16u    /* the first refused calls that also get a console line */
#define WEL2_PSCI_FEATURES_FID 0x8400000Au

struct wel2_psci_call {
	uint32_t fid;
	uint64_t x1, x2;
	int64_t ret;
	uint32_t cpu;
	uint32_t done;               /* 0: the call has not returned (CPU_OFF, SYSTEM_OFF, SYSTEM_RESET, or the layer stopped inside it) */
};

struct wel2_psci_rec {
	uint32_t calls;              /* every guest PSCI call (entered) */
	uint32_t ok;                 /* returned >= 0 */
	uint32_t refused;            /* returned < 0, PSCI_FEATURES probes that answered NOT_SUPPORTED excluded */
	uint32_t feat_ns;            /* PSCI_FEATURES probes that answered NOT_SUPPORTED (counted apart: they would hide a refused CPU_ON) */
	uint32_t feat_last;          /* the feature id of the last such probe (x1) */
	uint32_t logged;             /* refused lines handed out so far */
	uint32_t bad_valid;
	struct wel2_psci_call last;  /* the last call, whatever it returned */
	struct wel2_psci_call bad;   /* the last refused call */
};

/* The call enters: counted, and kept as the last one (not yet returned). */
void wel2_psci_enter(struct wel2_psci_rec *r, uint32_t cpu, uint32_t fid, uint64_t x1, uint64_t x2);
/* The call returned `ret`. Returns true when a console line should be printed for it (a refused call among the first
 * WEL2_DIAG_REFUSED_LOG). */
bool wel2_psci_leave(struct wel2_psci_rec *r, int64_t ret);
/* "Watari EL2: PSCI refused fid=<hex> x1=<hex> x2=<hex> ret=<dec> cpu=<n>" (no newline); returns the length. */
unsigned wel2_psci_format_refused(char *buf, unsigned cap, const struct wel2_psci_call *c);
/* The panel row: "PSCI N=<calls> REF=<refused> FNS=<features ns> BAD=<fid>/<x1>=<ret>@<cpu> LAST=<fid>/<x1>=<ret>@<cpu>"
 * (BAD=- when none, ret "?" for a call that never returned). */
unsigned wel2_psci_format_row(char *buf, unsigned cap, const struct wel2_psci_rec *r);

/* Interrupt activity, summed over the cores at print time from counters that already exist. */
struct wel2_intr_sum {
	uint64_t vtimer;             /* guest virtual timer PPI 27 taken at EL2 */
	uint64_t ptimer;             /* guest physical timer PPI 30 (M1 FIQ path; 0 on QEMU) */
	uint64_t sgi;                /* ICC_SGI*R writes by the guest */
	uint64_t inject;             /* virtual interrupts put in a list register */
	uint64_t evict;              /* list-register evictions (a higher priority interrupt arrived with all LRs valid) */
	uint64_t underflow;          /* underflow maintenance events: the LRs ran dry while more were queued (refill) */
	uint64_t maint;              /* all maintenance events */
	uint64_t spurious;           /* M1: FIQs with no source found */
	uint64_t unexpected;         /* physical interrupts nobody expected (INTID, AIC IPI / bad) */
	uint64_t device;             /* AIC device interrupts taken (F-60): on the M1 with USB, the xHCI is the only source Windows enables */
};
/* "IRQ DV=<n> TV=<n> TP=<n> SGI=<n> INJ=<n> EV=<n> UF=<n> MT=<n> SP=<n> UX=<n>"; returns the length. */
unsigned wel2_intr_format_row(char *buf, unsigned cap, const struct wel2_intr_sum *s);

#endif
