/* SPDX-License-Identifier: MIT */
/*
 * Pin map v1. Source of the layout, read as hardware facts, nothing copied: Linux
 * drivers/pinctrl/pinctrl-apple-gpio.c; the symbol is named on each row. Which controller owns a pin is not in it.
 *
 * HW rows are the ones our own G2 firmware used on the j293 on 2026-12-27 with a working keyboard: per-pin register at
 * 4 * pin, output through out_bit/out_cfg (the enable pulse on pin 195 of pinctrl_ap, level 0 at hand-over), input through
 * in_bit (the ready line, pin 13 of pinctrl_nub, active low), and the function select of SPI3 pins 46-49
 * [verified: docs/sessions/2026-12-27-marco-01.md, re/m3a-spikbd-measurements.md]. So `usable` is true.
 *
 * The interrupt rows are still ASM: nothing on the machine has exercised them, so `irq_usable` stays false and
 * wsh_pin_irq_* refuse. It becomes true only in a commit that cites the measurement (gate G5).
 */
#include "wsh_pin.h"

const wsh_pinmap wsh_pinmap_v1 = {
    /* Filled by the caller from the FDT node. */
    .allowed_pins = 0,
    .n_allowed = 0,
    .win_len = 0,
    .mode = WSH_MODE_OFF,

    .usable = true,
    .irq_usable = false,

    .base_off = 0x0,          /* HW: REG_GPIO(x) = 4 * pin */
    .stride = 4,              /* HW: REG_GPIO */
    .out_bit = 0,             /* HW: REG_GPIOx_DATA */
    /* HW: REG_GPIOx_DATA. apple_gpio_get reads it without changing the pin;
     * apple_gpio_direction_input also sets input enable, b9
     * (REG_GPIOx_INPUT_ENABLE). Whether the level is valid with b9 clear is
     * [hypothesis]: only wsh_pin_irq_enable writes it. */
    .in_bit = 0,
    /* HW: apple_gpio_direction_output drives with REG_GPIOx_MODE (b3:1) =
     * REG_GPIOx_OUT (1) and REG_GPIOx_PERIPH (b6:5) = 0, the GPIO function. */
    .out_cfg_mask = 0x6e,
    .out_cfg_val = 0x02,
    .irq_mode_shift = 1,      /* ASM: REG_GPIOx_MODE */
    .irq_mode_mask = 0x7,     /* ASM: REG_GPIOx_MODE */
    .irq_off_code = 7,        /* ASM: REG_GPIOx_IN_IRQ_OFF, apple_gpio_irq_mask */
    .trig_code = {
        [WSH_TRIG_LEVEL_HIGH] = 2,    /* ASM: REG_GPIOx_IN_IRQ_HI */
        [WSH_TRIG_LEVEL_LOW] = 3,     /* ASM: REG_GPIOx_IN_IRQ_LO */
        [WSH_TRIG_EDGE_RISING] = 4,   /* ASM: REG_GPIOx_IN_IRQ_UP */
        [WSH_TRIG_EDGE_FALLING] = 5,  /* ASM: REG_GPIOx_IN_IRQ_DN */
    },
    /* ASM: before unmasking, apple_gpio_irq_startup sets REG_GPIOx_GRP (b18:16)
     * to 0, the mux REG_GPIOx_PERIPH (b6:5) to 0 and REG_GPIOx_INPUT_ENABLE (b9). */
    .irq_cfg_mask = 0x70260,
    .irq_cfg_val = 0x00200,
    .irq_stat_base = 0x800,   /* ASM: REG_IRQ(g, x) */
    .irq_group_stride = 0x40, /* ASM: REG_IRQ */
    .irq_group_shift = 16,    /* ASM: REG_GPIOx_GRP, b18:16; apple_gpio_irq_ack */
    .irq_group_mask = 0x7,    /* ASM: REG_GPIOx_GRP */
    .settle_us = 10,          /* HW: our choice; the read-back passed at G2 */
    /* SPI3 pins: function 1 in the Linux device tree (spi3 pinmux, pins 46..49 of pinctrl_ap) [verified: re/m1-spikbd-compare.md
     * row 1]; read as 1 on the j293 [verified: re/m3a-spikbd-measurements.md]. Field: REG_GPIOx_PERIPH, b6:5. Never written. */
    .func_ctl = "pinctrl_ap",
    .n_func = 4,
    .func_pins = { 46, 47, 48, 49 },
    .func_shift = 5,
    .func_mask = 3,
    .func_val = 1,
};
