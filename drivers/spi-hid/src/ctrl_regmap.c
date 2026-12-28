/* SPDX-License-Identifier: MIT */
/*
 * Register map "v1" of the SPI controller (DESIGN-IN-THE-SMALL.md section 1).
 *
 * Source of the offsets, bits and order of operations: Linux drivers/spi/spi-apple.c
 * (torvalds/linux master, verified against the raw Linux spi-apple.c, 2026-12-14, as
 * hardware facts; no code or text copied). The "apple_spi_..." names below are symbols of that
 * file; offsets and bits are its APPLE_SPI_* definitions.
 *
 * The rows come from that driver. On 2026-12-27 our G2 firmware ran them, through the same ctrl.c, on the j293 with a
 * working keyboard: ctrl-init read CFG back, discovery and key reports arrived with no bad CRC
 * [verified: docs/sessions/2026-12-27-marco-01.md; the 13 words read before the first write, re/m3a-spikbd-measurements.md].
 * So the table is usable as a whole, for the sequence ctrl.c performs. Not shown by that run, hence still [hypothesis]
 * and never a condition of success: the two FIFO error bits and the XFER-done bits (only counted), and the real bus rate
 * that divider 15 gives. The "ASM" notes below name where each value was first read.
 */
#include "wsh_ctrl.h"

const wsh_regmap wsh_regmap_v1 = {
    .name = "v1",
    .usable = true,
    .window_len = 0x4000,       /* ASM: ARCHITECTURE.md section 4 [hypothesis] */

    /* offsets: APPLE_SPI_<name>, all ASM */
    .ctrl = 0x000,
    .cfg = 0x004,
    .pin = 0x00c,
    .tx = 0x010,                /* TXDATA */
    .rx = 0x020,                /* RXDATA */
    .clkdiv = 0x030,
    .rx_cnt = 0x034,
    .tx_cnt = 0x04c,
    .fifo_stat = 0x10c,
    .xfer_ie = 0x130,
    .xfer_if = 0x134,
    .fifo_ie = 0x138,
    .fifo_if = 0x13c,
    .shift_cfg = 0x150,
    .pin_cfg = 0x154,
    .dly_pre = 0x160,
    .dly_post = 0x168,

    .ctrl_run = 1u << 0,        /* ASM: CTRL RUN */
    .ctrl_rst_tx = 1u << 2,     /* ASM: CTRL TX_RESET */
    .ctrl_rst_rx = 1u << 3,     /* ASM: CTRL RX_RESET */
    /*
     * ASM: apple_spi_init writes CFG whole: MODE (bits 6:5) = 1, "IRQ", also for its
     * polled transfers; 8-bit words, FIFO threshold 8, CPOL/CPHA/LSB 0, no IE bits.
     * MODE 2 is DMA. No interrupt is enabled in CFG, IE_XFER or IE_FIFO.
     */
    .cfg_value = 1u << 5,
    .cfg_mode_mask = 3u << 5,
    /* ASM: apple_spi_init (override CS off), apple_spi_prep_transfer (8 bits/word) */
    .shift_clear = (1u << 24) | (0x3fu << 16),
    .shift_set = 8u << 16,
    .pincfg_clear = 1u << 9,    /* ASM: apple_spi_init, CS idle value */
    .pincfg_set = 1u << 1,      /* ASM: apple_spi_init, keep CS driven */
    .pin_cs = 1u << 1,          /* ASM: PIN CS, the line level */
    .cs_active_low = true,      /* ASM: apple_spi_set_cs; device polarity [hypothesis] */
    .stat_tx_shift = 8,         /* ASM: FIFOSTAT LEVEL_TX, bits 15:8 */
    .stat_tx_mask = 0xff,
    .stat_rx_shift = 24,        /* ASM: FIFOSTAT LEVEL_RX, bits 31:24 */
    .stat_rx_mask = 0xff,
    .if_rx_underrun = 1u << 16, /* ASM: IF_FIFO RXUNDERRUN */
    .if_tx_overflow = 1u << 17, /* ASM: IF_FIFO TXOVERFLOW */
    .if_xfer_done = (1u << 0) | (1u << 1), /* ASM: IF_XFER RXCOMPLETE, TXCOMPLETE */
    .fifo_depth = 16,           /* ASM: the driver's FIFO depth constant */
    .clkdiv_min = 1,            /* ASM: apple_spi_prep_transfer sets no other minimum */
    .clkdiv_max = 0x7ff,        /* ASM: CLKDIV bits 10:0 */
    .tx_idle = 0,               /* ASM: wire idle byte [hypothesis] */

    /* RXDATA is the only known read with a side effect (H-11); no second one */
    .pop_regs = { 0x020, WSH_REG_UNKNOWN },
};
