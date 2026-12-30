/* SPDX-License-Identifier: MIT */
/*
 * Input reports after discovery: the pure message parser and the per-device packet pump.
 * Wire rules [verified: Asahi spi-hid-apple-core.c, spihid_process_message,
 * spihid_process_input_report, spihid_assemble_message; facts only].
 */
#include <stddef.h>

#include "wsh_core.h"
#include "wsh_core_mem.h"

static wsh_err report_of(const wsh_wire *w, enum wsh_dev_kind dev, uint8_t pkt_flags, uint8_t pkt_device,
                         const uint8_t *msg, uint32_t total, const uint8_t **rep, uint32_t *len)
{
    wsh_msg_hdr h;
    const uint8_t *p;

    if (!rep || !len)
        return WSH_E_PARAM;
    *rep = NULL;
    *len = 0;
    if (!w || !msg)
        return WSH_E_PARAM;
    if (pkt_flags != w->flag[WSH_FLAG_READ] || pkt_device != w->dev[dev])
        return WSH_E_UNSUPPORTED;
    wsh_err e = wsh_msg_parse(w, msg, total, &h, &p);
    if (e != WSH_OK)
        return e;
    if (h.type0 != w->msg_input || h.length == 0)
        return WSH_E_UNSUPPORTED;
    /* wsh_msg_parse guarantees header + length + CRC <= total; keep the check next to the
     * pointer it protects */
    if ((uint32_t)(p - msg) + h.length > total)
        return WSH_E_FRAME;
    *rep = p;
    *len = h.length;
    return WSH_OK;
}

wsh_err wsh_input_report(const wsh_wire *w, uint8_t pkt_flags, uint8_t pkt_device,
                         const uint8_t *msg, uint32_t total, const uint8_t **rep, uint32_t *len)
{
    return report_of(w, WSH_DEV_KEYBOARD, pkt_flags, pkt_device, msg, total, rep, len);
}

wsh_err wsh_input_init(wsh_input *in)
{
    return wsh_input_init_dev(in, WSH_DEV_KEYBOARD);
}

wsh_err wsh_input_init_dev(wsh_input *in, enum wsh_dev_kind dev)
{
    if (!in || (dev != WSH_DEV_KEYBOARD && dev != WSH_DEV_TRACKPAD))
        return WSH_E_PARAM;
    in->dev = (uint8_t)dev;
    return wsh_msg_init(&in->msg, in->buf, sizeof in->buf);
}

wsh_err wsh_input_feed(wsh_input *in, const wsh_wire *w, const uint8_t pkt[WSH_PKT_SIZE],
                       const uint8_t **rep, uint32_t *len)
{
    wsh_pkt_hdr h;
    const uint8_t *data;
    bool complete;

    if (!rep || !len)
        return WSH_E_PARAM;
    *rep = NULL;
    *len = 0;
    if (!in || !w || !pkt)
        return WSH_E_PARAM;

    wsh_err e = wsh_pkt_decode(w, pkt, &h, &data);
    if (e != WSH_OK)
        return e;
    if (h.flags != w->flag[WSH_FLAG_READ] || h.device != w->dev[in->dev])
        return WSH_OK;                       /* not for us: never touches a partial message */

    if (h.offset == 0 && h.remaining == 0) {
        if (h.length < (uint32_t)w->msg_hdr_size + w->msg_crc_size)
            return WSH_OK;                   /* a short packet carries no message */
        e = report_of(w, (enum wsh_dev_kind)in->dev, h.flags, h.device, data, h.length, rep, len);
        return e == WSH_E_UNSUPPORTED ? WSH_OK : e;
    }
    e = wsh_msg_feed(&in->msg, &h, data, &complete);
    if (e != WSH_OK || !complete)
        return e;
    e = report_of(w, (enum wsh_dev_kind)in->dev, h.flags, h.device, in->buf, in->msg.total, rep, len);
    return e == WSH_E_UNSUPPORTED ? WSH_OK : e;
}
