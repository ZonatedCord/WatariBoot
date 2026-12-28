/** @file
  Watari Boot, watari-spi-kbd K-8: the pure core of WatariSpiKbdProbeDxe (see WatariSpiKbdProbeCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariSpiKbdProbeCore.h"

/* ---- tiny line builder (no libc) ---------------------------------------------------------------------------------------------- */

typedef struct {
    char     b[SPK_LINE_SIZE];
    unsigned n;
} LN;

static void ln_init(LN *l)
{
    l->n = 0;
    l->b[0] = 0;
    const char *p = "SPIKBD: ";
    while (*p)
        l->b[l->n++] = *p++;
    l->b[l->n] = 0;
}

static void ln_c(LN *l, char c)
{
    if (l->n < SPK_LINE_SIZE - 1) {
        l->b[l->n++] = c;
        l->b[l->n] = 0;
    }
}

static void ln_s(LN *l, const char *s)
{
    while (s && *s)
        ln_c(l, *s++);
}

static void ln_x(LN *l, uint32_t v, unsigned digits)
{
    static const char hex[] = "0123456789abcdef";
    bool started = false;

    ln_c(l, '0');
    ln_c(l, 'x');
    for (int sh = 28; sh >= 0; sh -= 4) {
        unsigned d = (v >> sh) & 0xf;

        if (d || started || (unsigned)(sh / 4) < digits || sh == 0) {
            started = true;
            ln_c(l, hex[d]);
        }
    }
}

static void ln_d(LN *l, uint32_t v)
{
    char t[11];
    unsigned n = 0;

    do {
        t[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v);
    while (n)
        ln_c(l, t[--n]);
}

static void ln_b(LN *l, uint8_t v)
{
    static const char hex[] = "0123456789abcdef";

    ln_c(l, hex[v >> 4]);
    ln_c(l, hex[v & 15]);
}

static void emit(spk_run *r, const LN *l)
{
    unsigned i;

    if (r->nline == SPK_LINES) {
        for (unsigned k = 1; k < SPK_LINES; k++)
            for (i = 0; i < SPK_LINE_SIZE; i++)
                r->line[k - 1][i] = r->line[k][i];
        r->nline--;
    }
    for (i = 0; i < SPK_LINE_SIZE; i++) {
        r->line[r->nline][i] = l->b[i];
        if (!l->b[i])
            break;
    }
    r->line[r->nline][SPK_LINE_SIZE - 1] = 0;
    r->nline++;
    r->total++;
    if (r->sink)
        r->sink(r->sink_ctx, l->b);
}

void spk_say(spk_run *r, const char *text)
{
    LN l;

    ln_init(&l);
    ln_s(&l, text);
    emit(r, &l);
}

static void note_fail(spk_run *r, const char *step, const char *err)
{
    if (!r->sum.fail_step) {
        r->sum.fail_step = step;
        r->sum.fail_err = err;
    }
}

static bool same(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

/* `<err> <step>`, with the two forms of the design: `timeout <step>` and `proto <step>` are the same shape. */
static void fail(spk_run *r, const char *step, wsh_err e)
{
    LN l;

    ln_init(&l);
    ln_s(&l, wsh_err_str(e));
    ln_c(&l, ' ');
    ln_s(&l, step);
    emit(r, &l);
    note_fail(r, step, wsh_err_str(e));
    if (same(step, "reset"))
        r->sum.reset = wsh_err_str(e);
    else if (same(step, "ctrl-init"))
        r->sum.init = wsh_err_str(e);
    else if (same(step, "boot"))
        r->sum.boot = wsh_err_str(e);
    else if (same(step, "device-info"))
        r->sum.devinfo = wsh_err_str(e);
    else if (same(step, "report-desc"))
        r->sum.kbd_desc = wsh_err_str(e);
}

/* ---- the screen --------------------------------------------------------------------------------------------------------------- */

static void ln_put(char out[SPK_LINE_SIZE], const LN *l)
{
    for (unsigned i = 0; i < SPK_LINE_SIZE; i++) {
        out[i] = i < l->n ? l->b[i] : 0;
    }
}

static void ln_kv(LN *l, const char *key, uint32_t v)
{
    ln_s(l, key);
    ln_d(l, v);
}

static void ln_st(LN *l, const char *key, const char *status)
{
    ln_s(l, key);
    ln_s(l, status ? status : "-");
}

/* Exactly SPK_PIN_LINES lines. No "SPIKBD: " prefix: width, and these never go to the log. */
static void pinned(const spk_run *r, char out[][SPK_LINE_SIZE])
{
    const spk_sum *s = &r->sum;
    uint32_t refused = 0, writes = s->real ? spk_real_writes(s->real, &refused) : 0;
    unsigned n = 0;
    LN l;

#define NEXT() do { ln_put(out[n++], &l); l.n = 0; l.b[0] = 0; } while (0)
    l.n = 0;
    l.b[0] = 0;
    ln_kv(&l, "G2 writes=", writes);
    ln_kv(&l, " REFUSED=", refused);
    NEXT();
    ln_s(&l, "pinfunc");
    if (!s->n_func)
        ln_s(&l, " -");
    for (unsigned i = 0; i < s->n_func; i++) {
        static const char hex[] = "0123456789abcdef";

        ln_c(&l, ' ');
        ln_d(&l, s->func_pin[i]);
        ln_c(&l, '=');
        for (int sh = 28; sh >= 0; sh -= 4)
            ln_c(&l, hex[(s->func_raw[i] >> sh) & 15]);
        ln_s(&l, s->func_ok[i] ? " ok" : " WRONG");
    }
    NEXT();
    ln_kv(&l, "ref=", s->ref_hz);
    ln_kv(&l, " bus=", s->bus_hz);
    ln_st(&l, " ctrl-init=", s->init);
    NEXT();
    ln_st(&l, "reset=", s->reset);
    ln_st(&l, " boot=", s->boot);
    ln_st(&l, " devinfo=", s->devinfo);
    ln_st(&l, " kbddesc=", s->kbd_desc);
    NEXT();
    ln_s(&l, "skipped:");
    if (!r->disc.res.n_lost)
        ln_s(&l, " none");
    for (uint32_t i = 0; i < r->disc.res.n_lost && i < WSH_LOST_MAX; i++) {
        ln_c(&l, ' ');
        ln_s(&l, r->disc.res.lost[i].name);
        ln_c(&l, ' ');
        ln_d(&l, r->disc.res.lost[i].iface);
    }
    NEXT();
    ln_st(&l, "echo=", s->echo);
    if (s->echo && s->echo[0] == 'F') {
        ln_kv(&l, " reads=", s->fb_reads);
        ln_kv(&l, " data=", s->fb_data);
        ln_kv(&l, " badcrc=", s->fb_badcrc);
        ln_kv(&l, " keys=", r->nkeys);
    } else if (s->echo) {
        ln_kv(&l, " reports=", r->nreports);
        ln_kv(&l, " keys=", r->nkeys);
    }
    NEXT();
    ln_kv(&l, "xfers=", s->ctrl ? s->ctrl->n_xfer : 0);
    ln_kv(&l, " no-xfer-flags=", s->ctrl ? s->ctrl->n_no_done : 0);
    ln_kv(&l, " fifo-errors=", s->ctrl ? s->ctrl->n_fifo_err : 0);
    ln_s(&l, " flags=");
    ln_x(&l, s->ctrl ? s->ctrl->fifo_flags : 0, 1);
    NEXT();
    ln_kv(&l, "dropped=", r->disc.res.dropped);
    ln_kv(&l, " bad-crc=", r->disc.res.bad_crc);
    NEXT();
    ln_s(&l, "RESULT ");
    if (!s->done) {
        ln_s(&l, "running");
    } else if (s->err == WSH_OK && !refused) {
        ln_s(&l, "OK: discovery and echo ended without error");
    } else {
        ln_s(&l, "FAIL: ");
        if (s->err == WSH_OK)
            ln_s(&l, "a write was refused");
        else if (s->fail_step) {
            ln_s(&l, s->fail_err);
            ln_c(&l, ' ');
            ln_s(&l, s->fail_step);
        } else
            ln_s(&l, wsh_err_str(s->err));
    }
    NEXT();
    ln_s(&l, "----------------");
    NEXT();
#undef NEXT
}

unsigned spk_screen(const spk_run *r, char out[SPK_LINES][SPK_LINE_SIZE])
{
    unsigned n = 0, tail = r->nline, extra = r->nreports ? 2 : 0, room;

    if (r->sum.on) {
        pinned(r, out);
        n = SPK_PIN_LINES;
    }
    room = SPK_LINES - n - (r->sum.on ? extra : 0);
    if (tail > room)
        tail = room;
    for (unsigned i = r->nline - tail; i < r->nline; i++, n++)
        for (unsigned k = 0; k < SPK_LINE_SIZE; k++)
            out[n][k] = r->line[i][k];
    for (unsigned j = 0; j < extra && n < SPK_LINES; j++, n++) {
        LN l;

        ln_init(&l);
        ln_s(&l, j ? "typed " : "rep ");
        ln_s(&l, j ? r->typed : r->rep);
        ln_put(out[n], &l);
    }
    return n;
}

void spk_run_init(spk_run *r, spk_sink sink, void *sink_ctx)
{
    unsigned char *p = (unsigned char *)r;

    for (unsigned i = 0; i < sizeof *r; i++)
        p[i] = 0;
    r->sink = sink;
    r->sink_ctx = sink_ctx;
}

/* ---- write guard -------------------------------------------------------------------------------------------------------------- */

static uint32_t g_rd(void *ctx, uint64_t off)
{
    spk_guard *g = ctx;

    return g->real->rd32(g->real->ctx, off);
}

static void g_wr(void *ctx, uint64_t off, uint32_t v)
{
    spk_guard *g = ctx;

    if (!g->allow) {
        g->refused++;
        return;
    }
    g->writes++;
    g->real->wr32(g->real->ctx, off, v);
}

static uint64_t g_now(void *ctx)
{
    spk_guard *g = ctx;

    return g->real->now_us(g->real->ctx);
}

static void g_stall(void *ctx, uint32_t us)
{
    spk_guard *g = ctx;

    g->real->stall_us(g->real->ctx, us);
}

void spk_guard_init(spk_guard *g, const wsh_io *real, bool allow_writes)
{
    g->real = real;
    g->allow = allow_writes;
    g->writes = g->refused = 0;
    g->io.ctx = g;
    g->io.rd32 = g_rd;
    g->io.wr32 = g_wr;
    g->io.now_us = g_now;
    g->io.stall_us = g_stall;
}

/* ---- G1b probe ---------------------------------------------------------------------------------------------------------------- */

static wsh_pinmap pin_map_for(const spk_win *w, const uint32_t *pin, enum wsh_mode mode, bool usable)
{
    wsh_pinmap pm = wsh_pinmap_v1;

    pm.allowed_pins = pin;
    pm.n_allowed = 1;
    pm.win_len = w->len;
    pm.mode = mode;
    pm.usable = usable;
    return pm;
}

static wsh_err probe_pin(spk_run *r, const spk_win *w, uint32_t pin, const char *role)
{
    LN l;
    wsh_pinmap pm;
    wsh_err e;
    bool level = false;
    uint32_t off, v;

    ln_init(&l);
    ln_s(&l, "probe pin ");
    ln_s(&l, role);
    ln_c(&l, ' ');
    ln_d(&l, pin);
    ln_c(&l, ' ');
    ln_s(&l, w->name ? w->name : "?");
    if (!w->io) {
        ln_s(&l, " absent");
        emit(r, &l);
        return WSH_E_NOTREADY;
    }
    pm = pin_map_for(w, &pin, WSH_MODE_PROBE, false);
    e = wsh_pin_in(w->io, &pm, pin, &level);
    if (e != WSH_OK) {
        ln_s(&l, " FAIL ");
        ln_s(&l, wsh_err_str(e));
        emit(r, &l);
        return e;
    }
    ln_s(&l, " level=");
    ln_c(&l, level ? '1' : '0');
    emit(r, &l);

    /* the register itself (the same word wsh_pin_in just read): a measurement for H-5 and the pin layout rows */
    off = pm.base_off + pm.stride * pin;
    if (off + 4 <= w->len) {
        v = w->io->rd32(w->io->ctx, off);
        ln_init(&l);
        ln_s(&l, "probe pinreg ");
        ln_s(&l, role);
        ln_c(&l, ' ');
        ln_x(&l, off, 3);
        ln_c(&l, '=');
        ln_x(&l, v, 8);
        emit(r, &l);
    }
    return WSH_OK;
}

/* The function select of the SPI3 pins, read only. WSH_OK only when every one is as the pin table says. */
static wsh_err pin_funcs(spk_run *r, const spk_hw *hw, const char *head)
{
    const spk_win *w = 0;
    const uint32_t dummy = 0;
    wsh_err first = WSH_OK;
    wsh_pinmap pm;
    LN l;

    for (unsigned k = 0; k < 2 && !w; k++) {
        const spk_win *c = k ? &hw->rd : &hw->en;
        const char *a = c->name, *b = wsh_pinmap_v1.func_ctl;

        while (a && *a && *a == *b) {
            a++;
            b++;
        }
        if (a && *a == *b && c->io)
            w = c;
    }
    if (!w) {
        ln_init(&l);
        ln_s(&l, head);
        ln_s(&l, " WRONG: no window of ");
        ln_s(&l, wsh_pinmap_v1.func_ctl);
        emit(r, &l);
        note_fail(r, "pinfunc", "no window");
        return WSH_E_NOTREADY;
    }
    pm = pin_map_for(w, &dummy, WSH_MODE_PROBE, false);
    for (uint32_t i = 0; i < pm.n_func && i < WSH_PIN_FUNC_MAX; i++) {
        uint32_t raw = 0;
        bool ok = false;
        wsh_err e = wsh_pin_func_read(w->io, &pm, i, &raw, &ok);

        ln_init(&l);
        ln_s(&l, head);
        ln_c(&l, ' ');
        ln_d(&l, pm.func_pins[i]);
        ln_c(&l, ' ');
        ln_x(&l, pm.base_off + pm.stride * pm.func_pins[i], 3);
        ln_c(&l, '=');
        ln_x(&l, raw, 8);
        ln_s(&l, ok ? " ok" : " WRONG");
        emit(r, &l);
        r->sum.func_pin[i] = pm.func_pins[i];
        r->sum.func_raw[i] = raw;
        r->sum.func_ok[i] = ok;
        r->sum.n_func = i + 1;
        if (e == WSH_OK && !ok)
            e = WSH_E_UNSUPPORTED;
        if (first == WSH_OK)
            first = e;
    }
    ln_init(&l);
    ln_s(&l, head);
    if (first == WSH_OK) {
        ln_s(&l, " ok");
    } else {
        ln_s(&l, " WRONG: want bits 6:5 = ");
        ln_d(&l, pm.func_val);
        ln_s(&l, ", SPI3 pins not as expected");
        note_fail(r, "pinfunc", "WRONG");
    }
    emit(r, &l);
    return first;
}

wsh_err spk_probe(spk_run *r, const spk_hw *hw, bool words_all)
{
    wsh_err first = WSH_OK, e;
    spk_guard g[3];
    spk_hw h;
    LN l;
    const wsh_regmap *rm = &wsh_regmap_v1;
    uint32_t offs[SPK_PROBE_WORDS];

    /* every window goes through a guard that refuses writes */
    h = *hw;
    if (h.spi.io) { spk_guard_init(&g[0], h.spi.io, false); h.spi.io = &g[0].io; } else spk_guard_init(&g[0], 0, false);
    if (h.en.io)  { spk_guard_init(&g[1], h.en.io, false);  h.en.io = &g[1].io; }  else spk_guard_init(&g[1], 0, false);
    if (h.rd.io)  { spk_guard_init(&g[2], h.rd.io, false);  h.rd.io = &g[2].io; }  else spk_guard_init(&g[2], 0, false);

    ln_init(&l);
    ln_s(&l, "probe start (reads only), words=");
    ln_s(&l, words_all ? "all" : "pins");
    emit(r, &l);

    e = probe_pin(r, &h.en, h.enable_pin, "enable");
    if (e != WSH_OK && first == WSH_OK)
        first = e;
    e = probe_pin(r, &h.rd, h.ready_pin, "ready");
    if (e != WSH_OK && first == WSH_OK)
        first = e;
    e = pin_funcs(r, &h, "probe pinfunc");
    if (e != WSH_OK && first == WSH_OK)
        first = e;

    if (!words_all) {
        spk_say(r, "probe words none (pins only run)");
    } else if (!h.spi.io) {
        spk_say(r, "probe spi3 absent");
        if (first == WSH_OK)
            first = WSH_E_NOTREADY;
    } else {
        offs[0] = rm->ctrl;      offs[1] = rm->cfg;       offs[2] = rm->pin;       offs[3] = rm->clkdiv;
        offs[4] = rm->fifo_stat; offs[5] = rm->xfer_ie;   offs[6] = rm->xfer_if;   offs[7] = rm->fifo_ie;
        offs[8] = rm->fifo_if;   offs[9] = rm->shift_cfg; offs[10] = rm->pin_cfg;  offs[11] = rm->dly_pre;
        offs[12] = rm->dly_post;
        for (unsigned i = 0; i < SPK_PROBE_WORDS; i++) {
            uint32_t v = 0;

            e = wsh_ctrl_peek(h.spi.io, rm, offs[i], WSH_MODE_PROBE, &v);
            ln_init(&l);
            ln_s(&l, "probe ");
            ln_x(&l, offs[i], 3);
            if (e == WSH_OK) {
                ln_c(&l, '=');
                ln_x(&l, v, 8);
            } else {
                ln_s(&l, " FAIL ");
                ln_s(&l, wsh_err_str(e));
                if (first == WSH_OK)
                    first = e;
            }
            emit(r, &l);
        }
    }

    /* writes= counts every ATTEMPT (forwarded and refused), so the number means something: 0 is the only good value */
    r->probe_refused = g[0].refused + g[1].refused + g[2].refused;
    r->probe_writes = g[0].writes + g[1].writes + g[2].writes + r->probe_refused;
    ln_init(&l);
    ln_s(&l, "probe done writes=");
    ln_d(&l, r->probe_writes);
    if (r->probe_refused) {
        ln_s(&l, " REFUSED=");
        ln_d(&l, r->probe_refused);
    }
    emit(r, &l);
    return first;
}

/* ---- the real bus -------------------------------------------------------------------------------------------------------------- */

static wsh_err rb_enable(void *ctx, bool level)
{
    spk_real *x = ctx;

    return wsh_pin_out(x->hw->en.io, &x->pm_en, x->hw->enable_pin, level);
}

static wsh_err rb_ready(void *ctx, bool *asserted)
{
    spk_real *x = ctx;
    bool level = false;
    wsh_err e = wsh_pin_in(x->hw->rd.io, &x->pm_rd, x->hw->ready_pin, &level);

    if (e == WSH_OK)
        *asserted = x->ready_active_low ? !level : level;
    return e;
}

static wsh_err rb_cs(void *ctx, bool active)
{
    spk_real *x = ctx;

    return wsh_ctrl_cs(&x->ctrl, active);
}

static wsh_err rb_xfer(void *ctx, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t timeout_us)
{
    spk_real *x = ctx;

    return wsh_ctrl_xfer(&x->ctrl, tx, rx, len, timeout_us);
}

static uint64_t rb_now(void *ctx)
{
    spk_real *x = ctx;

    return x->hw->spi.io->now_us(x->hw->spi.io->ctx);
}

static void rb_stall(void *ctx, uint32_t us)
{
    spk_real *x = ctx;

    x->hw->spi.io->stall_us(x->hw->spi.io->ctx, us);
}

uint32_t spk_real_writes(const spk_real *x, uint32_t *refused)
{
    uint32_t w = 0, f = 0;

    for (unsigned i = 0; i < 3; i++) {
        w += x->guard[i].writes;
        f += x->guard[i].refused;
    }
    if (refused)
        *refused = f;
    return w + f;
}

wsh_err spk_real_open(spk_real *x, const spk_hw *hw, bool usable)
{
    if (!x || !hw || !hw->spi.io || !hw->en.io || !hw->rd.io)
        return WSH_E_PARAM;
    /* every window goes through a guard that lets a write pass only if the layer maps that window read/write */
    x->hwg = *hw;
    spk_guard_init(&x->guard[0], hw->spi.io, hw->spi.rw);
    spk_guard_init(&x->guard[1], hw->en.io, hw->en.rw);
    spk_guard_init(&x->guard[2], hw->rd.io, hw->rd.rw);
    x->hwg.spi.io = &x->guard[0].io;
    x->hwg.en.io = &x->guard[1].io;
    x->hwg.rd.io = &x->guard[2].io;
    hw = x->hw = &x->hwg;
    x->rm = wsh_regmap_v1;
    x->rm.usable = usable;             /* the copy follows the caller, not the shipped table: usable only for a G2 build */
    x->pm_en = pin_map_for(&hw->en, &hw->enable_pin, WSH_MODE_POLL, usable);
    x->pm_rd = pin_map_for(&hw->rd, &hw->ready_pin, WSH_MODE_POLL, usable);
    x->ready_active_low = true;        /* [hypothesis H-6: the ready line is level-low active] */
    x->up = false;
    x->bus.ctx = x;
    x->bus.enable = rb_enable;
    x->bus.ready = rb_ready;
    x->bus.cs = rb_cs;
    x->bus.xfer = rb_xfer;
    x->bus.now_us = rb_now;
    x->bus.stall_us = rb_stall;
    return WSH_OK;
}

wsh_err spk_poll(spk_run *r, spk_real *real, const spk_hw *hw, bool g2, uint32_t echo_us)
{
    wsh_err e;
    LN l;

    if (!g2) {
        spk_say(r, "poll refused: register rows unmeasured (ASM, usable=false); no access");
        return WSH_E_NOTREADY;
    }
    /* the session writes SPI3 and the enable pin: both windows must be mapped read/write, or a write would be a fatal stage-2 fault */
    if (!hw->spi.io || !hw->en.io || !hw->rd.io || !hw->spi.rw || !hw->en.rw) {
        spk_say(r, "poll refused: spi3 or the enable-pin window is not read/write in this mode; no access");
        return WSH_E_NOTREADY;
    }
    /* before the first write: without its pins SPI3 cannot reach the keyboard, and writing them is not our decision */
    r->sum.on = true;
    r->sum.ref_hz = hw->ref_clk_hz;
    r->sum.bus_hz = hw->bus_hz;
    e = pin_funcs(r, hw, "pinfunc");
    if (e != WSH_OK) {
        r->sum.done = true;
        r->sum.err = e;
        spk_say(r, "poll refused: SPI3 pin function WRONG; nothing written");
        spk_say(r, "poll done writes=0");
        return e;
    }
    e = spk_real_open(real, hw, true);
    if (e != WSH_OK) {
        fail(r, "open", e);
        r->sum.done = true;
        r->sum.err = e;
        return e;
    }
    r->sum.real = real;
    ln_init(&l);
    ln_s(&l, "poll G2: unmeasured rows made usable on purpose, ref=");
    ln_d(&l, hw->ref_clk_hz);
    ln_s(&l, " bus=");
    ln_d(&l, hw->bus_hz);
    emit(r, &l);
    e = wsh_ctrl_init(&real->ctrl, real->hw->spi.io, &real->rm, hw->ref_clk_hz, hw->bus_hz, WSH_MODE_POLL);   /* the guarded io */
    if (e != WSH_OK) {
        fail(r, "ctrl-init", e);
        r->sum.done = true;
        r->sum.err = e;
        return e;
    }
    real->up = true;
    r->sum.init = "ok";
    r->sum.ctrl = &real->ctrl;
    spk_say(r, "ctrl-init ok");
    e = spk_session(r, &real->bus, echo_us);
    spk_quiesce(r);
    ln_init(&l);
    ln_s(&l, "xfers=");
    ln_d(&l, real->ctrl.n_xfer);
    ln_s(&l, " no-xfer-flags=");
    ln_d(&l, real->ctrl.n_no_done);
    ln_s(&l, " fifo-errors=");
    ln_d(&l, real->ctrl.n_fifo_err);
    ln_s(&l, " flags=");
    ln_x(&l, real->ctrl.fifo_flags, 1);
    emit(r, &l);
    {
        uint32_t refused = 0, attempted = spk_real_writes(real, &refused);

        ln_init(&l);
        ln_s(&l, "poll done writes=");
        ln_d(&l, attempted);
        if (refused) {
            ln_s(&l, " REFUSED=");
            ln_d(&l, refused);
        }
        emit(r, &l);
    }
    return e;
}

/* ---- session ------------------------------------------------------------------------------------------------------------------- */

static void raw(spk_run *r, const char *dir, const char *step, const uint8_t *p, uint32_t n)
{
    LN l;

    if (r->nraw >= SPK_RAW_PKT_MAX)
        return;
    r->nraw++;
    ln_init(&l);
    ln_s(&l, dir);
    ln_c(&l, ' ');
    ln_s(&l, step);
    for (uint32_t i = 0; i < n && i < SPK_RAW_BYTES; i++) {
        ln_c(&l, ' ');
        ln_b(&l, p[i]);
    }
    emit(r, &l);
}

static wsh_err reset_pulse(spk_run *r, const spk_bus *b)
{
    const wsh_timing *t = &wsh_wire_apple.timing;     /* high 5 ms, low 5 ms, high 50 ms [verified: S2] */

    for (uint32_t i = 0; i < t->n_pwr && i < WSH_PWR_STEPS; i++) {
        wsh_err e = b->enable(b->ctx, t->pwr[i].level != 0);

        if (e != WSH_OK) {
            fail(r, "reset", e);
            return e;
        }
        b->stall_us(b->ctx, wsh_wait_min_us(t->pwr[i].wait_us));   /* minimum plus margin */
    }
    r->sum.reset = "ok";
    spk_say(r, "reset ok");
    return WSH_OK;
}

/* Wait for the ready line: at most timeout_us by the clock and at most timeout_us / step + 2 passes. */
static wsh_err wait_ready(const spk_bus *b, uint32_t timeout_us, bool *seen)
{
    uint64_t t0 = b->now_us(b->ctx);
    uint32_t passes = timeout_us / SPK_READY_POLL_US + 2;

    *seen = false;
    while (passes--) {
        bool a = false;
        wsh_err e = b->ready(b->ctx, &a);

        if (e != WSH_OK)
            return e;
        if (a) {
            *seen = true;
            return WSH_OK;
        }
        if (b->now_us(b->ctx) - t0 >= timeout_us)
            break;
        b->stall_us(b->ctx, SPK_READY_POLL_US);
    }
    return WSH_OK;
}

/* Chip-select timing of the wire profile [verified: Asahi t8103-j293.dts spi3; wsh_timing.cs_*]: CS stays inactive cs_inactive_us from the last
 * release, then setup before the first clock, hold after the last. Every assertion and release of the session goes through these two. */
static wsh_err cs_assert(spk_run *r, const spk_bus *b)
{
    const wsh_timing *t = &wsh_wire_apple.timing;
    wsh_err e;

    if (r->cs_off_valid) {
        uint64_t since = b->now_us(b->ctx) - r->cs_off_at;

        uint32_t need = wsh_wait_min_us(t->cs_inactive_us);

        if (since < need)
            b->stall_us(b->ctx, (uint32_t)(need - since));
    }
    e = b->cs(b->ctx, true);
    if (e == WSH_OK)
        b->stall_us(b->ctx, wsh_wait_min_us(t->cs_setup_us));
    return e;
}

static wsh_err cs_release(spk_run *r, const spk_bus *b)
{
    wsh_err e;

    b->stall_us(b->ctx, wsh_wait_min_us(wsh_wire_apple.timing.cs_hold_us));
    e = b->cs(b->ctx, false);
    r->cs_off_at = b->now_us(b->ctx);
    r->cs_off_valid = true;
    return e;
}

static wsh_err send_packet(spk_run *r, const spk_bus *b, const wsh_action *a, uint8_t status[4])
{
    wsh_err e, e2;

    raw(r, "tx", a->step, a->pkt, WSH_PKT_SIZE);
    e = cs_assert(r, b);
    if (e == WSH_OK)
        e = b->xfer(b->ctx, a->pkt, 0, wsh_wire_apple.pkt_size, SPK_XFER_TIMEOUT_US);
    if (e == WSH_OK) {
        b->stall_us(b->ctx, wsh_wait_min_us(wsh_wire_apple.timing.change_delay_us));
        e = b->xfer(b->ctx, 0, status, 4, SPK_XFER_TIMEOUT_US);
    }
    e2 = cs_release(r, b);
    return e != WSH_OK ? e : e2;
}

static wsh_err read_packet(spk_run *r, const spk_bus *b, uint8_t *pkt)
{
    wsh_err e = cs_assert(r, b), e2;

    if (e == WSH_OK)
        e = b->xfer(b->ctx, 0, pkt, wsh_wire_apple.pkt_size, SPK_XFER_TIMEOUT_US);
    e2 = cs_release(r, b);
    return e != WSH_OK ? e : e2;
}

static const char *kind_of(const wsh_hid_summary *s)
{
    if (s->n_top && s->top[0].page == WSH_HID_PAGE_GENERIC_DESKTOP) {
        if (s->top[0].usage == WSH_HID_USAGE_KEYBOARD)
            return "kbd";
        if (s->top[0].usage == WSH_HID_USAGE_MOUSE)
            return "ptr";
    }
    return "other";
}

/* An idle packet: all zero or all ones (an all-ones bus). */
static bool is_blank(const uint8_t *p)
{
    bool z = true, o = true;

    for (unsigned i = 0; i < WSH_PKT_SIZE; i++) {
        z = z && p[i] == 0x00;
        o = o && p[i] == 0xff;
    }
    return z || o;
}

static void disc_ok(spk_run *r, const char *step)
{
    LN l;

    /* a step that lost an interface is not reported as ok */
    for (uint32_t i = 0; i < r->disc.res.n_lost && i < WSH_LOST_MAX; i++)
        if (r->disc.res.lost[i].name == step)
            return;
    if (same(step, "boot"))
        r->sum.boot = "ok";
    else if (same(step, "device-info"))
        r->sum.devinfo = "ok";
    ln_init(&l);
    ln_s(&l, "disc ");
    ln_s(&l, step);
    ln_s(&l, " ok");
    emit(r, &l);
}

static void disc_dropped(spk_run *r)
{
    LN l;

    if (!r->disc.res.dropped && !r->disc.res.bad_crc)
        return;
    ln_init(&l);
    ln_s(&l, "disc dropped packets=");
    ln_d(&l, r->disc.res.dropped);
    ln_s(&l, " bad-crc=");
    ln_d(&l, r->disc.res.bad_crc);
    emit(r, &l);
}

/* *protocol: the failure is the device's answers or silence, not the controller or a pin (only then may the fallback read). */
static wsh_err discover(spk_run *r, const spk_bus *b, bool *have_kbd, bool *protocol)
{
    wsh_event ev;
    wsh_action act;
    uint8_t pkt[WSH_PKT_SIZE];
    uint8_t status[4];
    const char *last = 0;
    uint32_t lost = 0;
    wsh_err e = wsh_disc_init(&r->disc, &wsh_wire_apple, &wsh_disc_script_m1);

    *have_kbd = false;
    *protocol = false;
    if (e != WSH_OK) {
        fail(r, "disc-init", e);
        return e;
    }
    ev.type = WSH_EV_START;
    ev.pkt = 0;
    ev.status = 0;
    ev.now_us = 0;
    for (unsigned it = 0; it < SPK_DISC_ITER_MAX; it++) {
        ev.now_us = b->now_us(b->ctx);
        e = wsh_disc_step(&r->disc, &ev, &act);
        for (; lost < r->disc.res.n_lost && lost < WSH_LOST_MAX; lost++) {
            const wsh_disc_lost *x = &r->disc.res.lost[lost];
            LN l;

            ln_init(&l);
            ln_s(&l, "disc ");
            ln_s(&l, x->name);
            ln_c(&l, ' ');
            ln_d(&l, x->iface);
            ln_s(&l, x->err == WSH_E_TIMEOUT ? " skipped: no answer" : " skipped: bad data ");
            if (x->err != WSH_E_TIMEOUT)
                ln_s(&l, wsh_err_str(x->err));
            emit(r, &l);
        }
        if (act.type != WSH_ACT_FAIL && act.step && act.step != last) {
            if (last)
                disc_ok(r, last);
            last = act.step;
        }
        ev.pkt = 0;
        ev.status = 0;
        switch (act.type) {
        case WSH_ACT_SEND_PACKET:
            e = send_packet(r, b, &act, status);
            if (e != WSH_OK) {
                fail(r, act.step, e);
                return e;
            }
            ev.type = WSH_EV_SENT;
            ev.status = status;
            break;
        case WSH_ACT_WAIT_READY: {
            bool seen = false;

            if (act.pause_us)
                b->stall_us(b->ctx, act.pause_us);
            e = wait_ready(b, act.timeout_us, &seen);
            if (e != WSH_OK) {
                fail(r, act.step, e);
                return e;
            }
            ev.type = seen ? WSH_EV_READY_SEEN : WSH_EV_TIMEOUT;
            break;
        }
        case WSH_ACT_READ_PACKET:
            e = read_packet(r, b, pkt);
            if (e != WSH_OK) {
                fail(r, act.step, e);
                return e;
            }
            if (!is_blank(pkt))                        /* blank re-reads must not use up the raw lines */
                raw(r, "rx", act.step, pkt, WSH_PKT_SIZE);
            ev.type = WSH_EV_PACKET_RX;
            ev.pkt = pkt;
            break;
        case WSH_ACT_DONE: {
            LN l;

            if (last)
                disc_ok(r, last);
            disc_dropped(r);
            for (uint32_t i = 0; i < act.result->n_iface && i < WSH_IFACE_MAX; i++) {
                const wsh_disc_iface *f = &act.result->iface[i];

                if (!f->desc_len)
                    continue;                  /* interface 0 (management) has no descriptor */
                ln_init(&l);
                ln_s(&l, "desc ");
                ln_s(&l, kind_of(&f->summary));
                ln_c(&l, ' ');
                ln_x(&l, f->desc_len, 1);
                ln_s(&l, " ok");
                emit(r, &l);
                if (!*have_kbd && f->summary.n_top && f->summary.top[0].page == WSH_HID_PAGE_GENERIC_DESKTOP &&
                    f->summary.top[0].usage == WSH_HID_USAGE_KEYBOARD) {
                    *have_kbd = true;
                    r->sum.kbd_desc = "ok";
                    /* the layout is taken from the descriptor (modifier bitmap + key array, report id, length): no guess */
                    r->kbd_layout = wsh_hid_kbd_layout_find(f->desc, f->desc_len, &r->kl) == WSH_OK &&
                                    r->kl.key_count <= SPK_KEYS_MAX;
                }
            }
            if (act.result->status_bad) {
                ln_init(&l);
                ln_s(&l, "status words unexpected: ");
                ln_d(&l, act.result->status_bad);
                emit(r, &l);
            }
            return WSH_OK;
        }
        case WSH_ACT_FAIL:
            disc_dropped(r);
            fail(r, act.step ? act.step : "disc", act.err);
            *protocol = act.err != WSH_E_PARAM;
            return act.err;
        }
    }
    spk_say(r, "disc FAIL loop bound");
    note_fail(r, "disc", "loop bound");
    *protocol = true;
    return WSH_E_PROTO;
}

/* ---- keys --------------------------------------------------------------------------------------------------------------------- */

char spk_usage_char(uint8_t u, bool shift)
{
    static const char plain[] = "-=[]\\#;'`,./";      /* usages 0x2d..0x38 (0x32 non-US # shown as #) */
    static const char shifted[] = "_+{}|~:\"~<>?";
    static const char digs[] = "!@#$%^&*()";

    if (u >= 0x04 && u <= 0x1d)
        return (char)((shift ? 'A' : 'a') + (u - 0x04));
    if (u >= 0x1e && u <= 0x27)
        return shift ? digs[u - 0x1e] : (u == 0x27 ? '0' : (char)('1' + (u - 0x1e)));
    switch (u) {
    case 0x28: return '\n';      /* Enter */
    case 0x2a: return '\b';      /* Backspace */
    case 0x2b: return '\t';      /* Tab */
    case 0x2c: return ' ';
    default: break;
    }
    if (u >= 0x2d && u <= 0x38)
        return shift ? shifted[u - 0x2d] : plain[u - 0x2d];
    return 0;
}

bool spk_split_report(const wsh_hid_kbd_layout *kl, const uint8_t *rep, uint32_t len, uint8_t *mods, uint8_t keys[6])
{
    if (!kl || !rep || !mods || !keys || kl->key_count > SPK_KEYS_MAX || len != kl->report_len)
        return false;
    if (kl->report_id != 0 && rep[0] != kl->report_id)
        return false;
    if (kl->mod_off / 8 >= len || kl->key_off / 8 + kl->key_count > len)
        return false;
    *mods = rep[kl->mod_off / 8];
    for (unsigned i = 0; i < SPK_KEYS_MAX; i++)
        keys[i] = i < kl->key_count ? rep[kl->key_off / 8 + i] : 0;
    return true;
}

unsigned spk_new_keys(uint8_t prev[6], const uint8_t *rep, uint32_t len, uint8_t out[6])
{
    unsigned n = 0;

    if (!rep || len < 8) {
        for (unsigned i = 0; i < 6; i++)
            prev[i] = 0;
        return 0;
    }
    for (unsigned i = 0; i < 6; i++) {
        uint8_t u = rep[2 + i];
        bool was = false;

        if (u <= 3)                      /* 0 = none, 1 = rollover, 2 = POST fail, 3 = undefined error (HID Usage Tables, keyboard page) */
            continue;
        for (unsigned k = 0; k < 6; k++)
            if (prev[k] == u)
                was = true;
        if (!was)
            out[n++] = u;
    }
    for (unsigned i = 0; i < 6; i++)
        prev[i] = rep[2 + i];
    return n;
}

static void typed_add(spk_run *r, char c)
{
    unsigned n = 0;

    while (r->typed[n])
        n++;
    if (c == '\b') {
        if (n)
            r->typed[n - 1] = 0;
        return;
    }
    if (c == '\n')
        c = '|';                         /* shown so; a typed '|' looks the same, only the display */
    else if (c == '\t')
        c = '>';
    if (n >= sizeof r->typed - 1) {      /* scroll */
        for (unsigned i = 1; i < n; i++)
            r->typed[i - 1] = r->typed[i];
        n--;
    }
    r->typed[n] = c;
    r->typed[n + 1] = 0;
}

static void set_rep(spk_run *r, const uint8_t *rep, uint32_t len)
{
    unsigned n = 0;
    static const char hex[] = "0123456789abcdef";

    for (uint32_t i = 0; i < len && i < 12 && n + 3 < sizeof r->rep; i++) {
        r->rep[n++] = hex[rep[i] >> 4];
        r->rep[n++] = hex[rep[i] & 15];
        r->rep[n++] = ' ';
    }
    r->rep[n] = 0;
}

/* One boot-style key array (ks[2..7]) with its modifier byte: print and type the new keys. True when Esc was among them. */
static bool keys_in(spk_run *r, uint8_t prev[6], uint8_t mods, const uint8_t ks[8])
{
    uint8_t nk[6];
    bool shift = (mods & 0x22) != 0, esc = false;
    unsigned n = spk_new_keys(prev, ks, 8, nk);
    LN l;

    for (unsigned i = 0; i < n; i++) {
        char c = spk_usage_char(nk[i], shift);

        r->nkeys++;
        if (nk[i] == SPK_USAGE_ESC)
            esc = true;
        if (c)
            typed_add(r, c);
        if (r->nkeylines++ < SPK_KEY_LINES_MAX) {
            ln_init(&l);
            ln_s(&l, "key ");
            ln_x(&l, nk[i], 2);
            if (c) {
                ln_c(&l, ' ');
                ln_c(&l, c);
            }
            emit(r, &l);
        }
    }
    return esc;
}

static wsh_err echo(spk_run *r, const spk_bus *b, uint32_t echo_us)
{
    uint8_t pkt[WSH_PKT_SIZE];
    uint8_t prev[6] = { 0, 0, 0, 0, 0, 0 };
    uint64_t t0 = b->now_us(b->ctx), tick = t0, bad_since = 0;
    unsigned errs = 0, bad = 0;
    bool esc = false;
    LN l;
    wsh_err e = wsh_input_init(&r->in);

    if (e != WSH_OK) {
        fail(r, "input-init", e);
        return e;
    }
    if (r->kbd_layout) {
        ln_init(&l);
        ln_s(&l, "key echo: layout from the descriptor: report id ");
        ln_d(&l, r->kl.report_id);
        ln_s(&l, ", length ");
        ln_d(&l, r->kl.report_len);
        ln_s(&l, ", modifiers at bit ");
        ln_d(&l, r->kl.mod_off);
        ln_s(&l, ", ");
        ln_d(&l, r->kl.key_count);
        ln_s(&l, " keys at bit ");
        ln_d(&l, r->kl.key_off);
        emit(r, &l);
    } else {
        spk_say(r, "key echo: layout not confirmed, raw bytes only");
    }
    r->sum.echo = "NORMAL";
    for (unsigned it = 0; it < SPK_ECHO_ITER_MAX && !esc; it++) {
        uint64_t now = b->now_us(b->ctx);
        bool a = false;
        const uint8_t *rep = 0;
        uint32_t len = 0;

        if (now - t0 >= echo_us)
            break;
        if (r->tick && now - tick >= SPK_TICK_US) {
            tick = now;
            r->tick(r->tick_ctx);
        }
        e = b->ready(b->ctx, &a);
        if (e != WSH_OK) {
            fail(r, "ready", e);
            return e;
        }
        if (!a) {
            bad = 0;                                   /* the line came up: it is not stuck */
            b->stall_us(b->ctx, SPK_ECHO_IDLE_US);
            continue;
        }
        e = read_packet(r, b, pkt);
        if (e != WSH_OK) {
            fail(r, "read", e);
            return e;
        }
        e = wsh_input_feed(&r->in, &wsh_wire_apple, pkt, &rep, &len);
        if (e != WSH_OK || is_blank(pkt)) {
            if (e != WSH_OK && errs++ < 8)
                fail(r, "input", e);
            if (!bad++)
                bad_since = now;
            /* the ready line sticks low and the device says nothing usable: judged by time, so a short burst passes */
            if (now - bad_since >= SPK_ECHO_STUCK_US || bad >= SPK_ECHO_BAD_MAX) {
                LN l2;

                ln_init(&l2);
                ln_s(&l2, "ready stuck low: ");
                ln_d(&l2, bad);
                ln_s(&l2, " bad or empty packets in a row");
                emit(r, &l2);
                r->sum.fail_step = "echo";          /* over an earlier transient `input` line */
                r->sum.fail_err = "ready stuck low";
                return WSH_E_PROTO;
            }
            b->stall_us(b->ctx, SPK_ECHO_IDLE_US);   /* a bad packet while ready stays asserted must not spin */
            continue;
        }
        bad = 0;
        if (!rep)
            continue;
        r->nreports++;
        set_rep(r, rep, len);
        if (r->nreports <= 8) {
            ln_init(&l);
            ln_s(&l, "report ");
            for (uint32_t i = 0; i < len && i < SPK_RAW_BYTES; i++) {
                ln_b(&l, rep[i]);
                ln_c(&l, ' ');
            }
            emit(r, &l);
        }
        uint8_t mods = 0, ks[8] = { 0 };

        if (r->kbd_layout && spk_split_report(&r->kl, rep, len, &mods, ks + 2))     /* other reports: raw only */
            esc |= keys_in(r, prev, mods, ks);
    }
    ln_init(&l);
    ln_s(&l, "echo done reports=");
    ln_d(&l, r->nreports);
    ln_s(&l, " keys=");
    ln_d(&l, r->nkeys);
    emit(r, &l);
    return WSH_OK;
}

/*
 * Discovery failed: read 256 bytes at a fixed pace, ready line or not, and send nothing [verified: re/m1-spikbd-compare.md row 4;
 * that the keyboard reports with no command is hypothesis]. A key report is taken only as: CRC ok, flags 0x20, device 1, one
 * packet, message type 0x10, report id 1, then modifiers, reserved, six keycodes and an optional Fn byte.
 */
static void fallback(spk_run *r, const spk_bus *b, uint32_t echo_us)
{
    uint8_t pkt[WSH_PKT_SIZE], prev[6] = { 0, 0, 0, 0, 0, 0 };
    uint64_t t0 = b->now_us(b->ctx), tick = t0;
    uint32_t passes = echo_us / SPK_FB_INTERVAL_US + 2;      /* the end for a clock that does not advance */
    uint32_t reads = 0, data_n = 0, badcrc = 0, logged = 0;
    bool esc = false;
    LN l;

    r->sum.echo = "FALLBACK";
    spk_say(r, "FALLBACK: discovery FAILED. No command is sent; reading raw reports.");
    while (passes-- && !esc) {
        uint64_t now = b->now_us(b->ctx);
        const uint8_t *data = 0, *rep = 0;
        uint32_t len = 0;
        wsh_pkt_hdr h;
        bool a = false;
        wsh_err e;

        if (now - t0 >= echo_us)
            break;
        if (r->tick && now - tick >= SPK_TICK_US) {
            tick = now;
            r->tick(r->tick_ctx);
        }
        e = b->ready(b->ctx, &a);
        if (e != WSH_OK) {
            fail(r, "fallback-ready", e);
            break;
        }
        if (!reads) {
            ln_init(&l);
            ln_s(&l, "fallback ready active=");
            ln_c(&l, a ? '1' : '0');
            emit(r, &l);
        }
        e = read_packet(r, b, pkt);
        if (e != WSH_OK) {
            fail(r, "fallback-read", e);
            break;
        }
        r->sum.fb_reads = ++reads;
        if (!is_blank(pkt)) {
            data_n++;
            e = wsh_pkt_decode(&wsh_wire_apple, pkt, &h, &data);    /* the CRC is judged first */
            if (e == WSH_E_CRC)
                badcrc++;
            r->sum.fb_data = data_n;
            r->sum.fb_badcrc = badcrc;
            if (logged < SPK_FB_LOG_MAX) {
                logged++;
                ln_init(&l);
                ln_s(&l, "fb active=");
                ln_c(&l, a ? '1' : '0');
                ln_s(&l, e == WSH_E_CRC ? " crc=bad " : " crc=ok ");
                for (uint32_t i = 0; i < SPK_FB_BYTES; i++) {
                    ln_c(&l, ' ');
                    ln_b(&l, pkt[i]);
                }
                emit(r, &l);
            }
            /* wsh_input_report checks flags, device, message length and CRC, and type */
            if (e == WSH_OK && h.offset == 0 && h.remaining == 0 &&
                wsh_input_report(&wsh_wire_apple, h.flags, h.device, data, h.length, &rep, &len) == WSH_OK &&
                (len == 9 || len == 10) && rep[0] == SPK_FB_REPORT_ID) {
                uint8_t ks[8] = { 0 };

                for (unsigned i = 0; i < 6; i++)
                    ks[2 + i] = rep[3 + i];
                r->nreports++;
                set_rep(r, rep, len);
                esc = keys_in(r, prev, rep[1], ks);
            }
        }
        b->stall_us(b->ctx, SPK_FB_INTERVAL_US);
    }
    ln_init(&l);
    ln_s(&l, "FALLBACK end (discovery FAILED) reads=");
    ln_d(&l, reads);
    ln_s(&l, " data=");
    ln_d(&l, data_n);
    ln_s(&l, " badcrc=");
    ln_d(&l, badcrc);
    emit(r, &l);
    ln_init(&l);
    ln_s(&l, "FALLBACK reports=");
    ln_d(&l, r->nreports);
    ln_s(&l, " keys=");
    ln_d(&l, r->nkeys);
    emit(r, &l);
}

wsh_err spk_session(spk_run *r, const spk_bus *b, uint32_t echo_us)
{
    bool kbd = false, protocol = false;
    wsh_err e;

    r->bus = b;
    r->idle = false;
    r->sum.on = true;
    r->sum.done = false;
    e = reset_pulse(r, b);
    if (e == WSH_OK)
        e = discover(r, b, &kbd, &protocol);
    if (e == WSH_OK && !kbd) {
        spk_say(r, "no keyboard interface: discovery FAILED");
        r->sum.kbd_desc = "missing";
        note_fail(r, "no-keyboard", wsh_err_str(WSH_E_UNSUPPORTED));
        e = WSH_E_UNSUPPORTED;
        protocol = true;
    }
    if (e == WSH_OK)
        e = echo(r, b, echo_us);
    else if (protocol)
        fallback(r, b, echo_us);
    spk_quiesce(r);
    r->sum.done = true;
    r->sum.err = e;
    return e;
}

void spk_quiesce(spk_run *r)
{
    LN l;

    if (!r->bus || r->idle)
        return;
    r->idle = true;
    if (cs_release(r, r->bus) == WSH_OK)
        spk_say(r, "idle ok (chip select released)");
    else {
        ln_init(&l);
        ln_s(&l, "idle FAIL cs");
        emit(r, &l);
    }
}
