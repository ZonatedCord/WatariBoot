/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - USB windows (watari-usb, gate G1b). Pure code, host-tested (tests/test_usb_windows.c).
 *
 * What the layer does for USB at gate G1b, and nothing more: with `wel2.usb=probe` it maps the DWC3 window and the two
 * DART windows of ONE controller into the guest's stage 2 as READ-ONLY Device memory and describes them in the guest FDT
 * (node /watari-usb@<dwc3 base>), so that a guest-side reader can print what the firmware left behind AFTER the hand-over.
 * It never traps or emulates a DWC3, DART or xHCI register, never programs the DART, never touches PMGR/I2C/PHY, and the
 * guest cannot write to the windows (a write is a stage-2 permission fault: the layer halts with its fatal dump).
 *
 * Modes (docs/design/watari-usb/DESIGN-IN-THE-SMALL.md section 2): off (default), probe, host, dma. dma (gate G3) exists only in a
 * G3 TEST BUILD of the layer (compile flag WEL2_USB_G3_TEST, `make -C el2/boot chain-usbg3`); every other build REFUSES it, and
 * refuses the token wel2.usb.gate=G3, at boot. In a test build dma needs BOTH wel2.usb.gate=G3 and wel2.usb.powered=0x7: the DWC3
 * window and both DART windows are then mapped READ/WRITE (provisional DART bypass route, docs/adr/draft-usb-dma-route.md item 7;
 * the controller can then reach ALL RAM, the layer included: docs/adr/draft-usb-bypass-isolation.md). host (gate G2) is accepted ONLY with wel2.usb.gate=G2 and a
 * wel2.usb.powered mask with all three blocks set (0x7): it maps the DWC3 window READ/WRITE Device memory, the two DART windows
 * stay READ-ONLY (a guest write there is the fatal stage-2 permission fault), no PHY window, no xHCI registered by the layer.
 *
 * Boot arguments (all scanned over the whole string, whatever their position):
 *   wel2.usb=off|probe|host|dma   default off
 *   wel2.usb.ctl=0|1              controller, default 0
 *   wel2.usb.powered=<hex mask>   set by the loader after its ADT power check; REQUIRED for every mode but off.
 *                                 bit 0 = usb-drd (DWC3), bit 1 = dart-usb stream 0, bit 2 = dart-usb stream 1.
 *                                 A window whose bit is clear is NOT mapped (a read of an unpowered block can hang the SoC).
 *   wel2.usb.gate=G2|G3           G2 REQUIRED by wel2.usb=host, G3 (test build only) by wel2.usb=dma; refused with every other mode.
 *   wel2.usb.dmatype=coherent|noncoherent   only with wel2.usb=dma; default coherent [hypothesis, TEST-STRATEGY section 8]; it only
 *                                 tells the EDK2 test driver which DMA type to use (watari,dma-type in the guest FDT).
 *
 * G3 ladder test firmware (docs/adr/draft-usb-host-ladder.md), only in a G3 test build, only with wel2.usb=dma, gate G3 and an
 * explicit wel2.usb.ctl=1 (controller 1 is the only one whose PHY may be touched):
 *   wel2.usb.rung=A|B|C|all   which init sequence the firmware runs (watari,rung in the guest FDT); C needs the next token.
 *   wel2.usb.phy=host         adds the USB2 PHY and pipehandler windows of controller 1, READ/WRITE, after the three above
 *                             (reg-names "usb2phy" and "pipe", watari,usb-phy = "host"). Without it they are never mapped.
 *
 * Source of the addresses: re/usb-route.md 1.2 and re/m3b-usb-display-windows.md [verified: ehw2.py table DWC3/DARTS, the
 * bench model patch 0010 uses the same]: DWC3 0x3_8228_0000 / 0x5_0228_0000, DART streams 0x3_82f0_0000, 0x3_82f8_0000 /
 * 0x5_02f0_0000, 0x5_02f8_0000. The DWC3 window is 0x1_0000 (4 granules of 16 KB: the ADT length 0xcd00 plus the Apple vendor
 * block 0x3200 end inside the 4th), each DART window 0x4000 [verified: usb-route 1.2]. The AIC line of the xHCI is 777, which
 * the guest sees as vSPI 809 (watari,gsiv) [verified: el2/vgic/intr_map.c row dwc3_0]; controller 1 is AIC 857, vSPI 889 (row
 * dwc3_1).
 */
#ifndef WEL2_USB_H
#define WEL2_USB_H

#include <stdbool.h>
#include <stdint.h>

struct wel2_pt;

enum wel2_usb_mode { WEL2_USB_OFF = 0, WEL2_USB_PROBE = 1, WEL2_USB_HOST = 2, WEL2_USB_DMA = 3 };

#define WEL2_USB_GSIV        809u      /* guest SPI of the xHCI line of controller 0 (AIC 777) */
#define WEL2_USB_GSIV_CTL1   889u      /* the same for controller 1 (AIC 857) */
#define WEL2_USB_GSIV_OF(ctl) ((ctl) ? WEL2_USB_GSIV_CTL1 : WEL2_USB_GSIV)
#define WEL2_USB_NWIN        3u        /* DWC3, DART stream 0, DART stream 1 */
#define WEL2_USB_POWERED_ALL 0x7u      /* the three blocks above */
#define WEL2_USB_NPHY        2u        /* USB2 PHY and pipehandler of controller 1 (wel2.usb.phy=host) */
#define WEL2_USB_NWIN_MAX    (WEL2_USB_NWIN + WEL2_USB_NPHY)

struct wel2_usb_win {
	const char *name;                  /* "dwc3", "dart0", "dart1" (also the reg-names of the FDT node) */
	uint64_t base;                     /* absolute physical address, 16 KB aligned */
	uint64_t size;                     /* multiple of 16 KB */
	unsigned block;                    /* bit of wel2.usb.powered that gates this window */
};

struct wel2_usb_cfg {
	enum wel2_usb_mode mode;
	unsigned ctl;                      /* 0 or 1 */
	uint32_t powered;                  /* wel2.usb.powered */
	bool have_powered;
	bool gate_g2;                      /* wel2.usb.gate=G2 was given (accepted only with mode host) */
	bool gate_g3;                      /* wel2.usb.gate=G3 was given (test build only, accepted only with mode dma) */
	bool gate_g5;                      /* wel2.usb.gate=G5 was given (test build only, accepted only with mode dma; same windows as G3) */
	bool noncoherent;                  /* wel2.usb.dmatype=noncoherent (mode dma only) */
	const char *rung;                  /* wel2.usb.rung: "A", "B", "C", "all", or NULL (not given) */
	bool phy_host;                     /* wel2.usb.phy=host */
};

/* One window as the guest FDT states it (filled by usb_windows_gfdt_fill). */
struct wel2_gfdt_usb_win {
	const char *name;
	uint64_t base, size;
};

/* The /watari-usb node of the guest FDT. nwin == 0 (the zeroed default) means "no node": guest_fdt_build then produces the
 * byte-identical blob it produced before this member existed (the precedent of the ramdisk and pmlog members). */
struct wel2_gfdt_usb {
	unsigned nwin;
	struct wel2_gfdt_usb_win win[WEL2_USB_NWIN_MAX];
	const char *mode;                  /* "probe", "host" or (test build) "dma" */
	const char *dma_type;              /* mode dma only: "coherent" | "noncoherent" (watari,dma-type; route "bypass"); else NULL */
	uint32_t ctl;
	uint32_t gsiv;                     /* WEL2_USB_GSIV_OF(ctl) */
	uint32_t powered;                  /* the mask the loader found powered */
	const char *rung;                  /* watari,rung, or NULL (no property) */
	const char *phy;                   /* watari,usb-phy ("host") with the two PHY windows, or NULL */
};

/* Scan the whole boot-argument string (tokens separated by spaces) for wel2.usb*, fill *cfg (zeroed first).
 * Returns NULL, or a static message for a FATAL stop (never guess): a bad value, a repeated option, wel2.usb=dma outside a G3 test
 * build (or without wel2.usb.gate=G3 and powered 0x7 inside one), wel2.usb=host without wel2.usb.gate=G2 or with a powered mask other than 0x7, wel2.usb.gate= with a mode
 * other than host or with a value other than G2, a mode other than off without wel2.usb.powered=, wel2.usb.ctl or .powered
 * without a mode other than off, a powered mask with bits outside WEL2_USB_POWERED_ALL. A NULL cmdline is "". "" is off. */
const char *usb_windows_parse(const char *cmdline, struct wel2_usb_cfg *cfg);

/* The window table row for (ctl, i), i < WEL2_USB_NWIN; NULL when ctl > 1 or i out of range. */
const struct wel2_usb_win *usb_windows_table(unsigned ctl, unsigned i);

/* The USB2 PHY / pipehandler row i < WEL2_USB_NPHY (controller 1 only); NULL when out of range. */
const struct wel2_usb_win *usb_windows_phy_table(unsigned i);

/* The windows of cfg that are mapped: those whose block bit is set in cfg->powered, then the two PHY windows when the G3 test
 * build's ladder asked for them. out[0..n) gets the row pointers (capacity WEL2_USB_NWIN_MAX); returns n (0 for mode off). */
unsigned usb_windows_select(const struct wel2_usb_cfg *cfg, const struct wel2_usb_win *out[WEL2_USB_NWIN_MAX]);

/* Map the selected windows into the guest stage 2 (wel2_s2_map_dev_ro; in mode host the DWC3 window, block 0, goes through
 * wel2_s2_map_dev_rw and the DARTs stay read-only). Mode off maps nothing and does not touch pt. Returns 0,
 * or a negative WEL2_USB_E_*; *used_before / *used_after (may be NULL) are the pool counters around the call. */
#define WEL2_USB_E_ALIGN   (-1)      /* a window is not 16 KB aligned (table bug) */
#define WEL2_USB_E_MAP     (-2)      /* wel2_s2_map_dev_ro refused: inside RAM, beyond the IPA range, ... */
#define WEL2_USB_E_POOL    (-3)      /* the stage-2 table pool is exhausted */
#define WEL2_USB_E_MODE    (-4)      /* dma, or host without its gate, reached the mapper (parser bug): refused */
#define WEL2_USB_E_NONE    (-5)      /* mode probe but every block is unpowered: nothing to map */
int usb_windows_map(struct wel2_pt *pt, const struct wel2_usb_cfg *cfg, unsigned *used_before, unsigned *used_after);

/* Fill the USB part of the guest-FDT input from cfg (the same table rows as the mapping: one source of truth). Mode off or no
 * selected window: *out is zeroed (nwin = 0, no node). 0, or -1 on a bad argument. */
int usb_windows_gfdt_fill(struct wel2_gfdt_usb *out, const struct wel2_usb_cfg *cfg);

/* True when window w is mapped read/write for cfg: mode host and the DWC3 block, or (G3 test build) mode dma with gate G3, every
 * block. Everything else is read-only. */
bool usb_windows_is_rw(const struct wel2_usb_cfg *cfg, const struct wel2_usb_win *w);

const char *usb_windows_mode_name(enum wel2_usb_mode m);

/* True only in a layer built with WEL2_USB_G3_TEST. usb_windows_g3_marker() is the string such a binary carries (the loader looks
 * for it in the layer image before it sends wel2.usb=dma); NULL in every other build. */
bool usb_windows_g3_build(void);
const char *usb_windows_g3_marker(void);

#endif
