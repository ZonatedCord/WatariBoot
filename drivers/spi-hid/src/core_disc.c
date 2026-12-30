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
            || ((r->opts & WSH_ROW_IFACE_T2) && (!per || !send))
            || (per && (!have_count || r->iface_first >= WSH_IFACE_MAX))
            || (!per && r->iface_first != 0)
            /* later rows need the device count, and nothing works without the boot packet */
            || ((r->opts & WSH_ROW_OPTIONAL) && (boot || r->take == WSH_TAKE_IFACE_COUNT)))
            return false;
        switch (r->take) {
        case WSH_TAKE_NONE:
            break;
        case WSH_TAKE_IFACE_COUNT:
            if (!recv || per || r->take_min == 0 || r->take_min > WSH_IFACE_MAX
                || (uint32_t)r->take_off + 2u > r->take_len)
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

/* The wait for one copy of the row's request (see WSH_DISC_ATTEMPT_US). */
static uint32_t row_limit(const wsh_disc *d)
{
    const wsh_disc_row *r = &d->s->rows[d->row];
    uint32_t full = r->timeout_us ? r->timeout_us : d->w->timing.cmd_timeout_us;

    if (!d->resends || !(r->opts & WSH_ROW_SEND) || (d->attempt >= d->resends && r->take != WSH_TAKE_NONE))
        return full;
    return full < WSH_DISC_ATTEMPT_US ? full : WSH_DISC_ATTEMPT_US;
}

/* Time spent waiting in this row; a clock that goes back counts as none. */
static uint64_t row_waited(const wsh_disc *d)
{
    return d->t_set && d->now > d->t_wait ? d->now - d->t_wait : 0;
}

static wsh_err wait_ready(wsh_disc *d, wsh_action *out)
{
    if (!d->t_set) {
        d->t_set = true;
        d->t_wait = d->now;
    }
    uint64_t waited = row_waited(d);
    d->phase = P_READY;
    act(d, out, WSH_ACT_WAIT_READY);
    out->timeout_us = waited < row_limit(d) ? (uint32_t)(row_limit(d) - waited) : 0;
    out->rx_len = d->w->pkt_size;
    return WSH_OK;
}

static wsh_err enter_row(wsh_disc *d, wsh_action *out)
{
    const wsh_disc_row *r = &d->s->rows[d->row];

    wsh_err e = wsh_msg_init(&d->msg, d->buf, sizeof d->buf);
    if (e != WSH_OK)
        return fail(d, out, e);
    d->skips = 0;
    d->t_set = false;
    d->match = false;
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
    if (r->opts & WSH_ROW_IFACE_T2)
        mh.type2 = (uint8_t)d->iface;
    /* the reply echoes the type bytes [verified: S1 spihid_process_response dispatch] */
    d->exp[0] = mh.type0;
    d->exp[1] = mh.type1;
    d->exp[2] = mh.type2;
    d->match = true;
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
    d->attempt = 0;
    if ((d->s->rows[d->row].opts & WSH_ROW_PER_IFACE) && d->iface + 1 < d->res.n_iface) {
        d->iface++;
    } else {
        d->iface = 0;
        d->row++;
        /* a per-interface row starts at its own first interface; none left: skip the row */
        while (d->row < d->s->n && (d->s->rows[d->row].opts & WSH_ROW_PER_IFACE)) {
            if (d->s->rows[d->row].iface_first < d->res.n_iface) {
                d->iface = d->s->rows[d->row].iface_first;
                break;
            }
            d->row++;
        }
    }
    if (d->row < d->s->n)
        return enter_row(d, out);
    d->phase = P_DONE;
    act(d, out, WSH_ACT_DONE);
    out->result = &d->res;
    return WSH_OK;
}

/* The row got nothing usable: fatal for a mandatory step, recorded and passed over for an optional one. */
static wsh_err row_fail(wsh_disc *d, wsh_action *out, wsh_err e)
{
    const wsh_disc_row *r = &d->s->rows[d->row];

    if (!(r->opts & WSH_ROW_OPTIONAL) || ((r->opts & WSH_ROW_PER_IFACE) && d->iface == r->must_iface))
        return fail(d, out, e);
    if (d->res.n_lost < WSH_LOST_MAX) {
        wsh_disc_lost *l = &d->res.lost[d->res.n_lost++];

        l->name = r->name;
        l->iface = d->iface;
        l->err = e;
    }
    return advance(d, out);
}

/* No good boot packet, and resends are on: the first request finds out whether the device answers. */
static wsh_err without_boot(wsh_disc *d, wsh_action *out)
{
    d->res.no_boot = 1;
    return advance(d, out);
}

/* No usable reply to this copy of the request: send it again while copies are left, else the row has failed. A well
 * formed reply with unusable content (descriptor, device count) is the device's answer and is not asked for again. */
static wsh_err bad_reply(wsh_disc *d, wsh_action *out, wsh_err e)
{
    if ((d->s->rows[d->row].opts & WSH_ROW_SEND) && d->attempt < d->resends
        && (e == WSH_E_TIMEOUT || e == WSH_E_CRC || e == WSH_E_FRAME || e == WSH_E_PROTO)) {
        d->attempt++;
        d->res.resent++;
        return enter_row(d, out);
    }
    if ((d->s->rows[d->row].opts & WSH_ROW_BOOT) && d->resends && e == WSH_E_TIMEOUT)
        return without_boot(d, out);
    return row_fail(d, out, e);
}

/* Use the payload of the awaited reply as the row says. */
static wsh_err take(wsh_disc *d, const wsh_disc_row *r, const wsh_msg_hdr *mh, const uint8_t *p)
{
    uint32_t len = mh->length;

    if (r->take == WSH_TAKE_NONE)
        return WSH_OK;
    if (r->take == WSH_TAKE_IFACE_COUNT) {
        /* the device count is a LE16; fewer than the minimum is refused, more is clamped
         * [verified: S1 spihid_process_device_info] */
        if (len < r->take_len || len < (uint32_t)r->take_off + 2u)
            return WSH_E_FRAME;
        uint32_t n = wsh_get16(d->w, p + r->take_off);
        if (n < r->take_min || n == 0)
            return WSH_E_UNSUPPORTED;
        d->res.n_iface = n > WSH_IFACE_MAX ? WSH_IFACE_MAX : n;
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

/* A packet that is not the awaited reply: ask for the next one, within the row's time limit. */
static wsh_err skip(wsh_disc *d, wsh_action *out)
{
    if (row_waited(d) >= row_limit(d) || d->skips >= WSH_DISC_SKIP_MAX)
        return bad_reply(d, out, WSH_E_TIMEOUT);
    d->skips++;
    d->res.dropped++;
    wsh_err e = wait_ready(d, out);
    out->pause_us = WSH_DISC_REREAD_US;
    return e;
}

/* The type bytes a reply to this row's request carries: request type and interface. */
static bool other_reply(const wsh_disc *d, const uint8_t *m)
{
    return d->match && (m[0] != d->exp[0] || m[1] != d->exp[1] || m[2] != d->exp[2]);
}

/*
 * A complete message that arrived with the awaited packet flag. It is the reply when its type
 * bytes are those of the request; otherwise it is somebody else's and is skipped. A message
 * without payload is "nothing to process" in the source and is skipped as well.
 */
static wsh_err reply(wsh_disc *d, const wsh_disc_row *r, const uint8_t *m, uint32_t total,
                     wsh_action *out)
{
    wsh_msg_hdr mh;
    const uint8_t *p;

    if (total < (uint32_t)d->w->msg_hdr_size + d->w->msg_crc_size)
        return skip(d, out);                  /* a short packet is ignored [verified: S1] */
    if (other_reply(d, m))
        return skip(d, out);                  /* also a late reply to a request that already timed out */
    wsh_err e = wsh_msg_parse(d->w, m, total, &mh, &p);
    if (e != WSH_OK)
        return bad_reply(d, out, e);
    if (mh.length == 0)
        return skip(d, out);
    e = take(d, r, &mh, p);
    if (e != WSH_OK)
        return bad_reply(d, out, e);
    return advance(d, out);
}

/* The boot packet: a whole packet, CRC valid, length 4, data = boot word. The flags and the device of it are not looked at
 * [verified: S1 spihid_process_read]. Anything else (noise, blank, an old packet) is dropped and the wait goes on
 * [verified: re/m1-spikbd-compare.md row 2]. */
static wsh_err boot_packet(wsh_disc *d, const uint8_t *pkt, wsh_action *out)
{
    const wsh_wire *w = d->w;

    if (wsh_crc16_calc(&w->crc, pkt, w->crc_off) != wsh_get16(w, pkt + w->crc_off)) {
        d->res.bad_crc++;
        /* Something was sent: the device is alive. No settle time is added: should it not be ready yet, the request is
         * sent again. */
        return d->resends ? without_boot(d, out) : skip(d, out);
    }
    if (wsh_get16(w, pkt + w->length_off) != sizeof w->boot)
        return skip(d, out);
    for (unsigned i = 0; i < sizeof w->boot; i++)
        if (pkt[w->data_off + i] != w->boot[i])
            return skip(d, out);
    return advance(d, out);
}

static wsh_err packet(wsh_disc *d, const uint8_t *pkt, wsh_action *out)
{
    const wsh_disc_row *r = &d->s->rows[d->row];
    const uint8_t *data;
    wsh_pkt_hdr h;
    bool complete;
    wsh_err e;

    if (r->opts & WSH_ROW_BOOT)
        return boot_packet(d, pkt, out);
    e = wsh_pkt_decode(d->w, pkt, &h, &data);
    if (e == WSH_E_PARAM)
        return fail(d, out, e);
    if (e == WSH_E_CRC)
        d->res.bad_crc++;                     /* dropped like any unusable packet; `h` is not written */
    if (e != WSH_OK || h.flags != d->w->flag[r->rx_flag])
        return skip(d, out);      /* a valid CRC with a header we cannot use, or an input report */

    /* A packet that carries a whole message does not touch the reassembly of the awaited
     * reply, as in the source (spihid_process_read: offset 0 and remain 0 go straight to
     * spihid_process_message). */
    if (h.offset == 0 && h.remaining == 0)
        return reply(d, r, data, h.length, out);

    /* fragments of a late or unrelated reply: the first one names another request, the others have no start */
    if (h.offset == 0 ? h.length >= 3 && other_reply(d, data) : !d->msg.active)
        return skip(d, out);
    if (d->msg.active && h.device != d->msg.device)
        return skip(d, out);      /* a fragment of another device must not break ours */
    /* an oversize descriptor is a descriptor error, known from its first fragment */
    if (r->take == WSH_TAKE_DESCRIPTOR
        && (uint32_t)h.offset + h.length + h.remaining
           > (uint32_t)d->w->msg_hdr_size + WSH_DESC_MAX + d->w->msg_crc_size)
        return bad_reply(d, out, WSH_E_DESC);
    e = wsh_msg_feed(&d->msg, &h, data, &complete);
    if (e != WSH_OK)
        return bad_reply(d, out, e);
    if (!complete) {
        /* a device that repeats one fragment must not restart the message for ever */
        if (row_waited(d) >= row_limit(d) || d->skips >= WSH_DISC_SKIP_MAX)
            return bad_reply(d, out, WSH_E_TIMEOUT);
        d->skips++;
        return wait_ready(d, out);
    }
    return reply(d, r, d->msg.buf, d->msg.total, out);
}

void wsh_disc_resend(wsh_disc *d, uint32_t resends)
{
    if (d)
        d->resends = resends;
}

wsh_err wsh_disc_step(wsh_disc *d, const wsh_event *ev, wsh_action *out)
{
    if (!d || !d->s || !ev || !out || (ev->type == WSH_EV_PACKET_RX && !ev->pkt))
        return WSH_E_PARAM;

    d->now = ev->now_us;
    switch (ev->type) {
    case WSH_EV_START:
        d->row = 0;
        d->iface = 0;
        d->attempt = 0;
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
        out->rx_len = d->w->pkt_size;
        return WSH_OK;
    case WSH_EV_PACKET_RX:
        if (d->phase != P_PACKET)
            break;
        return packet(d, ev->pkt, out);
    case WSH_EV_TIMEOUT:
        if (d->phase != P_READY)
            break;
        return bad_reply(d, out, WSH_E_TIMEOUT);
    }
    return reject(d, out);
}
