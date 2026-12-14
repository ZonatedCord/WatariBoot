/* SPDX-License-Identifier: MIT */
/*
 * Pin map v1. EVERY ROW IS ASM: placeholders written for this project so that
 * the code and its tests have a table to read. No row comes from a
 * specification, a measurement or another project's source
 * [hypothesis H-5, DESIGN-STATUS.md]. `usable` stays false, so no write can
 * use these values. A row turns HW when a measurement confirms it, and `usable`
 * becomes true only in a commit that cites that measurement.
 */
#include "wsh_pin.h"

const wsh_pinmap wsh_pinmap_v1 = {
    /* Filled by the caller from the FDT node. */
    .allowed_pins = 0,
    .n_allowed = 0,
    .win_len = 0,
    .mode = WSH_MODE_OFF,

    .usable = false,

    .base_off = 0x0,          /* ASM: per-pin registers start at the window base */
    .stride = 4,              /* ASM: one 32-bit register per pin (R-6) */
    .out_bit = 0,             /* ASM, unsettled */
    .in_bit = 0,              /* ASM, unsettled: graded at G1b against a known level */
    .out_cfg_mask = 0,        /* ASM, unsettled: whether driving needs a direction field */
    .out_cfg_val = 0,
    .irq_mode_shift = 4,      /* ASM, unsettled */
    .irq_mode_mask = 0xf,     /* ASM, unsettled */
    .irq_off_code = 0,        /* ASM, unsettled */
    .trig_code = {            /* ASM, unsettled */
        [WSH_TRIG_LEVEL_HIGH] = 1,
        [WSH_TRIG_LEVEL_LOW] = 2,
        [WSH_TRIG_EDGE_RISING] = 3,
        [WSH_TRIG_EDGE_FALLING] = 4,
    },
    .irq_ack_mask = 0,        /* unknown, possibly not in this register: ack refused */
    .settle_us = 10,          /* ASM */
};
