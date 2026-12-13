/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - layer canary (watari-usb task U-22, ADR draft-usb-bypass-isolation.md items 2 and 5).
 * Pure code, host-tested (tests/test_canary.c). The hardware glue (the counter, the lock, the band) is boot/canary_hw.c.
 *
 * Why: with wel2.usb=dma a stray DMA write could land in the layer. The canary does not prevent it, it SEES it: a CRC32 of memory
 * that must never change after boot (the layer's text, rodata and the stage-2 tables) is taken at boot and re-checked from then
 * on; a mismatch is shown on the panel as "LAYER CRC BAD <region>" (sticky) and the layer carries on (detection only, no halt).
 * Built in always, OFF unless wel2.canary=1.
 *
 * Boot arguments (scanned over the whole string):
 *   wel2.canary=1|0         default 0 (off). Any other value, or a repeat, is a FATAL stop like the other bad options.
 *   wel2.canary.test=flip   bench only (build with WEL2_CANARY_TEST): flip one rodata byte about 3 s after the first check
 *                           so the band shows LAYER CRC BAD. REFUSED (fatal) in a normal build; needs wel2.canary=1.
 *
 * Checking is incremental: one chunk of at most WEL2_CANARY_CHUNK bytes per slice, one slice per WEL2_CANARY_PERIOD_MS (so a
 * slice is bounded whatever the image size); a full pass over every region takes ceil(total / chunk) slices.
 * Polling runs at the end of guest exits (like the framebuffer shadow), so an idle core parked in WFI may delay a slice; timer FIQs/IRQs
 * keep it near 1 s in practice [hypothesis].
 * DMA coherence: whether the M1's USB DART/DWC3 DMA is cache-coherent with the cores is [hypothesis] (watari-usb Q-4, _CCA). A
 * non-coherent stray write lands in DRAM behind a stale cache line, so the hardware glue runs DC CIVAC over each slice (cache lines
 * of CTR_EL0.DminLine) and DSB ISH before the CRC: the CRC then reads what is really in memory. The boot CRC is taken without it.
 * CRC-32 (ISO 3309 / IEEE 802.3, reflected, poly 0xEDB88320, init and final xor 0xFFFFFFFF), written from the public definition.
 */
#ifndef WEL2_CANARY_H
#define WEL2_CANARY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WEL2_CANARY_MAXREG    4u
#define WEL2_CANARY_CHUNK     65536u    /* bytes checked per slice */
#define WEL2_CANARY_PERIOD_MS 1000u     /* one slice per second */
#define WEL2_CANARY_NAME_MAX  8u

struct wel2_canary_region {
	const char *name;                   /* "TEXT", "RODATA", "S2" (shown on the band) */
	const uint8_t *base;
	uint32_t len;
};

struct wel2_canary {
	struct wel2_canary_region reg[WEL2_CANARY_MAXREG];
	uint32_t ref[WEL2_CANARY_MAXREG];   /* the CRC of each region at boot */
	unsigned n;
	uint32_t chunk;
	unsigned cur;                       /* region being checked */
	uint32_t off;                       /* bytes of it already checked in this pass */
	uint32_t run;                       /* running CRC state of the region (pre-inverted form) */
	uint32_t bad_mask;                  /* bit i = region i changed (sticky) */
	uint32_t passes;                    /* complete passes over every region */
	uint32_t slices;
	uint64_t total;                     /* bytes in all regions */
};

struct wel2_canary_cfg {
	bool on;
	bool test_flip;                     /* wel2.canary.test=flip (only parsed when allow_test) */
};

/* Standard CRC-32; wel2_crc32_update continues a running state: crc = wel2_crc32_update(0xFFFFFFFF, ...) ... ^ 0xFFFFFFFF. */
uint32_t wel2_crc32_update(uint32_t state, const void *buf, size_t n);
uint32_t wel2_crc32(const void *buf, size_t n);

/* Take the boot CRC of every region (0 < n <= MAXREG, regions not overlapping is the caller's duty). chunk 0 = default. */
void wel2_canary_init(struct wel2_canary *c, const struct wel2_canary_region *r, unsigned n, uint32_t chunk);
/* The bytes the NEXT slice will read (so the caller can clean+invalidate them first); *len 0 when there is nothing to check. */
void wel2_canary_next(const struct wel2_canary *c, const uint8_t **base, uint32_t *len);
/* One slice: check up to `chunk` bytes. Returns the mask of regions that turned bad in THIS call (0 mostly). */
uint32_t wel2_canary_step(struct wel2_canary *c);
/* "LAYER CRC BAD TEXT RODATA" (no newline), "" when nothing is bad; returns the length. */
unsigned wel2_canary_format(char *buf, unsigned cap, const struct wel2_canary *c);

/* Parse the whole boot-argument string. Returns NULL or a static message for a FATAL stop. allow_test = this is a bench build
 * (WEL2_CANARY_TEST): only then is wel2.canary.test=flip accepted. NULL cmdline is "". */
const char *wel2_canary_parse(const char *cmdline, struct wel2_canary_cfg *cfg, bool allow_test);

#endif
