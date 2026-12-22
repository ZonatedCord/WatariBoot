/* SPDX-License-Identifier: MIT */
/* Fixture ADT ranges of the internal NVMe path of the t8103 (M1), for the watari-usb overlap test (G5-ARCHITECTURE, task U-35):
 * no USB window the layer can map may touch them (the guest must never reach the internal storage through a USB window).
 * Values: tools/m3a/ehw2.py (ANS ASC /arm-io/ans reg 0, ANS NVMe /arm-io/ans reg 3, SART /arm-io/sart-ans reg 0), the same ones
 * tools/m3a/test_ehw2.py uses as its fixture ADT. They are cross-checked in the Asahi Linux t8103 device tree (read as hardware facts,
 * not copied): nvme 0x2_7bcc_0000, sart 0x2_7bc5_0000, ans mailbox 0x2_7740_0000. Sizes: ASC 0x4000 and SART 0x10000 as in the
 * ehw2 fixture [verified: test_ehw2.py]; NVMe 0x40000 [verified: test_ehw2.py]. The Linux cross-check itself was not re-read in this
 * task [hypothesis]. */
#ifndef FX_T8103_ADT_H
#define FX_T8103_ADT_H

#include <stdbool.h>
#include <stdint.h>
#include "wel2_usb.h"

struct fx_adt_range { const char *name; uint64_t base, size; };

static const struct fx_adt_range FX_T8103_ANS_SART[] = {
	{ "ans-asc",  0x277400000ULL, 0x4000 },
	{ "ans-nvme", 0x27bcc0000ULL, 0x40000 },
	{ "sart-ans", 0x27bc50000ULL, 0x10000 },
};
#define FX_T8103_N (sizeof(FX_T8103_ANS_SART) / sizeof(FX_T8103_ANS_SART[0]))

static inline bool fx_overlap(uint64_t b1, uint64_t s1, uint64_t b2, uint64_t s2)
{
	return b1 < b2 + s2 && b2 < b1 + s1;
}

/* True when [base,size) overlaps any fixture range. */
static inline bool fx_hits_ans_sart(uint64_t base, uint64_t size)
{
	for (unsigned i = 0; i < FX_T8103_N; i++)
		if (fx_overlap(base, size, FX_T8103_ANS_SART[i].base, FX_T8103_ANS_SART[i].size))
			return true;
	return false;
}

/* True when any window the layer can map in cfg's mode (selected by powered mask) hits the fixture. */
static inline bool fx_cfg_hits(const struct wel2_usb_cfg *c)
{
	const struct wel2_usb_win *sel[WEL2_USB_NWIN];
	unsigned n = usb_windows_select(c, sel);

	for (unsigned i = 0; i < n; i++)
		if (fx_hits_ans_sart(sel[i]->base, sel[i]->size))
			return true;
	return false;
}
#endif
