/* SPDX-License-Identifier: MIT */
/*
 * Register map "v1" of the SPI controller (DESIGN-IN-THE-SMALL.md section 1).
 *
 * Every row is ASM. DESIGN-STATUS.md H-1 names the registers but gives no offset and
 * no bit position, and no document of this repository does either
 * [verified: re/m3b-inherited-state.md section 5.4, "register map is not documented
 * publicly"]. So no number is invented: offsets are WSH_REG_UNKNOWN and masks are 0,
 * which wsh_ctrl_init and wsh_ctrl_peek refuse. A row gets a value, and usable
 * becomes true, only by a commit that cites the measurement or the source.
 */
#include "wsh_ctrl.h"

const wsh_regmap wsh_regmap_v1 = {
    .name = "v1",
    .usable = false,
    .window_len = 0x4000,       /* ASM: ARCHITECTURE.md section 4 [hypothesis] */

    .ctrl = WSH_REG_UNKNOWN,      /* ASM */
    .cfg = WSH_REG_UNKNOWN,       /* ASM */
    .pin = WSH_REG_UNKNOWN,       /* ASM */
    .tx = WSH_REG_UNKNOWN,        /* ASM */
    .rx = WSH_REG_UNKNOWN,        /* ASM */
    .clkdiv = WSH_REG_UNKNOWN,    /* ASM */
    .rx_cnt = WSH_REG_UNKNOWN,    /* ASM */
    .tx_cnt = WSH_REG_UNKNOWN,    /* ASM */
    .fifo_stat = WSH_REG_UNKNOWN, /* ASM */
    .xfer_ie = WSH_REG_UNKNOWN,   /* ASM */
    .xfer_if = WSH_REG_UNKNOWN,   /* ASM */
    .fifo_ie = WSH_REG_UNKNOWN,   /* ASM */
    .fifo_if = WSH_REG_UNKNOWN,   /* ASM */
    .shift_cfg = WSH_REG_UNKNOWN, /* ASM */
    .pin_cfg = WSH_REG_UNKNOWN,   /* ASM */
    .dly_pre = WSH_REG_UNKNOWN,   /* ASM */
    .dly_post = WSH_REG_UNKNOWN,  /* ASM */

    /* Bit positions and limits: ASM, unknown. */
    .ctrl_run = 0,
    .ctrl_rst_tx = 0,
    .ctrl_rst_rx = 0,
    .cfg_mode_mask = 0,
    .cfg_set = 0,
    .pin_cs = 0,
    .cs_active_low = true,      /* ASM [hypothesis] */
    .stat_tx_shift = 0,
    .stat_tx_mask = 0,
    .stat_rx_shift = 0,
    .stat_rx_mask = 0,
    .if_rx_overflow = 0,
    .if_tx_underrun = 0,
    .fifo_depth = 16,           /* ASM: DESIGN-STATUS.md H-1 [hypothesis] */
    .clkdiv_min = 0,
    .clkdiv_max = 0,
    .tx_idle = 0,               /* ASM [hypothesis] */

    .pop_regs = { WSH_REG_UNKNOWN, WSH_REG_UNKNOWN }, /* ASM: the data ports (H-11) */
};
