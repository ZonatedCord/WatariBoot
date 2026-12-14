/* SPDX-License-Identifier: MIT */
/* Reassembly of a message from its fragments. Each fragment advances by at least one byte. */
#include <stddef.h>

#include "wsh_core.h"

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

    if (m->active) {
        if (h->flags != m->flags || h->device != m->device
            || h->remaining != m->total || h->offset != m->got)
            return drop(m, WSH_E_PROTO);
    } else {
        if (h->offset != 0)
            return drop(m, WSH_E_PROTO);
        if (h->remaining > m->cap)
            return drop(m, WSH_E_FRAME);
        m->flags = h->flags;
        m->device = h->device;
        m->total = h->remaining;
        m->got = 0;
        m->active = true;
    }
    if ((uint32_t)h->offset + h->length > m->total
        || (h->length == 0 && m->got < m->total))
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
