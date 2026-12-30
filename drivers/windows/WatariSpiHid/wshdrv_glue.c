/* SPDX-License-Identifier: MIT */
/* Portable glue of WatariSpiHid.sys. See wshdrv_glue.h. No WDK, no libc: it also builds in the kernel. */
#include "wshdrv_glue.h"

#include <string.h>

#define WSHDRV_DISC_ITER_MAX 65536u    /* above the rows times their re-read backstop; this only bounds a bug */
#define WSHDRV_WAIT_STEP_US  100u      /* ready-line poll step at first: a busy wait, for a quick answer */
#define WSHDRV_WAIT_QUICK_US 2000u     /* after this long the step grows past the busy-wait limit of the stall callback: it sleeps */
#define WSHDRV_WAIT_SLOW_US  2000u

/* ---- tiny string helpers (no libc in the kernel) ---- */
static uint32_t s_len(const char *s)
{
    uint32_t n = 0;
    while (s[n])
        n++;
    return n;
}

static bool s_eq(const char *a, const char *b)
{
    uint32_t i = 0;
    while (a[i] && a[i] == b[i])
        i++;
    return a[i] == b[i];
}

static bool s_store(char *dst, const char *src)
{
    uint32_t n = s_len(src);
    if (n == 0 || n >= WSHDRV_STR_MAX)
        return false;
    for (uint32_t i = 0; i < n; i++) {
        if (src[i] < 0x20 || src[i] > 0x7e)       /* printable ASCII only */
            return false;
        dst[i] = src[i];
    }
    dst[n] = 0;
    return true;
}

/* ---- properties ---- */
void wshdrv_props_init(wshdrv_props *p)
{
    volatile char *b = (volatile char *)p;
    for (uint32_t i = 0; i < (uint32_t)sizeof *p; i++)
        b[i] = 0;
    p->bus_hz = WSHDRV_BUS_HZ_DEFAULT;
    p->enable_res = WSHDRV_RES_ENABLE_DEFAULT;
    p->ready_res = WSHDRV_RES_READY_DEFAULT;
}

static int set_int(wshdrv_props *p, uint32_t *dst, uint32_t bit, const char *str, uint64_t num)
{
    if (str != NULL || num > 0xffffffffu)
        return -1;
    *dst = (uint32_t)num;
    p->seen |= bit;
    return 1;
}

static int set_str(wshdrv_props *p, char *dst, uint32_t bit, const char *str)
{
    if (str == NULL || !s_store(dst, str))
        return -1;
    p->seen |= bit;
    return 1;
}

int wshdrv_props_set(wshdrv_props *p, const char *name, const char *str, uint64_t num)
{
    if (p == NULL || name == NULL)
        return 0;
    if (s_eq(name, "wsh,mode"))        return set_str(p, p->mode, WSHDRV_P_MODE, str);
    if (s_eq(name, "wsh,regmap"))      return set_str(p, p->regmap, WSHDRV_P_REGMAP, str);
    if (s_eq(name, "wsh,enable-pin"))  return set_int(p, &p->enable_pin, WSHDRV_P_EN_PIN, str, num);
    if (s_eq(name, "wsh,ready-pin"))   return set_int(p, &p->ready_pin, WSHDRV_P_RDY_PIN, str, num);
    if (s_eq(name, "wsh,layout"))      return set_int(p, &p->layout, WSHDRV_P_LAYOUT, str, num);
    if (s_eq(name, "wsh,ref-clk-hz"))  return set_int(p, &p->ref_clk_hz, WSHDRV_P_REF_CLK, str, num);
    if (s_eq(name, "wsh,bus-hz"))      return set_int(p, &p->bus_hz, WSHDRV_P_BUS, str, num);
    if (s_eq(name, "wsh,enable-res"))  return set_int(p, &p->enable_res, WSHDRV_P_EN_RES, str, num);
    if (s_eq(name, "wsh,ready-res"))   return set_int(p, &p->ready_res, WSHDRV_P_RDY_RES, str, num);
    return 0;
}

const char *wshdrv_verdict_str(wshdrv_verdict v)
{
    switch (v) {
    case WSHDRV_OK:            return "ok";
    case WSHDRV_E_PROPS:       return "props";
    case WSHDRV_E_MODE_OFF:    return "mode-off";
    case WSHDRV_E_MODE_PROBE:  return "mode-probe";
    case WSHDRV_E_MODE_IRQ:    return "mode-irq";
    case WSHDRV_E_REGMAP_NAME: return "regmap-name";
    case WSHDRV_E_NOKBD:       return "no-keyboard";
    case WSHDRV_E_PINS:        return "pins";
    }
    return "unknown";
}

enum wsh_mode wshdrv_mode_parse(const char *s, bool *known)
{
    bool k = true;
    enum wsh_mode m = WSH_MODE_OFF;

    if (s == NULL)                  k = false;
    else if (s_eq(s, "off"))        m = WSH_MODE_OFF;
    else if (s_eq(s, "probe"))      m = WSH_MODE_PROBE;
    else if (s_eq(s, "poll"))       m = WSH_MODE_POLL;
    else if (s_eq(s, "irq"))        m = WSH_MODE_IRQ;
    else                            k = false;
    if (known)
        *known = k;
    return m;
}

const wsh_regmap *wshdrv_regmap_by_name(const char *name)
{
    if (name != NULL && s_eq(name, wsh_regmap_v1.name))
        return &wsh_regmap_v1;
    return NULL;
}

wshdrv_verdict wshdrv_check_props(const wshdrv_props *p, enum wsh_mode *mode_out)
{
    bool known;
    enum wsh_mode m;

    if (mode_out)
        *mode_out = WSH_MODE_OFF;
    if (p == NULL || !(p->seen & WSHDRV_P_MODE))
        return WSHDRV_E_PROPS;
    m = wshdrv_mode_parse(p->mode, &known);
    if (!known || m == WSH_MODE_OFF)
        return WSHDRV_E_MODE_OFF;
    if (m == WSH_MODE_PROBE)
        return WSHDRV_E_MODE_PROBE;
    if (m == WSH_MODE_IRQ)
        return WSHDRV_E_MODE_IRQ;
    /* poll from here on */
    if ((p->seen & WSHDRV_P_REQUIRED) != WSHDRV_P_REQUIRED || p->ref_clk_hz == 0 || p->bus_hz == 0)
        return WSHDRV_E_PROPS;
    if (p->enable_res == 0 || p->ready_res == 0 || p->enable_res > 2 || p->ready_res > 2 ||
        p->enable_res == p->ready_res)
        return WSHDRV_E_PROPS;                 /* resource 0 is the SPI controller */
    if (p->enable_pin != WSHDRV_PIN_ENABLE || p->ready_pin != WSHDRV_PIN_READY ||
        p->enable_res != WSHDRV_RES_ENABLE_DEFAULT || p->ready_res != WSHDRV_RES_READY_DEFAULT)
        return WSHDRV_E_PINS;
    if (wshdrv_regmap_by_name(p->regmap) == NULL)
        return WSHDRV_E_REGMAP_NAME;
    if (mode_out)
        *mode_out = m;
    return WSHDRV_OK;
}

wsh_err wshdrv_check_pinfunc(const wsh_io *io, const wsh_pinmap *pm)
{
    if (io == NULL || pm == NULL)
        return WSH_E_PARAM;
    if (pm->n_func == 0 || pm->n_func > WSH_PIN_FUNC_MAX)
        return WSH_E_REGMAP;
    for (uint32_t i = 0; i < pm->n_func; i++) {
        uint32_t raw = 0;
        bool ok = false;
        wsh_err e = wsh_pin_func_read(io, pm, i, &raw, &ok);

        if (e != WSH_OK)
            return e;
        if (!ok)
            return WSH_E_UNSUPPORTED;
    }
    return WSH_OK;
}

uint32_t wshdrv_first_collection_len(const uint8_t *desc, uint32_t len)
{
    uint32_t at = 0, depth = 0;

    if (desc == NULL)
        return 0;
    while (at < len) {                                  /* HID 1.11 6.2.2: every pass consumes at least the prefix */
        uint8_t prefix = desc[at++];
        uint32_t n = prefix & 3u;

        if (prefix == 0xfeu) {                          /* long item: size byte, tag byte, data */
            if (len - at < 2u)
                return 0;
            n = 2u + desc[at];
        } else if (n == 3u) {
            n = 4u;
        }
        if (len - at < n)
            return 0;
        at += n;
        if ((prefix & 0xfcu) == 0xa0u) {                /* Collection */
            depth++;
        } else if ((prefix & 0xfcu) == 0xc0u) {         /* End Collection */
            if (depth == 0)
                return 0;
            if (--depth == 0)
                return at;
        }
    }
    return 0;
}

wshdrv_nt wshdrv_nt_of(wsh_err e)
{
    switch (e) {
    case WSH_OK:            return WSHDRV_NT_SUCCESS;
    case WSH_E_PARAM:       return WSHDRV_NT_INVALID_PARAMETER;
    case WSH_E_REGMAP:      return WSHDRV_NT_CONFIG_ERROR;
    case WSH_E_TIMEOUT:     return WSHDRV_NT_IO_TIMEOUT;
    case WSH_E_FIFO:        return WSHDRV_NT_DATA_ERROR;
    case WSH_E_CRC:         return WSHDRV_NT_CRC_ERROR;
    case WSH_E_FRAME:       return WSHDRV_NT_DATA_ERROR;
    case WSH_E_PROTO:       return WSHDRV_NT_PROTOCOL_ERROR;
    case WSH_E_UNSUPPORTED: return WSHDRV_NT_NOT_SUPPORTED;
    case WSH_E_DESC:        return WSHDRV_NT_DATA_ERROR;
    case WSH_E_NOTREADY:    return WSHDRV_NT_NOT_READY;
    }
    return WSHDRV_NT_DATA_ERROR;
}

/* ---- link ---- */
wsh_err wshdrv_link_init(wshdrv_link *l, const wshdrv_ops *ops, const wsh_wire *w, bool ready_active_low)
{
    if (l == NULL || ops == NULL || w == NULL || !ops->enable || !ops->ready_level || !ops->cs || !ops->xfer ||
        !ops->now_us || !ops->stall_us || w->pkt_size == 0 || w->pkt_size > WSH_PKT_SIZE)
        return WSH_E_PARAM;
    l->ops = ops;
    l->w = w;
    l->ready_active_low = ready_active_low;
    l->cs_released = false;
    l->cs_release_us = 0;
    l->bus_errors = 0;
    l->idle_polls = 0;
    return WSH_OK;
}

wsh_err wshdrv_reset_pulse(wshdrv_link *l)
{
    const wsh_timing *t;

    if (l == NULL || l->w == NULL)
        return WSH_E_PARAM;
    t = &l->w->timing;
    if (t->n_pwr == 0 || t->n_pwr > WSH_PWR_STEPS)
        return WSH_E_PARAM;
    for (uint32_t i = 0; i < t->n_pwr; i++) {
        wsh_err e = l->ops->enable(l->ops->ctx, t->pwr[i].level != 0);
        if (e != WSH_OK)
            return e;                                  /* the pin is left as it is: nothing more is written */
        l->ops->stall_us(l->ops->ctx, wsh_wait_min_us(t->pwr[i].wait_us));
    }
    return WSH_OK;
}

static void cs_wait_inactive(wshdrv_link *l)
{
    if (l->cs_released) {
        uint32_t need = wsh_wait_min_us(l->w->timing.cs_inactive_us);
        uint64_t now = l->ops->now_us(l->ops->ctx);
        uint64_t el = now >= l->cs_release_us ? now - l->cs_release_us : 0;
        if (el < need)
            l->ops->stall_us(l->ops->ctx, (uint32_t)(need - el));
    }
}

static wsh_err cs_open(wshdrv_link *l)
{
    wsh_err e;

    cs_wait_inactive(l);
    e = l->ops->cs(l->ops->ctx, true);
    if (e == WSH_OK)
        l->ops->stall_us(l->ops->ctx, wsh_wait_min_us(l->w->timing.cs_setup_us));
    return e;
}

/* Release chip select after the hold time; the release is recorded even when the earlier steps failed. */
static wsh_err cs_close(wshdrv_link *l)
{
    wsh_err e;

    l->ops->stall_us(l->ops->ctx, wsh_wait_min_us(l->w->timing.cs_hold_us));
    e = l->ops->cs(l->ops->ctx, false);
    l->cs_released = true;
    l->cs_release_us = l->ops->now_us(l->ops->ctx);
    return e;
}

wsh_err wshdrv_send_packet(wshdrv_link *l, const uint8_t pkt[WSH_PKT_SIZE], uint8_t *status, uint32_t status_len)
{
    wsh_err e, e2;
    uint32_t to;

    if (l == NULL || pkt == NULL || (status_len != 0 && status == NULL))
        return WSH_E_PARAM;
    to = WSHDRV_XFER_TIMEOUT_US;       /* a transfer, not a reply: replies are waited for on the ready line */
    e = cs_open(l);
    if (e != WSH_OK)
        return e;
    e = l->ops->xfer(l->ops->ctx, pkt, NULL, l->w->pkt_size, to);
    if (e == WSH_OK && status_len != 0) {
        l->ops->stall_us(l->ops->ctx, wsh_wait_min_us(l->w->timing.change_delay_us));
        e = l->ops->xfer(l->ops->ctx, NULL, status, status_len, to);
    }
    e2 = cs_close(l);
    return e != WSH_OK ? e : e2;
}

wsh_err wshdrv_recv_packet(wshdrv_link *l, uint8_t pkt[WSH_PKT_SIZE])
{
    wsh_err e, e2;

    if (l == NULL || pkt == NULL)
        return WSH_E_PARAM;
    for (uint32_t i = 0; i < WSH_PKT_SIZE; i++)
        pkt[i] = 0;
    e = cs_open(l);
    if (e != WSH_OK)
        return e;
    e = l->ops->xfer(l->ops->ctx, NULL, pkt, l->w->pkt_size, WSHDRV_XFER_TIMEOUT_US);
    e2 = cs_close(l);
    return e != WSH_OK ? e : e2;
}

static wsh_err ready_asserted(wshdrv_link *l, bool *asserted)
{
    bool level = false;
    wsh_err e = l->ops->ready_level(l->ops->ctx, &level);

    if (e == WSH_OK)
        *asserted = (level != l->ready_active_low);
    return e;
}

wsh_err wshdrv_wait_ready(wshdrv_link *l, uint32_t timeout_us, bool *seen)
{
    const uint64_t start = l->ops->now_us(l->ops->ctx);
    uint64_t waited = 0;

    if (seen)
        *seen = false;
    for (;;) {
        bool a = false;
        uint64_t now, el;
        wsh_err e = ready_asserted(l, &a);

        if (e != WSH_OK)
            return e;
        if (a) {
            if (seen)
                *seen = true;
            return WSH_OK;
        }
        now = l->ops->now_us(l->ops->ctx);
        el = now >= start ? now - start : 0;
        if (waited > el)
            el = waited;                       /* a clock that does not move still ends the wait */
        if (el >= timeout_us)
            return WSH_OK;                     /* *seen stays false: the caller reports the timeout */
        {
            uint32_t pause = el < WSHDRV_WAIT_QUICK_US ? WSHDRV_WAIT_STEP_US : WSHDRV_WAIT_SLOW_US;

            l->ops->stall_us(l->ops->ctx, pause);
            waited += pause;
        }
    }
}

wsh_err wshdrv_discover(wshdrv_link *l, wsh_disc *d, const wsh_disc_script *s,
                        const wsh_disc_result **res, const char **step)
{
    wsh_event ev;
    wsh_action act;
    uint8_t pkt[WSH_PKT_SIZE];
    uint8_t status[8];
    wsh_err e = WSH_OK;

    if (step)
        *step = "idle";
    if (res)
        *res = NULL;
    if (l == NULL || d == NULL || s == NULL || res == NULL)
        return WSH_E_PARAM;
    e = wsh_disc_init(d, l->w, s);
    if (e != WSH_OK)
        return e;
    wsh_disc_resend(d, WSH_DISC_RESENDS);
    ev.type = WSH_EV_START;
    ev.pkt = NULL;
    ev.status = NULL;
    for (uint32_t it = 0; it < WSHDRV_DISC_ITER_MAX; it++) {
        ev.now_us = l->ops->now_us(l->ops->ctx);
        e = wsh_disc_step(d, &ev, &act);
        if (act.type == WSH_ACT_FAIL) {
            if (step)
                *step = act.step;
            return act.err != WSH_OK ? act.err : WSH_E_PROTO;
        }
        if (e != WSH_OK)
            return e;
        if (step)
            *step = act.step;
        ev.pkt = NULL;
        ev.status = NULL;
        switch (act.type) {
        case WSH_ACT_SEND_PACKET:
            if (act.status_len > sizeof status)
                return WSH_E_PARAM;
            for (uint32_t i = 0; i < sizeof status; i++)
                status[i] = 0;
            e = wshdrv_send_packet(l, act.pkt, status, act.status_len);
            if (e != WSH_OK)
                return e;
            ev.type = WSH_EV_SENT;
            ev.status = act.status_len ? status : NULL;
            break;
        case WSH_ACT_WAIT_READY: {
            bool seen = false;
            if (act.pause_us)
                l->ops->stall_us(l->ops->ctx, act.pause_us);
            e = wshdrv_wait_ready(l, act.timeout_us, &seen);
            if (e != WSH_OK)
                return e;
            ev.type = seen ? WSH_EV_READY_SEEN : WSH_EV_TIMEOUT;
            break;
        }
        case WSH_ACT_READ_PACKET:
            e = wshdrv_recv_packet(l, pkt);
            if (e != WSH_OK)
                return e;
            ev.type = WSH_EV_PACKET_RX;
            ev.pkt = pkt;
            break;
        case WSH_ACT_DONE:
            *res = act.result;
            return WSH_OK;
        default:
            return WSH_E_PROTO;
        }
    }
    return WSH_E_PROTO;                        /* the script did not end: a bug, never a device answer */
}

int wshdrv_find_keyboard(const wsh_disc_result *res)
{
    if (res == NULL)
        return -1;
    for (uint32_t i = 0; i < res->n_iface && i < WSH_IFACE_MAX; i++) {
        const wsh_hid_summary *s = &res->iface[i].summary;
        if (res->iface[i].desc_len != 0 && s->n_top >= 1 && s->top[0].page == WSH_HID_PAGE_GENERIC_DESKTOP &&
            s->top[0].usage == WSH_HID_USAGE_KEYBOARD)
            return (int)i;
    }
    return -1;
}

int wshdrv_find_pointer(const wsh_disc_result *res)
{
    const uint32_t i = wsh_wire_apple.dev[WSH_DEV_TRACKPAD];
    const wsh_hid_summary *s;

    if (res == NULL || i >= res->n_iface || i >= WSH_IFACE_MAX || res->iface[i].desc_len == 0)
        return -1;
    s = &res->iface[i].summary;
    return s->n_top >= 1 && s->top[0].page == WSH_HID_PAGE_GENERIC_DESKTOP && s->top[0].usage == WSH_HID_USAGE_MOUSE
               ? (int)i : -1;
}

/* The ready line and, when asserted, one packet. */
static wsh_err poll_recv(wshdrv_link *l, uint8_t pkt[WSH_PKT_SIZE], bool *got)
{
    bool a = false;
    wsh_err e = ready_asserted(l, &a);

    *got = false;
    if (e != WSH_OK) {
        l->bus_errors++;
        return e;
    }
    if (!a) {
        l->idle_polls++;                       /* default: an idle line is not clocked (H-6, ARCHITECTURE 5.2) */
        return WSH_OK;
    }
    e = wshdrv_recv_packet(l, pkt);
    if (e != WSH_OK) {
        l->bus_errors++;
        return e;
    }
    *got = true;
    return WSH_OK;
}

wsh_err wshdrv_poll_step(wshdrv_link *l, wsh_input *in, bool *got, const uint8_t **rep, uint32_t *len)
{
    uint8_t pkt[WSH_PKT_SIZE];
    wsh_err e;

    if (got)
        *got = false;
    if (rep)
        *rep = NULL;
    if (len)
        *len = 0;
    if (l == NULL || in == NULL || got == NULL || rep == NULL || len == NULL)
        return WSH_E_PARAM;
    e = poll_recv(l, pkt, got);
    if (e != WSH_OK || !*got)
        return e;
    e = wsh_input_feed(in, l->w, pkt, rep, len);
    if (e != WSH_OK) {
        l->bus_errors++;
        *rep = NULL;
        *len = 0;
    }
    return e;
}

wsh_err wshdrv_frame_report(const wsh_hid_summary *s, const uint8_t *rep, uint32_t len,
                            uint8_t *out, uint32_t cap, uint32_t *out_len, uint8_t *report_id)
{
    wsh_err e;
    uint32_t max;

    if (s == NULL || rep == NULL || out == NULL || out_len == NULL || report_id == NULL || len == 0)
        return WSH_E_PARAM;
    max = s->max_input_bytes + (s->uses_report_ids ? 1u : 0u);
    if (len > max)
        return WSH_E_FRAME;                    /* longer than the descriptor allows: dropped, not submitted */
    e = wsh_hid_frame_for_vhf(s, false, 0, rep, len, out, cap, out_len);
    if (e != WSH_OK)
        return e;
    *report_id = s->uses_report_ids ? out[0] : 0;
    return WSH_OK;
}

/* ---- the poll tick ---- */
void wshdrv_poll_init(wshdrv_poll *p)
{
    if (p != NULL)
        memset(p, 0, sizeof *p);
}

/* Send the releases still owed. true when none is. */
static bool release_flush(wshdrv_poll *p, wshdrv_sink *k, wshdrv_submit_fn submit, void *ctx)
{
    bool clear = true;

    for (uint32_t i = 0; i < WSHDRV_REL_IDS; i++) {
        if (!k->sent[i].due)
            continue;
        memset(p->release, 0, k->sent[i].len);
        p->release[0] = k->sent[i].id;                  /* 0 without Report IDs: the report stays all zero */
        if (submit(ctx, p->release, k->sent[i].len, k->sent[i].id) == WSH_OK) {
            k->sent[i].due = false;
        } else {
            k->submit_failed++;
            clear = false;
        }
    }
    return clear;
}

/* Something may have been lost: every report ID the host has seen is owed an all-released report. */
static void release_owe(wshdrv_sink *k)
{
    for (uint32_t i = 0; i < WSHDRV_REL_IDS; i++)
        if (k->sent[i].len != 0)
            k->sent[i].due = true;
}

static bool release_owed(const wshdrv_sink *k)
{
    for (uint32_t i = 0; i < WSHDRV_REL_IDS; i++)
        if (k->sent[i].due)
            return true;
    return false;
}

static void lost(wshdrv_poll *p, wshdrv_sink *k, wshdrv_submit_fn submit, void *ctx)
{
    release_owe(k);
    (void)release_flush(p, k, submit, ctx);
}

/* A packet of unknown device may be gone: both sinks, the keyboard first. */
static void lost_any(wshdrv_poll *p, wshdrv_submit_fn submit, void *ctx)
{
    lost(p, &p->kbd, submit, ctx);
    if (p->ptr_in != NULL)
        lost(p, &p->ptr, p->ptr_submit, p->ptr_ctx);
}

static void count_fail(wshdrv_poll *p)
{
    if (p->fails != UINT32_MAX)
        p->fails++;
}

static void forward(wshdrv_poll *p, wshdrv_sink *k, uint8_t *frame, uint32_t len, uint8_t id,
                    wshdrv_submit_fn submit, void *ctx)
{
    uint32_t i;

    if (release_owed(k)) {                              /* never a report before the release is in */
        k->discarded++;
        return;
    }
    if (submit(ctx, frame, len, id) != WSH_OK) {
        k->submit_failed++;
        lost(p, k, submit, ctx);
        return;
    }
    k->submitted++;
    for (i = 0; i < WSHDRV_REL_IDS - 1u; i++)           /* this ID's slot, else the first free one, else the last */
        if (k->sent[i].len == 0 || k->sent[i].id == id)
            break;
    k->sent[i].id = id;
    k->sent[i].len = len > sizeof p->release ? (uint32_t)sizeof p->release : len;
}

/* A report out of a pump: the descriptor's length check, then the host. */
static void deliver(wshdrv_poll *p, wshdrv_sink *k, const wsh_hid_summary *s, const uint8_t *rep, uint32_t len,
                    uint8_t *frame, uint32_t cap, wshdrv_submit_fn submit, void *ctx)
{
    uint32_t out_len = 0;
    uint8_t id = 0;

    if (wshdrv_frame_report(s, rep, len, frame, cap, &out_len, &id) != WSH_OK) {
        k->dropped++;
        lost(p, k, submit, ctx);
    } else {
        forward(p, k, frame, out_len, id, submit, ctx);
    }
}

/*
 * The pointer's child has the first collection only: a report of another one is not its input. It is not a lost report
 * either, so nothing is released (a held button stays held).
 */
static bool foreign_report(const wsh_hid_summary *s, const uint8_t *rep, uint32_t len)
{
    if (!s->uses_report_ids || len == 0)
        return false;
    for (uint32_t i = 0; i < s->n_input_ids; i++)
        if (s->input_ids[i] == rep[0])
            return false;
    return true;
}

void wshdrv_poll_pointer(wshdrv_poll *p, wsh_input *in, const wsh_hid_summary *s, wshdrv_submit_fn submit, void *ctx)
{
    const bool on = in != NULL && s != NULL && submit != NULL;

    if (p == NULL)
        return;
    memset(&p->ptr, 0, sizeof p->ptr);
    p->ptr_in = on ? in : NULL;
    p->ptr_summary = on ? s : NULL;
    p->ptr_submit = on ? submit : NULL;
    p->ptr_ctx = on ? ctx : NULL;
}

void wshdrv_poll_release(wshdrv_poll *p, wshdrv_submit_fn submit, void *ctx)
{
    if (p != NULL && submit != NULL)
        lost_any(p, submit, ctx);
}

bool wshdrv_poll_tick(wshdrv_poll *p, wshdrv_link *l, wsh_input *in, const wsh_hid_summary *s,
                      uint8_t *frame, uint32_t cap, wshdrv_submit_fn submit, void *ctx)
{
    bool failed = false, idle = false;
    uint32_t bad = 0;

    if (p == NULL || l == NULL || in == NULL || s == NULL || frame == NULL || submit == NULL)
        return false;
    (void)release_flush(p, &p->kbd, submit, ctx);
    if (p->ptr_in != NULL)
        (void)release_flush(p, &p->ptr, p->ptr_submit, p->ptr_ctx);
    if (p->skip != 0) {
        p->skip--;
        return true;
    }
    for (uint32_t i = 0; i < WSHDRV_POLL_BURST; i++) {
        uint8_t pkt[WSH_PKT_SIZE];
        wsh_pkt_hdr h;
        const uint8_t *data, *rep = NULL;
        uint32_t len = 0;
        bool got = false, pointer = false;
        wsh_err e = poll_recv(l, pkt, &got);

        if (e != WSH_OK) {                              /* a bus error: wait for a later tick */
            p->last_error = e;
            failed = true;
            count_fail(p);
            lost_any(p, submit, ctx);
            break;
        }
        if (!got) {
            idle = i == 0;                              /* the line is idle, and was for the whole tick */
            break;
        }
        /* whose packet: only a packet that decodes names its device */
        e = wsh_pkt_decode(l->w, pkt, &h, &data);
        if (e == WSH_OK) {
            pointer = p->ptr_in != NULL && h.device == l->w->dev[WSH_DEV_TRACKPAD];
            e = wsh_input_feed(pointer ? p->ptr_in : in, l->w, pkt, &rep, &len);
            if (pointer) {
                failed = false;                         /* the bus works; what follows is the pointer's alone */
                p->fails = 0;
                if (e != WSH_OK) {
                    p->ptr.bad_msg++;
                    lost(p, &p->ptr, p->ptr_submit, p->ptr_ctx);
                } else if (rep != NULL && foreign_report(p->ptr_summary, rep, len)) {
                    p->ptr.ignored++;
                } else if (rep != NULL) {
                    deliver(p, &p->ptr, p->ptr_summary, rep, len, frame, cap, p->ptr_submit, p->ptr_ctx);
                }
                continue;
            }
            if (e != WSH_OK) {                          /* a bad keyboard message */
                lost(p, &p->kbd, submit, ctx);
            }
        } else {
            lost_any(p, submit, ctx);
        }
        if (e != WSH_OK) {
            l->bus_errors++;
            p->last_error = e;
            failed = true;
            count_fail(p);
            if (++bad >= WSHDRV_BAD_BURST)
                break;
            continue;                                   /* a bad packet was consumed; the line may have more */
        }
        failed = false;
        p->fails = 0;
        if (rep == NULL)
            continue;                                   /* another device, or a fragment */
        deliver(p, &p->kbd, s, rep, len, frame, cap, submit, ctx);
    }
    if (!idle || p->fails == 0) {
        p->idle = 0;
    } else if (++p->idle >= WSHDRV_IDLE_CLEAR) {
        p->idle = 0;
        p->fails = 0;
    }
    if (failed && p->fails > WSHDRV_FAIL_FREE) {
        uint32_t n = p->fails - WSHDRV_FAIL_FREE - 1u;

        p->skip = n < 31u && (1u << n) < WSHDRV_SKIP_MAX ? 1u << n : WSHDRV_SKIP_MAX;
    }
    return true;
}
