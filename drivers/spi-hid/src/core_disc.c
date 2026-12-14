/* SPDX-License-Identifier: MIT */
/*
 * Discovery state machine. Pure: one event in, one action out. The order of the requests is
 * the script table, so the machine itself knows no device fact.
 */
#include <stddef.h>

#include "wsh_core.h"
#include "wsh_core_mem.h"

enum { P_IDLE = 0, P_SENT, P_READY, P_PACKET, P_DONE, P_FAILED };

static bool script_ok(const wsh_wire *w, const wsh_disc_script *s)
{
    bool have_count = false;

    if (!s->rows || s->n == 0 || s->n > WSH_SCRIPT_MAX)
        return false;
    for (uint32_t i = 0; i < s->n; i++) {
        const wsh_disc_row *r = &s->rows[i];
        bool per = (r->opts & WSH_ROW_PER_IFACE) != 0, recv = (r->opts & WSH_ROW_RECV) != 0;
        bool send = (r->opts & WSH_ROW_SEND) != 0, boot = (r->opts & WSH_ROW_BOOT) != 0;

        if (!(r->opts & (WSH_ROW_SEND | WSH_ROW_RECV))
            || r->dev >= WSH_DEV_COUNT
            || r->tx_flag >= WSH_FLAG_COUNT || r->rx_flag >= WSH_FLAG_COUNT
            || r->req_len > WSH_REQ_MAX
            || (send && (uint32_t)w->msg_hdr_size + r->req_len + w->msg_crc_size > w->data_size)
            || (boot && (!recv || send || r->take != WSH_TAKE_NONE || per))
            || (r->iface_off != WSH_IFACE_NONE && (!per || r->iface_off >= r->req_len))
            || (per && !have_count))
            return false;
        switch (r->take) {
        case WSH_TAKE_NONE:
            break;
        case WSH_TAKE_IFACE_COUNT:
            if (!recv || per)
                return false;
            have_count = true;
            break;
        case WSH_TAKE_DESCRIPTOR:
            if (!recv || !per)
                return false;
            break;
        default:
            return false;
        }
    }
    return true;
}

wsh_err wsh_disc_init(wsh_disc *d, const wsh_wire *w, const wsh_disc_script *s)
{
    uint8_t probe[WSH_PKT_SIZE];

    if (!d || !w || !s || !wsh_wire_ok(w) || w->msg_hdr_size < 8)
        return WSH_E_PARAM;
    /* encoding an empty packet checks the offsets of the profile */
    wsh_pkt_hdr h;
    h.flags = w->flag[WSH_FLAG_READ];
    h.device = 0;
    h.offset = h.remaining = h.length = 0;
    if (wsh_pkt_encode(w, &h, NULL, probe) != WSH_OK || !script_ok(w, s))
        return WSH_E_PARAM;

    wsh_zero(d, sizeof *d);
    d->w = w;
    d->s = s;
    d->phase = P_IDLE;
    return wsh_msg_init(&d->msg, d->buf, sizeof d->buf);
}

static const char *state_name(const wsh_disc *d)
{
    if (d->phase == P_IDLE)
        return "idle";
    if (d->phase == P_DONE || d->row >= d->s->n)
        return "done";
    return d->s->rows[d->row].name;
}

static void act(const wsh_disc *d, wsh_action *out, enum wsh_act_type type)
{
    wsh_zero(out, sizeof *out);
    out->type = type;
    out->err = WSH_OK;
    out->step = state_name(d);
    out->iface = d->iface;
}

static wsh_err fail(wsh_disc *d, wsh_action *out, wsh_err e)
{
    act(d, out, WSH_ACT_FAIL);
    out->err = e;
    d->phase = P_FAILED;
    return e;
}

/* An event the state does not accept. A finished or idle machine keeps its state. */
static wsh_err reject(wsh_disc *d, wsh_action *out)
{
    if (d->phase == P_IDLE || d->phase == P_DONE) {
        act(d, out, WSH_ACT_FAIL);
        out->err = WSH_E_PROTO;
        return WSH_E_PROTO;
    }
    return fail(d, out, WSH_E_PROTO);
}

static wsh_err wait_ready(wsh_disc *d, wsh_action *out)
{
    d->phase = P_READY;
    act(d, out, WSH_ACT_WAIT_READY);
    out->timeout_us = d->s->rows[d->row].timeout_us ? d->s->rows[d->row].timeout_us
                                                    : d->w->timing.cmd_timeout_us;
    out->rx_len = (d->s->rows[d->row].opts & WSH_ROW_BOOT) ? sizeof d->w->boot : d->w->pkt_size;
    return WSH_OK;
}

static wsh_err enter_row(wsh_disc *d, wsh_action *out)
{
    const wsh_disc_row *r = &d->s->rows[d->row];

    wsh_err e = wsh_msg_init(&d->msg, d->buf, sizeof d->buf);
    if (e != WSH_OK)
        return fail(d, out, e);
    if (!(r->opts & WSH_ROW_SEND))
        return wait_ready(d, out);

    /* the request is a message: header (counter d->id), payload, message CRC */
    uint8_t req[WSH_REQ_MAX], m[WSH_MSG_HDR_MAX + WSH_REQ_MAX + WSH_MSG_TRL_MAX];
    uint32_t mlen;
    wsh_copy(req, r->req, sizeof req);
    if (r->iface_off != WSH_IFACE_NONE)
        req[r->iface_off] = (uint8_t)d->iface;
    wsh_msg_hdr mh = { .type0 = r->msg[0], .type1 = r->msg[1], .type2 = r->msg[2],
                       .id = d->id++, .rsplen = r->rsplen, .length = r->req_len };
    e = wsh_msg_build(d->w, &mh, req, m, sizeof m, &mlen);
    if (e != WSH_OK)
        return fail(d, out, e);
    wsh_pkt_hdr h;
    h.flags = d->w->flag[r->tx_flag];
    h.device = d->w->dev[r->dev];
    h.offset = 0;
    h.remaining = 0;               /* a single packet: offset 0, remain 0 [verified: S1] */
    h.length = (uint16_t)mlen;

    d->phase = P_SENT;
    act(d, out, WSH_ACT_SEND_PACKET);
    out->status_len = sizeof d->w->status_ok;
    e = wsh_pkt_encode(d->w, &h, m, out->pkt);
    return e == WSH_OK ? WSH_OK : fail(d, out, e);
}

static wsh_err advance(wsh_disc *d, wsh_action *out)
{
    if ((d->s->rows[d->row].opts & WSH_ROW_PER_IFACE) && d->iface + 1 < d->res.n_iface) {
        d->iface++;
    } else {
        d->iface = 0;
        d->row++;
    }
    if (d->row < d->s->n)
        return enter_row(d, out);
    d->phase = P_DONE;
    act(d, out, WSH_ACT_DONE);
    out->result = &d->res;
    return WSH_OK;
}

/* Use a complete message as the row says. */
static wsh_err take(wsh_disc *d, const wsh_disc_row *r)
{
    if (r->take == WSH_TAKE_NONE)
        return WSH_OK;
    wsh_msg_hdr mh;
    const uint8_t *p;
    wsh_err pe = wsh_msg_parse(d->w, d->msg.buf, d->msg.total, &mh, &p);
    if (pe != WSH_OK)
        return pe;
    uint32_t len = mh.length;

    if (r->take == WSH_TAKE_IFACE_COUNT) {
        if (len <= r->take_off)
            return WSH_E_FRAME;
        if (p[r->take_off] == 0 || p[r->take_off] > WSH_IFACE_MAX)
            return WSH_E_UNSUPPORTED;
        d->res.n_iface = p[r->take_off];
        return WSH_OK;
    }
    wsh_disc_iface *f = &d->res.iface[d->iface];
    wsh_err e = wsh_hid_desc_check(p, len, &f->summary);
    if (e != WSH_OK)
        return e;
    wsh_copy(f->desc, p, len);      /* len <= WSH_DESC_MAX: the check passed */
    f->desc_len = len;
    return WSH_OK;
}

static wsh_err packet(wsh_disc *d, const uint8_t *pkt, wsh_action *out)
{
    const wsh_disc_row *r = &d->s->rows[d->row];
    const uint8_t *data;
    wsh_pkt_hdr h;
    bool complete;

    wsh_err e;

    if (r->opts & WSH_ROW_BOOT) {      /* a 4-byte short read, not a packet */
        for (unsigned i = 0; i < sizeof d->w->boot; i++)
            if (pkt[i] != d->w->boot[i])
                return fail(d, out, WSH_E_PROTO);
        return advance(d, out);
    }
    e = wsh_pkt_decode(d->w, pkt, &h, &data);
    if (e != WSH_OK)
        return fail(d, out, e);
    if (h.device != d->w->dev[r->dev] || h.flags != d->w->flag[r->rx_flag])
        return fail(d, out, WSH_E_PROTO);
    /* an oversize descriptor is a descriptor error, known from its first fragment */
    if (r->take == WSH_TAKE_DESCRIPTOR
        && (uint32_t)h.offset + h.length + h.remaining
           > (uint32_t)d->w->msg_hdr_size + WSH_DESC_MAX + d->w->msg_crc_size)
        return fail(d, out, WSH_E_DESC);
    e = wsh_msg_feed(&d->msg, &h, data, &complete);
    if (e != WSH_OK)
        return fail(d, out, e);
    if (!complete)
        return wait_ready(d, out);
    e = take(d, r);
    if (e != WSH_OK)
        return fail(d, out, e);
    return advance(d, out);
}

wsh_err wsh_disc_step(wsh_disc *d, const wsh_event *ev, wsh_action *out)
{
    if (!d || !d->s || !ev || !out || (ev->type == WSH_EV_PACKET_RX && !ev->pkt))
        return WSH_E_PARAM;

    switch (ev->type) {
    case WSH_EV_START:
        d->row = 0;
        d->iface = 0;
        wsh_zero(&d->res, sizeof d->res);
        d->id = 0;
        return enter_row(d, out);
    case WSH_EV_SENT:
        if (d->phase != P_SENT)
            break;
        /* a wrong status word is a warning, not a failure [verified: S1] */
        if (ev->status)
            for (unsigned i = 0; i < sizeof d->w->status_ok; i++)
                if (ev->status[i] != d->w->status_ok[i]) {
                    d->res.status_bad++;
                    break;
                }
        if (d->s->rows[d->row].opts & WSH_ROW_RECV)
            return wait_ready(d, out);
        return advance(d, out);
    case WSH_EV_READY_SEEN:
        if (d->phase != P_READY)
            break;
        d->phase = P_PACKET;
        act(d, out, WSH_ACT_READ_PACKET);
        out->rx_len = (d->s->rows[d->row].opts & WSH_ROW_BOOT) ? sizeof d->w->boot
                                                               : d->w->pkt_size;
        return WSH_OK;
    case WSH_EV_PACKET_RX:
        if (d->phase != P_PACKET)
            break;
        return packet(d, ev->pkt, out);
    case WSH_EV_TIMEOUT:
        if (d->phase != P_READY)
            break;
        return fail(d, out, WSH_E_TIMEOUT);
    }
    return reject(d, out);
}
