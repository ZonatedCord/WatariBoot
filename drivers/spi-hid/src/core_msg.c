/* SPDX-License-Identifier: MIT */
/*
 * Messages: header + payload + message CRC [verified: S1, S3], and the reassembly of a message
 * from its packet fragments [verified: S1 section 2 of the facts note].
 */
#include <stddef.h>

#include "wsh_core.h"
#include "wsh_core_mem.h"

wsh_err wsh_msg_build(const wsh_wire *w, const wsh_msg_hdr *h, const uint8_t *payload,
                      uint8_t *out, uint32_t cap, uint32_t *total)
{
    if (!w || !h || !out || !total || !wsh_wire_ok(w) || (!payload && h->length))
        return WSH_E_PARAM;
    uint32_t n = (uint32_t)w->msg_hdr_size + h->length + w->msg_crc_size;
    if (n > cap)
        return WSH_E_PARAM;
    if (w->msg_hdr_size < 8)
        return WSH_E_PARAM;
    /* header layout [verified: S1]: type0, type1, type2, id, rsplen LE16, length LE16 */
    wsh_zero(out, w->msg_hdr_size);
    out[0] = h->type0;
    out[1] = h->type1;
    out[2] = h->type2;
    out[3] = h->id;
    wsh_put16(w, out + 4, h->rsplen);
    wsh_put16(w, out + w->msg_len_off, h->length);
    wsh_copy(out + w->msg_hdr_size, payload, h->length);
    if (w->msg_crc_size)
        wsh_put16(w, out + n - w->msg_crc_size,
                  wsh_crc16_calc(&w->crc, out, n - w->msg_crc_size));
    *total = n;
    return WSH_OK;
}

wsh_err wsh_msg_parse(const wsh_wire *w, const uint8_t *msg, uint32_t total, wsh_msg_hdr *h,
                      const uint8_t **payload)
{
    if (!w || !msg || !h || !payload || !wsh_wire_ok(w) || w->msg_hdr_size < 8)
        return WSH_E_PARAM;
    if (total < (uint32_t)w->msg_hdr_size + w->msg_crc_size)
        return WSH_E_FRAME;
    uint16_t len = wsh_get16(w, msg + w->msg_len_off);
    /* [verified: Asahi spihid_process_message] the message may be longer than header + length
     * + CRC; it is rejected only when the declared payload does not fit. The CRC is then the
     * last two bytes of the whole message and covers all bytes before them
     * [verified: Asahi spihid_verify_msg], so the payload pointer and length stay inside it. */
    if ((uint32_t)w->msg_hdr_size + len + w->msg_crc_size > total)
        return WSH_E_FRAME;
    if (w->msg_crc_size
        && wsh_crc16_calc(&w->crc, msg, total - w->msg_crc_size)
           != wsh_get16(w, msg + total - w->msg_crc_size))
        return WSH_E_CRC;
    h->type0 = msg[0];
    h->type1 = msg[1];
    h->type2 = msg[2];
    h->id = msg[3];
    h->rsplen = wsh_get16(w, msg + 4);
    h->length = len;
    *payload = msg + w->msg_hdr_size;
    return WSH_OK;
}

wsh_err wsh_msg_init(wsh_msg *m, uint8_t *buf, uint32_t cap)
{
    if (!m || !buf || !cap)
        return WSH_E_PARAM;
    m->buf = buf;
    m->cap = cap;
    m->got = 0;
    m->total = 0;
    m->flags = 0;
    m->device = 0;
    m->active = false;
    return WSH_OK;
}

static wsh_err drop(wsh_msg *m, wsh_err e)
{
    m->active = false;
    m->got = 0;
    m->total = 0;
    return e;
}

wsh_err wsh_msg_feed(wsh_msg *m, const wsh_pkt_hdr *h, const uint8_t *data, bool *complete)
{
    if (!m || !m->buf || !h || !complete || (!data && h->length))
        return WSH_E_PARAM;
    *complete = false;

    uint32_t span = (uint32_t)h->offset + h->length + h->remaining;
    /* A first fragment (offset 0) always starts a message; an unfinished one is dropped
     * [verified: S1 spihid_assemble_message: offset 0 restarts, with a warning]. */
    if (m->active && h->offset != 0) {
        /* mismatched flags, device, position or declared size reset the state [verified: S1] */
        if (h->flags != m->flags || h->device != m->device
            || h->offset != m->got || span != m->total)
            return drop(m, WSH_E_PROTO);
    } else {
        if (h->offset != 0)
            return drop(m, WSH_E_PROTO);
        if (span > 0xffffu || span > m->cap)       /* over 0xFFFF is rejected [verified: S1] */
            return drop(m, WSH_E_FRAME);
        m->flags = h->flags;
        m->device = h->device;
        m->total = span;                           /* length + remain of the first fragment */
        m->got = 0;
        m->active = true;
    }
    if (h->length == 0 && h->remaining > 0)        /* no progress */
        return drop(m, WSH_E_FRAME);

    for (uint32_t i = 0; i < h->length; i++)
        m->buf[m->got + i] = data[i];
    m->got += h->length;
    if (m->got == m->total) {
        m->active = false;
        *complete = true;
    }
    return WSH_OK;
}
