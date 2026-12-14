/* SPDX-License-Identifier: MIT */
/* CRC-16 and packet framing, driven by the wire profile. */
#include <stddef.h>

#include "wsh_core.h"

static uint32_t reflect(uint32_t v, unsigned bits)
{
    uint32_t r = 0;
    for (unsigned i = 0; i < bits; i++)
        r |= ((v >> i) & 1u) << (bits - 1u - i);
    return r;
}

uint16_t wsh_crc16_calc(const wsh_crc16 *c, const uint8_t *p, uint32_t len)
{
    uint32_t r = c->init;

    for (uint32_t i = 0; i < len; i++) {
        uint32_t b = c->refin ? reflect(p[i], 8) : p[i];
        r ^= b << 8;
        for (unsigned k = 0; k < 8; k++)
            r = (r & 0x8000u) ? (r << 1) ^ c->poly : r << 1;
        r &= 0xffffu;
    }
    if (c->refout)
        r = reflect(r, 16);
    return (uint16_t)(r ^ c->xorout);
}

uint16_t wsh_get16(const wsh_wire *w, const uint8_t *p)
{
    return w->big_endian ? (uint16_t)((p[0] << 8) | p[1]) : (uint16_t)((p[1] << 8) | p[0]);
}

void wsh_put16(const wsh_wire *w, uint8_t *p, uint16_t v)
{
    p[w->big_endian ? 0 : 1] = (uint8_t)(v >> 8);
    p[w->big_endian ? 1 : 0] = (uint8_t)v;
}

/* Every offset of the profile must stay inside the packet. */
bool wsh_wire_ok(const wsh_wire *w)
{
    return w->pkt_size <= WSH_PKT_SIZE
        && (uint32_t)w->crc_off + 2u <= w->pkt_size
        && (uint32_t)w->data_off + w->data_size <= w->crc_off
        && w->flags_off < w->data_off && w->dev_off < w->data_off
        && (uint32_t)w->offset_off + 2u <= w->data_off
        && (uint32_t)w->remaining_off + 2u <= w->data_off
        && (uint32_t)w->length_off + 2u <= w->data_off
        && w->msg_hdr_size <= WSH_MSG_HDR_MAX && w->msg_crc_size <= WSH_MSG_TRL_MAX
        && (w->msg_crc_size == 0 || w->msg_crc_size == 2)
        && (uint32_t)w->msg_len_off + 2u <= w->msg_hdr_size;
}

static wsh_err hdr_check(const wsh_wire *w, const wsh_pkt_hdr *h)
{
    bool known = false;

    for (unsigned i = 0; i < WSH_FLAG_COUNT; i++)
        known = known || h->flags == w->flag[i];
    if (!known
        || h->length > w->data_size
        || (uint32_t)h->offset + h->length + h->remaining > 0xffffu
        || (h->length == 0 && h->remaining > 0))
        return WSH_E_FRAME;
    return WSH_OK;
}

wsh_err wsh_pkt_encode(const wsh_wire *w, const wsh_pkt_hdr *h, const uint8_t *data,
                       uint8_t out[WSH_PKT_SIZE])
{
    if (!w || !h || !out || !wsh_wire_ok(w) || (!data && h->length))
        return WSH_E_PARAM;
    wsh_err e = hdr_check(w, h);
    if (e != WSH_OK)
        return e;

    for (uint32_t i = 0; i < WSH_PKT_SIZE; i++)
        out[i] = 0;
    out[w->flags_off] = h->flags;
    out[w->dev_off] = h->device;
    wsh_put16(w, out + w->offset_off, h->offset);
    wsh_put16(w, out + w->remaining_off, h->remaining);
    wsh_put16(w, out + w->length_off, h->length);
    for (uint32_t i = 0; i < h->length; i++)
        out[w->data_off + i] = data[i];
    wsh_put16(w, out + w->crc_off, wsh_crc16_calc(&w->crc, out, w->crc_off));
    return WSH_OK;
}

wsh_err wsh_pkt_decode(const wsh_wire *w, const uint8_t in[WSH_PKT_SIZE], wsh_pkt_hdr *h,
                       const uint8_t **data)
{
    if (!w || !in || !h || !data || !wsh_wire_ok(w))
        return WSH_E_PARAM;
    if (wsh_crc16_calc(&w->crc, in, w->crc_off) != wsh_get16(w, in + w->crc_off))
        return WSH_E_CRC;

    wsh_pkt_hdr t;
    t.flags = in[w->flags_off];
    t.device = in[w->dev_off];
    t.offset = wsh_get16(w, in + w->offset_off);
    t.remaining = wsh_get16(w, in + w->remaining_off);
    t.length = wsh_get16(w, in + w->length_off);
    wsh_err e = hdr_check(w, &t);
    if (e != WSH_OK)
        return e;

    h->flags = t.flags;
    h->device = t.device;
    h->offset = t.offset;
    h->remaining = t.remaining;
    h->length = t.length;
    *data = in + w->data_off;
    return WSH_OK;
}
