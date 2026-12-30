/* SPDX-License-Identifier: MIT */
/*
 * spihid-ctrl (DESIGN-IN-THE-SMALL.md sections 2.1 and 4). No literal offset or bit
 * here: all come from the table. Order of operations as in Linux
 * drivers/spi/spi-apple.c (apple_spi_init, apple_spi_set_cs, apple_spi_transfer_one;
 * facts only). Assumed, to be measured at G1b/G2 [hypothesis: H-1]: the FIFO flush
 * bits need no explicit clear, the flags are write 1 to clear and are raised with the
 * interrupt enables at zero, every word sent returns one, bus = reference / divider, RUN is cleared (ctrl = 0) on exit of
 * every transfer, also after an error [hypothesis: H-1].
 */
#include "wsh_ctrl.h"

#define CTRL_MAGIC 0x57435452u
#define FIFO_DEPTH_LIMIT 256u   /* sanity bound on a table row */
#define W1C_ALL 0xffffffffu     /* clears every flag of a write-1-to-clear word */

static uint32_t rd(const wsh_ctrl *c, uint32_t off)
{
    return c->io.rd32(c->io.ctx, off);
}

static void wr(const wsh_ctrl *c, uint32_t off, uint32_t v)
{
    c->io.wr32(c->io.ctx, off, v);
}

static bool io_ok(const wsh_io *io)
{
    return io && io->rd32 && io->wr32 && io->now_us && io->stall_us;
}

static bool off_ok(const wsh_regmap *rm, uint32_t off)
{
    return off != WSH_REG_UNKNOWN && (off & 3u) == 0 && off < rm->window_len;
}

/* Every row the engine uses must have a value. */
static bool engine_rows_ok(const wsh_regmap *rm)
{
    return off_ok(rm, rm->ctrl) && off_ok(rm, rm->cfg) && off_ok(rm, rm->pin) &&
           off_ok(rm, rm->tx) && off_ok(rm, rm->rx) && off_ok(rm, rm->clkdiv) &&
           off_ok(rm, rm->rx_cnt) && off_ok(rm, rm->tx_cnt) &&
           off_ok(rm, rm->fifo_stat) && off_ok(rm, rm->xfer_ie) &&
           off_ok(rm, rm->fifo_ie) && off_ok(rm, rm->fifo_if) &&
           off_ok(rm, rm->xfer_if) && off_ok(rm, rm->shift_cfg) &&
           off_ok(rm, rm->pin_cfg) && off_ok(rm, rm->dly_pre) &&
           off_ok(rm, rm->dly_post) &&
           rm->ctrl_run && rm->ctrl_rst_tx && rm->ctrl_rst_rx &&
           rm->cfg_mode_mask && rm->pin_cs &&
           rm->stat_tx_shift < 32 && rm->stat_rx_shift < 32 &&
           rm->if_rx_underrun && rm->if_tx_overflow && rm->if_xfer_done &&
           rm->fifo_depth && rm->fifo_depth <= FIFO_DEPTH_LIMIT &&
           /* the level fields must be able to report a full FIFO */
           rm->stat_tx_mask >= rm->fifo_depth && rm->stat_rx_mask >= rm->fifo_depth &&
           rm->clkdiv_min && rm->clkdiv_max >= rm->clkdiv_min;
}

static void cs_write(const wsh_ctrl *c, bool active)
{
    const wsh_regmap *rm = c->rm;
    uint32_t v = rd(c, rm->pin) & ~rm->pin_cs;

    if (active != rm->cs_active_low)
        v |= rm->pin_cs;
    wr(c, rm->pin, v);
}

/* Both FIFOs empty, all flags clear, run bit off. Chip select is not touched. */
static void flush(const wsh_ctrl *c)
{
    const wsh_regmap *rm = c->rm;

    wr(c, rm->ctrl, rm->ctrl_rst_tx | rm->ctrl_rst_rx);
    wr(c, rm->xfer_if, W1C_ALL);
    wr(c, rm->fifo_if, W1C_ALL);
}

static wsh_err check_ready(const wsh_ctrl *c)
{
    if (!c)
        return WSH_E_PARAM;
    if (c->magic != CTRL_MAGIC)
        return WSH_E_NOTREADY;
    if (!c->rm->usable)
        return WSH_E_REGMAP;
    return WSH_OK;
}

wsh_err wsh_ctrl_init(wsh_ctrl *c, const wsh_io *io, const wsh_regmap *rm,
                      uint32_t ref_clk_hz, uint32_t bus_hz, enum wsh_mode mode)
{
    if (!c)
        return WSH_E_PARAM;
    c->magic = 0;
    if (!io_ok(io) || !rm || (unsigned)mode > WSH_MODE_IRQ)
        return WSH_E_PARAM;
    if (!rm->usable)
        return WSH_E_REGMAP;
    if (mode < WSH_MODE_POLL)
        return WSH_E_NOTREADY;
    if (!ref_clk_hz || !bus_hz)
        return WSH_E_PARAM;
    if (!engine_rows_ok(rm))
        return WSH_E_REGMAP;

    /* rounded up without overflow: the bus never exceeds bus_hz */
    uint32_t div = ref_clk_hz / bus_hz + (ref_clk_hz % bus_hz != 0);
    if (div < rm->clkdiv_min || div > rm->clkdiv_max)
        return WSH_E_REGMAP;

    /* member by member: a struct copy could become a call to memcpy */
    c->io.ctx = io->ctx;
    c->io.rd32 = io->rd32;
    c->io.wr32 = io->wr32;
    c->io.now_us = io->now_us;
    c->io.stall_us = io->stall_us;
    c->rm = rm;
    c->n_xfer = c->n_no_done = c->n_fifo_err = c->fifo_flags = 0;

    cs_write(c, false);         /* released before the pins are reconfigured */
    wr(c, rm->shift_cfg, (rd(c, rm->shift_cfg) & ~rm->shift_clear) | rm->shift_set);
    wr(c, rm->pin_cfg, (rd(c, rm->pin_cfg) & ~rm->pincfg_clear) | rm->pincfg_set);
    flush(c);

    /* interrupt enables off before the mode field says "IRQ" */
    wr(c, rm->xfer_ie, 0);
    wr(c, rm->fifo_ie, 0);
    wr(c, rm->cfg, rm->cfg_value);
    if ((rd(c, rm->cfg) & rm->cfg_mode_mask) != (rm->cfg_value & rm->cfg_mode_mask))
        return WSH_E_REGMAP;

    wr(c, rm->dly_pre, 0);
    wr(c, rm->dly_post, 0);
    wr(c, rm->clkdiv, div);
    c->magic = CTRL_MAGIC;
    return WSH_OK;
}

wsh_err wsh_ctrl_cs(wsh_ctrl *c, bool active)
{
    wsh_err e = check_ready(c);

    if (e == WSH_OK)
        cs_write(c, active);
    return e;
}

/* Record and clear the FIFO error flags; true when one was up. */
static bool fifo_note(wsh_ctrl *c)
{
    const wsh_regmap *rm = c->rm;
    uint32_t f = rd(c, rm->fifo_if) & (rm->if_rx_underrun | rm->if_tx_overflow);

    if (f) {
        c->fifo_flags |= f;
        wr(c, rm->fifo_if, f);
    }
    return f != 0;
}

/*
 * The loop ends: each pass either moves at least one byte (at most 2 * len passes)
 * or stalls 1 us (at most timeout_us passes, even if now_us does not move).
 * Done = len bytes received (got <= sent, so all were queued and shifted). The XFER
 * flags are not waited for [hypothesis: they may not latch with the interrupts masked].
 * The timeout is time without progress: a pass that moves a byte costs nothing (there are at most 2 * len of them), and any
 * other pass counts for at most 1/16 of the timeout. A caller that is suspended or slowed down in the middle of a transfer (a
 * Windows thread on a busy machine, F-61) finds its data in the FIFO when it runs again and must not drop the packet. A dead
 * controller still ends after timeout_us of polling.
 */
static wsh_err pump(wsh_ctrl *c, const uint8_t *tx, uint8_t *rx, uint32_t len,
                    uint32_t timeout_us, bool *fifo_err)
{
    const wsh_regmap *rm = c->rm;
    const uint32_t depth = rm->fifo_depth;
    const uint32_t pass_max = timeout_us >= 16u ? timeout_us / 16u : 1u;
    uint64_t last = c->io.now_us(c->io.ctx), used = 0;
    uint32_t sent = 0, got = 0, stalls = 0;

    /* fill before the run bit, so the engine does not start on an empty FIFO */
    while (sent < len && sent < depth) {
        wr(c, rm->tx, tx ? tx[sent] : rm->tx_idle);
        sent++;
    }
    wr(c, rm->ctrl, rm->ctrl_run);

    for (;;) {
        *fifo_err |= fifo_note(c);

        uint32_t st = rd(c, rm->fifo_stat);
        uint32_t tx_level = (st >> rm->stat_tx_shift) & rm->stat_tx_mask;
        uint32_t rx_level = (st >> rm->stat_rx_shift) & rm->stat_rx_mask;
        if (tx_level > depth || rx_level > depth || rx_level > sent - got)
            return WSH_E_FIFO;

        bool moved = rx_level != 0;
        for (uint32_t i = 0; i < rx_level; i++) {
            uint8_t b = (uint8_t)rd(c, rm->rx);
            if (rx)
                rx[got] = b;
            got++;
        }
        if (got == len)
            break;

        /* never more in flight than the RX FIFO can hold */
        for (uint32_t room = depth - tx_level;
             room && sent < len && sent - got < depth; room--) {
            wr(c, rm->tx, tx ? tx[sent] : rm->tx_idle);
            sent++;
            moved = true;
        }

        const uint64_t now = c->io.now_us(c->io.ctx);
        const uint64_t pass = now > last ? now - last : 0;

        last = now;
        if (!moved) {
            used += pass < pass_max ? pass : pass_max;
            if (used >= timeout_us || stalls >= timeout_us)
                return WSH_E_TIMEOUT;
            c->io.stall_us(c->io.ctx, 1);
            stalls++;
        }
    }
    if ((rd(c, rm->xfer_if) & rm->if_xfer_done) != rm->if_xfer_done)
        c->n_no_done++;
    *fifo_err |= fifo_note(c);
    return WSH_OK;
}

wsh_err wsh_ctrl_xfer(wsh_ctrl *c, const uint8_t *tx, uint8_t *rx, uint32_t len,
                      uint32_t timeout_us)
{
    wsh_err e = check_ready(c);
    bool fifo_err = false;

    if (e != WSH_OK)
        return e;
    if (!len || !timeout_us)
        return WSH_E_PARAM;

    flush(c);
    wr(c, c->rm->rx_cnt, len);
    wr(c, c->rm->tx_cnt, len);
    c->n_xfer++;
    e = pump(c, tx, rx, len, timeout_us, &fifo_err);
    if (fifo_err)
        c->n_fifo_err++;
    if (e != WSH_OK)
        flush(c);
    wr(c, c->rm->ctrl, 0);
    return e;
}

wsh_err wsh_ctrl_peek(const wsh_io *io, const wsh_regmap *rm, uint32_t off,
                      enum wsh_mode mode, uint32_t *val)
{
    if (!io || !io->rd32 || !rm || !val || (unsigned)mode > WSH_MODE_IRQ)
        return WSH_E_PARAM;
    if (mode == WSH_MODE_OFF)
        return WSH_E_NOTREADY;
    if (!rm->usable && mode != WSH_MODE_PROBE)
        return WSH_E_REGMAP;
    /* without the offset of the popping port no read can be called safe */
    if (!off_ok(rm, rm->rx) || !off_ok(rm, rm->pop_regs[0]))
        return WSH_E_REGMAP;
    if (!off_ok(rm, off) || off == rm->rx || off == rm->pop_regs[0] || off == rm->pop_regs[1])
        return WSH_E_REGMAP;

    /* no lookup array: it would make the compiler add stack-protector calls */
    /* the probe words of DESIGN-IN-THE-SMALL.md section 5, nothing else */
    if (off != rm->ctrl && off != rm->cfg && off != rm->pin && off != rm->clkdiv &&
        off != rm->fifo_stat &&
        off != rm->xfer_ie && off != rm->xfer_if && off != rm->fifo_ie &&
        off != rm->fifo_if && off != rm->shift_cfg && off != rm->pin_cfg &&
        off != rm->dly_pre && off != rm->dly_post)
        return WSH_E_REGMAP;
    *val = io->rd32(io->ctx, off);
    return WSH_OK;
}
