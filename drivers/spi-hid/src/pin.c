/* SPDX-License-Identifier: MIT */
/* spihid-pin, see wsh_pin.h. Freestanding, no state: everything comes from the map. */
#include "wsh_pin.h"

/* A block without power or clock reads all ones [hypothesis]: nothing is concluded from it. */
#define PIN_DEAD UINT32_MAX
/* Room a controller keeps for pin registers before anything else [hypothesis]. */
#define PIN_COUNT_MAX 512u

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
    if (need == WSH_MODE_IRQ && !pm->irq_usable)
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
    uint32_t v = io->rd32(io->ctx, off);
    if (v == PIN_DEAD)
        return WSH_E_TIMEOUT;
    v &= ~set;
    io->wr32(io->ctx, off, v | value);
    io->stall_us(io->ctx, pm->settle_us);   /* time for the write to land before read-back, not a device minimum: no margin */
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

wsh_err wsh_pin_func_read(const wsh_io *io, const wsh_pinmap *pm, uint32_t i, uint32_t *raw, bool *ok)
{
    if (!io || !io->rd32 || !pm || !raw || !ok || (unsigned)pm->mode > WSH_MODE_IRQ)
        return WSH_E_PARAM;
    *raw = 0;
    *ok = false;
    if (pm->mode < WSH_MODE_PROBE)
        return WSH_E_NOTREADY;
    if (pm->n_func == 0 || pm->n_func > WSH_PIN_FUNC_MAX || i >= pm->n_func || pm->func_shift > 31 || pm->func_mask == 0 ||
        pm->stride == 0 || pm->stride % 4 || pm->base_off % 4)
        return WSH_E_REGMAP;
    uint64_t off = (uint64_t)pm->base_off + (uint64_t)pm->stride * pm->func_pins[i];
    if (pm->win_len < 4 || off > pm->win_len - 4u)
        return WSH_E_REGMAP;
    *raw = io->rd32(io->ctx, off);
    if (*raw == PIN_DEAD)
        return WSH_E_TIMEOUT;
    *ok = ((*raw >> pm->func_shift) & pm->func_mask) == pm->func_val;
    return WSH_OK;
}

/* The mode field gets `code`; the `cfg_mask` bits get `cfg_val` in the same write. */
static wsh_err irq_mode_write(const wsh_io *io, const wsh_pinmap *pm, uint64_t off, uint32_t code,
                              uint32_t cfg_mask, uint32_t cfg_val)
{
    uint32_t s = pm->irq_mode_shift, m = pm->irq_mode_mask;
    if (m == 0 || s > 31 || m > (UINT32_MAX >> s) || (code & ~m) ||
        (cfg_val & ~cfg_mask) || (cfg_mask & (m << s)))
        return WSH_E_REGMAP;
    return pin_update(io, pm, off, (m << s) | cfg_mask, (code << s) | cfg_val);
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
    return irq_mode_write(io, pm, off, pm->trig_code[t], pm->irq_cfg_mask, pm->irq_cfg_val);
}

wsh_err wsh_pin_irq_mask(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin)
{
    uint64_t off;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_IRQ, &off);
    if (e != WSH_OK)
        return e;
    return irq_mode_write(io, pm, off, pm->irq_off_code, 0, 0);
}

wsh_err wsh_pin_irq_ack(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin)
{
    uint64_t off;
    wsh_err e = pin_reg(io, pm, pin, WSH_MODE_IRQ, &off);
    if (e != WSH_OK)
        return e;
    uint32_t s = pm->irq_group_shift, m = pm->irq_group_mask;
    if (pm->irq_stat_base == 0 || pm->irq_stat_base % 4 || pm->irq_group_stride == 0 ||
        pm->irq_group_stride % 4 || s > 31 ||
        /* A status word among the pin registers would turn the ack into a pin write. */
        pm->irq_stat_base < (uint64_t)pm->base_off + (uint64_t)pm->stride * PIN_COUNT_MAX || 4u * (uint64_t)(pin / 32u) >= pm->irq_group_stride)
        return WSH_E_REGMAP;
    /* The highest group the field can name must be inside the window: no access otherwise. */
    uint64_t last = (uint64_t)pm->irq_stat_base + (uint64_t)pm->irq_group_stride * m +
                    4u * (uint64_t)(pin / 32u);
    if (m > 0xffu || last > pm->win_len - 4u)
        return WSH_E_REGMAP;

    uint32_t v = io->rd32(io->ctx, off);
    if (v == PIN_DEAD)
        return WSH_E_TIMEOUT;
    uint64_t stat = (uint64_t)pm->irq_stat_base +
                    (uint64_t)pm->irq_group_stride * ((v >> s) & m) + 4u * (uint64_t)(pin / 32u);
    io->wr32(io->ctx, stat, UINT32_C(1) << (pin % 32u));
    io->stall_us(io->ctx, pm->settle_us);
    /* The pin register again: completes the posted write and shows the block is alive. */
    return io->rd32(io->ctx, off) == PIN_DEAD ? WSH_E_TIMEOUT : WSH_OK;
}
