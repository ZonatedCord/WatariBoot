/* SPDX-License-Identifier: MIT */
/*
 * Watari EL2 - SPI windows of the internal keyboard (watari-spi-kbd, task K-5). Pure code, host-tested
 * (tests/test_spi_windows.c).
 *
 * What the layer does for the keyboard, and nothing more: with `wel2.spi=probe|poll|irq` it maps the SPI3 controller window
 * and the pin-controller windows into the guest's stage 2 as Device memory, read-only or read/write by role, and describes
 * them in the guest FDT (node /watari-spi-kbd@<spi3 base>). No trap, no emulation, no PMGR, SIO, DART or DMA window in any
 * mode. A guest write that the mode does not allow is a stage-2 permission fault: the layer halts with its fatal dump.
 *
 * Modes (docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md 2.5): off (default), probe (gate G1b), poll (gate G2),
 * irq (gate G5). This build has NO interrupt route: el2/vgic/intr_map.c has no row for AIC 617 or the pin-controller group
 * line (their trigger is not measured, TASKS K-20), so both stay denied in every mode and watari,gsiv is empty.
 *
 * Boot arguments (all scanned over the whole string, whatever their position):
 *   wel2.spi=off|probe|poll|irq   default off
 *   wel2.spi.gate=G1b|G2|G5       required: probe needs G1b, poll G2, irq G5 (exactly that one)
 *   wel2.spi.powered=<hex mask>   set by the loader after its PMGR power check; REQUIRED for every mode but off.
 *                                 bit 0 = spi3, bit 1 = sio AND sio_cpu, bit 2 = spi_p, bit 3 = pinctrl.
 *                                 poll and irq need 0xf; probe maps only the windows whose bits are all set.
 *   wel2.spi.layout=<hex>         optional: the keyboard layout code the loader copied from the ADT
 */
#ifndef WEL2_SPI_H
#define WEL2_SPI_H

#include <stdbool.h>
#include <stdint.h>

struct wel2_pt;

enum wel2_spi_mode { WEL2_SPI_OFF = 0, WEL2_SPI_PROBE = 1, WEL2_SPI_POLL = 2, WEL2_SPI_IRQ = 3 };
enum wel2_spi_gate { WEL2_SPI_GATE_NONE = 0, WEL2_SPI_GATE_G1B = 1, WEL2_SPI_GATE_G2 = 2, WEL2_SPI_GATE_G5 = 3 };

#define WEL2_SPI_P_SPI3       0x1u
#define WEL2_SPI_P_SIO        0x2u     /* sio AND sio_cpu */
#define WEL2_SPI_P_SPI_P      0x4u
#define WEL2_SPI_P_PINCTRL    0x8u
#define WEL2_SPI_POWERED_ALL  0xfu
#define WEL2_SPI_NWIN         3u       /* spi3, pinctrl_ap, pinctrl_nub */

/* The two pins of the keyboard, roles as the Asahi device tree assigns them [verified: re/m3b-inherited-state.md 5.4 and
 * line 100]. [hypothesis H-5: the roles may be swapped; G1 decides, and then only these values and the wr_poll / wr_irq
 * fields of the window table change.] */
#define WEL2_SPI_PIN_ENABLE       195u
#define WEL2_SPI_PIN_ENABLE_CTL   "pinctrl_ap"
#define WEL2_SPI_PIN_READY        13u
#define WEL2_SPI_PIN_READY_CTL    "pinctrl_nub"
#define WEL2_SPI_REGMAP           "v1"

struct wel2_spi_win {
	const char *name;                  /* also the reg-names entry of the FDT node */
	uint64_t base;                     /* physical address, 16 KB aligned; 0 = not known yet (never mapped) */
	uint64_t size;                     /* multiple of 16 KB */
	uint32_t need;                     /* wel2.spi.powered bits that must ALL be set before the window is mapped */
	bool wr_poll, wr_irq;              /* read/write in mode poll / irq; read-only otherwise, probe is always read-only */
};

struct wel2_spi_cfg {
	enum wel2_spi_mode mode;
	enum wel2_spi_gate gate;
	uint32_t powered;
	bool have_powered;
	uint32_t layout;
	bool have_layout;
};

struct wel2_gfdt_spi_win {
	const char *name;
	uint64_t base, size;
};

/* The /watari-spi-kbd node of the guest FDT. nwin == 0 (the zeroed default) means "no node": guest_fdt_build then produces
 * the byte-identical blob it produced before this member existed. */
struct wel2_gfdt_spi {
	unsigned nwin;
	struct wel2_gfdt_spi_win win[WEL2_SPI_NWIN];
	const char *mode;                  /* "probe", "poll", "irq" */
	uint32_t powered;
	bool have_layout;
	uint32_t layout;
	uint32_t pin_enable, pin_ready;
	const char *ctl_enable, *ctl_ready;   /* the controller (reg-names entry) each pin is on */
	const char *regmap;                /* name of the register-map table of the libraries */
	/* watari,gsiv is emitted EMPTY: this build routes no interrupt. */
};

/* Scan the whole boot-argument string for wel2.spi*, fill *cfg (zeroed first). Returns NULL, or a static message for a FATAL
 * stop (never guess): bad value, repeated or unknown option, a mode without exactly its gate, powered missing (or, for poll
 * and irq, not 0xf), powered bits outside 0xf, gate/powered/layout without a mode other than off. A NULL cmdline is "". */
const char *spi_windows_parse(const char *cmdline, struct wel2_spi_cfg *cfg);

/* The window table row i < WEL2_SPI_NWIN, or NULL. */
const struct wel2_spi_win *spi_windows_table(unsigned i);

/* The rows of tab[0..n) that are mapped for cfg: address known and every `need` bit set. out[] has capacity
 * WEL2_SPI_NWIN (n <= WEL2_SPI_NWIN); returns how many (0 for mode off). */
unsigned spi_windows_select_rows(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab, unsigned n,
				 const struct wel2_spi_win *out[WEL2_SPI_NWIN]);
unsigned spi_windows_select(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *out[WEL2_SPI_NWIN]);

/* True when window w is mapped read/write for cfg (role and mode); everything else is read-only. */
bool spi_windows_is_rw(const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *w);

/* Map the selected windows into the guest stage 2. Mode off maps nothing and does not touch pt. Returns 0 or a negative
 * WEL2_SPI_E_*; *used_before / *used_after (may be NULL) are the pool counters around the call. */
#define WEL2_SPI_E_ALIGN    (-1)      /* a window is not 16 KB aligned (table bug) */
#define WEL2_SPI_E_MAP      (-2)      /* refused: inside guest RAM, beyond the IPA range, ... */
#define WEL2_SPI_E_POOL     (-3)      /* the stage-2 table pool is exhausted */
#define WEL2_SPI_E_MODE     (-4)      /* a mode without its gate or power mask reached the mapper (parser bug) */
#define WEL2_SPI_E_NONE     (-5)      /* no window left: every block unpowered or unknown */
#define WEL2_SPI_E_UNKNOWN  (-6)      /* the mode needs to WRITE a window whose address is not known yet */
int spi_windows_map(struct wel2_pt *pt, const struct wel2_spi_cfg *cfg, unsigned *used_before, unsigned *used_after);
/* The same over a caller's table (host tests: the rows G1 will fill). */
int spi_windows_map_rows(struct wel2_pt *pt, const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab, unsigned n,
			 unsigned *used_before, unsigned *used_after);

/* Fill the SPI part of the guest-FDT input from the same rows as the mapping. Mode off or no selected window: *out is
 * zeroed (no node). 0, or -1 on a bad argument. */
int spi_windows_gfdt_fill(struct wel2_gfdt_spi *out, const struct wel2_spi_cfg *cfg);
int spi_windows_gfdt_fill_rows(struct wel2_gfdt_spi *out, const struct wel2_spi_cfg *cfg, const struct wel2_spi_win *tab,
			       unsigned n);

const char *spi_windows_mode_name(enum wel2_spi_mode m);

#endif
