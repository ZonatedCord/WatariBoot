/* SPDX-License-Identifier: MIT */
/* spihid-pin, see wsh_pin.h. Freestanding, no state: everything comes from the map. */
#include "wsh_pin.h"

/* A block without power or clock reads all ones [hypothesis]: nothing is concluded from it. */
#define PIN_DEAD UINT32_MAX

/* Checks shared by every entry point. No access happens here. */
static wsh_err pin_reg(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin,
                       enum wsh_mode need, uint64_t *off)
{
    if (!io || !io->rd32 || !pm || !pm->allowed_pins ||
        pm->n_allowed != 1 || (unsigned)pm->mode > WSH_MODE_IRQ)
        return WSH_E_PARAM;
    if (need > WSH_MODE_PROBE && (!io->wr32 || !io->stall_us))
        return WSH_E_PARAM;

    if (pm->allowed_pins[0] != pin)
        return WSH_E_PARAM;

    if (pm->mode < need)
        return WSH_E_NOTREADY;
    if (need > WSH_MODE_PROBE && (!pm->usable || pm->settle_us > WSH_PIN_SETTLE_MAX_US))
        return WSH_E_REGMAP;
    if (pm->stride == 0 || pm->stride % 4 || pm->base_off % 4)
        return WSH_E_REGMAP;

    /* 64-bit: (2^32-1)^2 + (2^32-1) still fits. */
    uint64_t o = (uint64_t)pm->base_off + (uint64_t)pm->stride * pin;
    if (pm->win_len < 4 || o > pm->win_len - 4u)
        return WSH_E_REGMAP;
    *off = o;
    return WSH_OK;
}

/* Read-modify-write of one register, one wait, one read-back of the `set` bits. */
static wsh_err pin_update(const wsh_io *io, const wsh_pinmap *pm, uint64_t off,
                          uint32_t set, uint32_t value)
{
    if (set & pm->irq_ack_mask)
        return WSH_E_REGMAP;
    uint32_t v = io->rd32(io->ctx, off);
    if (v == PIN_DEAD)
        return WSH_E_TIMEOUT;
    v &= ~(set | pm->irq_ack_mask);  /* writing a pending bit back would acknowledge it */
    io->wr32(io->ctx, off, v | value);
    io->stall_us(io->ctx, pm->settle_us);
    v = io->rd32(io->ctx, off);
    return v != PIN_DEAD && (v & set) == value ? WSH_OK : WSH_E_TIMEOUT;
}

wsh_err wsh_pin_out(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool level)
{
    uint64_t off;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_POLL, &off);
    if (e != WSH_OK)
        return e;
    if (pm->out_bit > 31 || (pm->out_cfg_val & ~pm->out_cfg_mask) ||
        (pm->out_cfg_mask & (UINT32_C(1) << pm->out_bit)))
        return WSH_E_REGMAP;
    uint32_t bit = UINT32_C(1) << pm->out_bit;
    return pin_update(io, pm, off, bit | pm->out_cfg_mask,
                      (level ? bit : 0) | pm->out_cfg_val);
}

wsh_err wsh_pin_in(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool *level)
{
    uint64_t off;
    if (!level)
        return WSH_E_PARAM;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_PROBE, &off);
    if (e != WSH_OK)
        return e;
    if (pm->in_bit > 31)
        return WSH_E_REGMAP;
    uint32_t v = io->rd32(io->ctx, off);
    if (v == PIN_DEAD)
        return WSH_E_TIMEOUT;
    *level = (v >> pm->in_bit) & 1u;
    return WSH_OK;
}

static wsh_err irq_mode_write(const wsh_io *io, const wsh_pinmap *pm, uint64_t off, uint32_t code)
{
    uint32_t s = pm->irq_mode_shift, m = pm->irq_mode_mask;
    if (m == 0 || s > 31 || m > (UINT32_MAX >> s) || (code & ~m))
        return WSH_E_REGMAP;
    return pin_update(io, pm, off, m << s, code << s);
}

wsh_err wsh_pin_irq_enable(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, enum wsh_trig t)
{
    uint64_t off;
    if ((unsigned)t >= WSH_TRIG_COUNT)
        return WSH_E_PARAM;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_IRQ, &off);
    if (e != WSH_OK)
        return e;
    if (pm->trig_code[t] == pm->irq_off_code)
        return WSH_E_REGMAP;
    return irq_mode_write(io, pm, off, pm->trig_code[t]);
}

wsh_err wsh_pin_irq_mask(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin)
{
    uint64_t off;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_IRQ, &off);
    if (e != WSH_OK)
        return e;
    return irq_mode_write(io, pm, off, pm->irq_off_code);
}

wsh_err wsh_pin_irq_ack(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin)
{
    uint64_t off;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_IRQ, &off);
    if (e != WSH_OK)
        return e;
    /* The ack bits must not be any bit that another operation drives. */
    uint32_t s = pm->irq_mode_shift;
    if (pm->irq_ack_mask == 0 || pm->out_bit > 31 || s > 31 ||
        (pm->irq_ack_mask &
         ((UINT32_C(1) << pm->out_bit) | pm->out_cfg_mask | (pm->irq_mode_mask << s))))
        return WSH_E_REGMAP;
    uint32_t v = io->rd32(io->ctx, off);
    if (v == PIN_DEAD)
        return WSH_E_TIMEOUT;
    io->wr32(io->ctx, off, v | pm->irq_ack_mask);
    io->stall_us(io->ctx, pm->settle_us);
    /* Completes the posted write. The ack bit is not judged (wsh_pin.h). */
    return io->rd32(io->ctx, off) == PIN_DEAD ? WSH_E_TIMEOUT : WSH_OK;
}
