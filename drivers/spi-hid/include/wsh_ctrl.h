/* SPDX-License-Identifier: MIT */
/*
 * spihid-ctrl: programmed-I/O engine of the SPI controller, register map as data.
 * Design: docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md sections 1, 2.1, 5.
 *
 * Nothing here is measured. The controller behaviour the engine relies on (32-bit
 * registers, byte FIFO, software chip select, PIO only) is H-1, H-7 and H-11 of
 * DESIGN-STATUS.md [hypothesis on this machine]; the source of the rows is named in
 * src/ctrl_regmap.c.
 */
#ifndef WSH_CTRL_H
#define WSH_CTRL_H

#include "wsh_common.h"

/* Offset of a row for which no value is known. Never accessed. */
#define WSH_REG_UNKNOWN 0xffffffffu

typedef struct wsh_regmap {
    const char *name;       /* "v1"; named by the FDT property watari,regmap */
    bool        usable;     /* false while the table has not run on the machine: writes refused */
    uint32_t    window_len; /* every offset must be below this */

    /* Register offsets, relative to the window (H-1 names). */
    uint32_t ctrl, cfg, pin, tx, rx, clkdiv, rx_cnt, tx_cnt, fifo_stat;
    uint32_t xfer_ie, xfer_if, fifo_ie, fifo_if, shift_cfg, pin_cfg, dly_pre, dly_post;

    /* Bit positions and limits. */
    uint32_t ctrl_run;                   /* ctrl: shift while set */
    uint32_t ctrl_rst_tx, ctrl_rst_rx;   /* ctrl: flush a FIFO, self-clearing */
    uint32_t cfg_value;                  /* cfg: written whole; its mode field is non-DMA (v1: 1 'IRQ', every interrupt enable 0) */
    uint32_t cfg_mode_mask;              /* cfg: mode field, read back against cfg_value */
    uint32_t shift_clear, shift_set;     /* shift_cfg: bits changed at init */
    uint32_t pincfg_clear, pincfg_set;   /* pin_cfg: bits changed at init */
    uint32_t pin_cs;                     /* pin: chip select level bit */
    bool     cs_active_low;
    uint32_t stat_tx_shift, stat_tx_mask; /* fifo_stat: TX fill level */
    uint32_t stat_rx_shift, stat_rx_mask; /* fifo_stat: RX fill level */
    uint32_t if_rx_underrun, if_tx_overflow; /* fifo_if: error flags, write 1 to clear */
    uint32_t if_xfer_done;               /* xfer_if: all of them end a transfer, W1C */
    uint32_t fifo_depth;                 /* entries, one byte each */
    uint32_t clkdiv_min, clkdiv_max;     /* bus = reference / divider */
    uint8_t  tx_idle;                    /* byte sent when tx is null */

    uint32_t pop_regs[2];   /* a read may consume a byte: never read by a probe (H-11) */
} wsh_regmap;

/* The first table, usable since the G2 run of 2026-12-27 (src/ctrl_regmap.c). */
extern const wsh_regmap wsh_regmap_v1;

/* Caller-owned storage. The members are private to the library. */
typedef struct wsh_ctrl {
    wsh_io            io;
    const wsh_regmap *rm;
    uint32_t          magic;
    /* Measurements since init, never a failure by themselves. */
    uint32_t          n_xfer;       /* transfers started */
    uint32_t          n_no_done;    /* completed by byte counts without the XFER flags */
    uint32_t          n_fifo_err;   /* transfers during which underrun or overflow was flagged */
    uint32_t          fifo_flags;   /* every such flag bit seen */
} wsh_ctrl;

#define WSH_CTRL_SIZE ((uint32_t)sizeof(wsh_ctrl))

/*
 * Releases chip select, then puts the controller in PIO mode with FIFOs reset and its
 * interrupt enables at zero.
 * Writes, so it needs rm->usable (WSH_E_REGMAP) and mode >= poll (WSH_E_NOTREADY).
 * The divider is rounded up: the bus never exceeds bus_hz. *rm must outlive *c.
 */
wsh_err wsh_ctrl_init(wsh_ctrl *c, const wsh_io *io, const wsh_regmap *rm,
                      uint32_t ref_clk_hz, uint32_t bus_hz, enum wsh_mode mode);

wsh_err wsh_ctrl_cs(wsh_ctrl *c, bool active);

/*
 * Moves len bytes in both directions; it ends when all len bytes are received (so all were sent). The XFER flags and the FIFO
 * error flags are only counted (wsh_ctrl above): a lost byte ends in the timeout. tx null sends rm->tx_idle, rx null discards.
 * On error the FIFOs are reset and chip select is not touched.
 */
wsh_err wsh_ctrl_xfer(wsh_ctrl *c, const uint8_t *tx, uint8_t *rx, uint32_t len,
                      uint32_t timeout_us);

/*
 * One read of a listed register that does not pop a FIFO (probe use).
 * mode off: refused. Table not usable: allowed only in mode probe.
 */
wsh_err wsh_ctrl_peek(const wsh_io *io, const wsh_regmap *rm, uint32_t off,
                      enum wsh_mode mode, uint32_t *val);

#endif
