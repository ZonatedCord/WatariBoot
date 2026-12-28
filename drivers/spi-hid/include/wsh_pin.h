/* SPDX-License-Identifier: MIT */
/*
 * spihid-pin: the enable pin and the ready pin through a pin map table
 * (docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md section 2.2).
 */
#ifndef WSH_PIN_H
#define WSH_PIN_H

#include "wsh_common.h"

#define WSH_PIN_SETTLE_MAX_US 1000u
#define WSH_PIN_FUNC_MAX      4u   /* pins whose function select is checked, never written */

enum wsh_trig {
    WSH_TRIG_LEVEL_HIGH = 0,
    WSH_TRIG_LEVEL_LOW,
    WSH_TRIG_EDGE_RISING,
    WSH_TRIG_EDGE_FALLING,
    WSH_TRIG_COUNT
};

/*
 * One pin controller window. The two keyboard pins sit on different controllers
 * [hypothesis H-5]: a caller builds one map (and one wsh_io) per controller and
 * names only the pin that lives there, so the other pin number can never be
 * used on that window.
 *
 * Start from a copy of wsh_pinmap_v1 and fill allowed_pins, n_allowed, win_len
 * and mode; the functions never modify the map. A zeroed map refuses everything.
 */
typedef struct wsh_pinmap {
    const uint32_t *allowed_pins;
    uint32_t n_allowed;                 /* must be 1 */
    enum wsh_mode mode;                 /* in: >= probe; out: >= poll; irq_*: irq */
    bool usable;                        /* false while the level/output rows are ASM: writes refused */
    bool irq_usable;                    /* false while the interrupt rows are ASM: irq_enable/mask/ack refused */
    uint32_t win_len;                   /* mapped length in bytes; no access past it */

    uint32_t base_off, stride;          /* per-pin register at base_off + stride * pin */
    uint32_t out_bit, in_bit;           /* bit indices */
    uint32_t out_cfg_mask, out_cfg_val; /* register bits forced when driving; 0/0 = none */
    uint32_t irq_mode_shift;
    uint32_t irq_mode_mask;             /* field mask before the shift; 0 = unknown */
    uint32_t irq_off_code;              /* field value that masks the line */
    uint32_t irq_cfg_mask, irq_cfg_val; /* bits irq_enable also forces (group, mux, input enable) */
    uint32_t trig_code[WSH_TRIG_COUNT]; /* equal to irq_off_code = no code for it */
    /* IRQ status is per group, apart from the pin registers: the word at
     * irq_stat_base + irq_group_stride * group + 4 * (pin / 32), bit pin % 32.
     * The group is read from the pin register. 0 base or stride = unknown. */
    uint32_t irq_stat_base, irq_group_stride;
    uint32_t irq_group_shift, irq_group_mask; /* mask before the shift */
    uint32_t settle_us;                 /* the one wait before read-back */
    /* Pins the boot chain must have given to a peripheral: (register >> func_shift) & func_mask == func_val. Read only. */
    const char *func_ctl;               /* name of the controller window that holds them */
    uint32_t n_func, func_pins[WSH_PIN_FUNC_MAX];
    uint32_t func_shift, func_mask, func_val;
} wsh_pinmap;

extern const wsh_pinmap wsh_pinmap_v1;

/*
 * Every refusal happens before any access:
 *   WSH_E_PARAM    null argument or callback, pin not the allowed one, bad mode or trigger
 *   WSH_E_NOTREADY mode too low
 *   WSH_E_REGMAP   table not usable (writes), interrupt rows not usable (irq_*), bad row, register outside the window
 * wsh_pin_out and wsh_pin_irq_enable/mask read-modify-write the pin's own
 * register, wait once, read back:
 *   WSH_E_TIMEOUT  the read-back does not show what was written
 * A register that reads all ones is WSH_E_TIMEOUT: before a write nothing is
 * written, and wsh_pin_in leaves *level untouched.
 */
wsh_err wsh_pin_out(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool level);
wsh_err wsh_pin_in(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool *level);
/*
 * Function select of func_pins[i] (i < n_func): one read, never a write. Needs mode >= probe; does not use allowed_pins.
 * *raw is the register as read, *ok the verdict. All ones: WSH_E_TIMEOUT with *ok false.
 */
wsh_err wsh_pin_func_read(const wsh_io *io, const wsh_pinmap *pm, uint32_t i, uint32_t *raw, bool *ok);
wsh_err wsh_pin_irq_enable(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, enum wsh_trig t);
wsh_err wsh_pin_irq_mask(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin);
/*
 * Writes only this pin's bit (write-1-to-clear) to its group's status word, no
 * read-modify-write. The status is not judged afterwards: a line that is still
 * asserted may pend again at once.
 */
wsh_err wsh_pin_irq_ack(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin);

#endif
