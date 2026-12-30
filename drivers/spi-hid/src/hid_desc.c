/* SPDX-License-Identifier: MIT */
/*
 * Report descriptor check. Item format and the meaning of each tag: HID 1.11, sections
 * 6.2.2.2 (short items), 6.2.2.3 (long items), 6.2.2.4 to 6.2.2.6 (main items,
 * collections), 6.2.2.7 (global items), 6.2.2.8 (local items).
 */
#include <stddef.h>

#include "wsh_core_mem.h"
#include "wsh_hid.h"

enum { TYPE_MAIN = 0, TYPE_GLOBAL = 1, TYPE_LOCAL = 2, TYPE_RESERVED = 3 };
enum { MAIN_INPUT = 0x8, MAIN_OUTPUT = 0x9, MAIN_COLLECTION = 0xA, MAIN_FEATURE = 0xB,
       MAIN_END = 0xC };
enum { GLOB_USAGE_PAGE = 0x0, GLOB_REPORT_SIZE = 0x7, GLOB_REPORT_ID = 0x8,
       GLOB_REPORT_COUNT = 0x9, GLOB_PUSH = 0xA, GLOB_POP = 0xB };
enum { LOC_USAGE = 0x0 };
#define ITEM_LONG 0xFEu

struct globals {
    uint32_t page, size, count, id; /* id 0: no Report ID seen (0 is reserved) */
};

struct parser {
    struct globals g, stack[WSH_HID_PUSH_MAX];
    uint32_t n_push, depth;
    uint32_t usage, usage_len;      /* first Usage since the last main item */
    bool     data_without_id;
    uint32_t n_ids;
    struct {
        uint32_t id;
        uint32_t bits[3];           /* input, output, feature */
    } rep[WSH_HID_IDS_MAX];
    wsh_hid_summary s;
};

static wsh_err add_data(struct parser *p, unsigned kind)
{
    uint64_t bits = (uint64_t)p->g.size * p->g.count;
    uint32_t i;

    if (p->depth == 0)
        return WSH_E_DESC;          /* report data belongs to a collection */
    if (p->g.id == 0)
        p->data_without_id = true;
    for (i = 0; i < p->n_ids && p->rep[i].id != p->g.id; i++)
        ;
    if (i == p->n_ids) {
        if (i == WSH_HID_IDS_MAX)
            return WSH_E_DESC;
        p->rep[i].id = p->g.id;
        p->n_ids++;
    }
    if (bits > WSH_HID_REPORT_BITS_MAX - p->rep[i].bits[kind])
        return WSH_E_DESC;
    p->rep[i].bits[kind] += (uint32_t)bits;
    return WSH_OK;
}

static wsh_err main_item(struct parser *p, unsigned tag)
{
    wsh_err e = WSH_OK;

    switch (tag) {
    case MAIN_INPUT:   e = add_data(p, 0); break;
    case MAIN_OUTPUT:  e = add_data(p, 1); break;
    case MAIN_FEATURE: e = add_data(p, 2); break;
    case MAIN_COLLECTION:
        if (p->depth == WSH_HID_DEPTH_MAX)
            return WSH_E_DESC;
        if (p->depth == 0) {
            if (p->s.n_top == WSH_HID_TOP_MAX)
                return WSH_E_DESC;
            /* a 4-byte usage carries its page in the high half (6.2.2.8) */
            p->s.top[p->s.n_top].page =
                (uint16_t)(p->usage_len == 4 ? p->usage >> 16 : p->g.page);
            p->s.top[p->s.n_top].usage = (uint16_t)p->usage;
            p->s.n_top++;
        }
        p->depth++;
        break;
    case MAIN_END:
        if (p->depth == 0)
            return WSH_E_DESC;
        p->depth--;
        break;
    default:
        return WSH_E_DESC;
    }
    p->usage = 0;                   /* local items end at a main item */
    p->usage_len = 0;
    return e;
}

static wsh_err global_item(struct parser *p, unsigned tag, uint32_t v)
{
    switch (tag) {
    case GLOB_USAGE_PAGE:   p->g.page = v; break;
    case GLOB_REPORT_SIZE:  p->g.size = v; break;
    case GLOB_REPORT_COUNT: p->g.count = v; break;
    case GLOB_REPORT_ID:
        if (v == 0 || v > 0xff)
            return WSH_E_DESC;
        p->g.id = v;
        p->s.uses_report_ids = true;
        break;
    case GLOB_PUSH:
        if (p->n_push == WSH_HID_PUSH_MAX)
            return WSH_E_DESC;
        p->stack[p->n_push++] = p->g;
        break;
    case GLOB_POP:
        if (p->n_push == 0)
            return WSH_E_DESC;
        p->g = p->stack[--p->n_push];
        break;
    default:
        if (tag > GLOB_POP)
            return WSH_E_DESC;      /* reserved */
        break;                      /* logical/physical range, unit: not needed here */
    }
    return WSH_OK;
}

static wsh_err parse(struct parser *p, const uint8_t *d, uint32_t len)
{
    uint32_t at = 0;

    while (at < len) {              /* every pass consumes at least the prefix byte */
        uint8_t prefix = d[at++];
        if (prefix == ITEM_LONG) {
            if (len - at < 2 || len - at - 2 < d[at])
                return WSH_E_DESC;
            at += 2u + d[at];
            continue;
        }
        uint32_t n = prefix & 3u;
        if (n == 3)
            n = 4;
        unsigned type = (prefix >> 2) & 3u, tag = prefix >> 4;
        if (len - at < n)
            return WSH_E_DESC;
        uint32_t v = 0;
        for (uint32_t i = 0; i < n; i++)
            v |= (uint32_t)d[at + i] << (8u * i);
        at += n;

        wsh_err e = WSH_OK;
        if (type == TYPE_MAIN)
            e = main_item(p, tag);
        else if (type == TYPE_GLOBAL)
            e = global_item(p, tag, v);
        else if (type == TYPE_RESERVED)
            e = WSH_E_DESC;
        else if (tag == LOC_USAGE && p->usage_len == 0) {
            p->usage = v;
            p->usage_len = n;
        }
        if (e != WSH_OK)
            return e;
    }
    if (p->depth != 0 || p->s.n_top == 0)
        return WSH_E_DESC;
    /* with Report IDs, data declared before the first ID would have none */
    if (p->s.uses_report_ids && p->data_without_id)
        return WSH_E_DESC;
    return WSH_OK;
}

wsh_err wsh_hid_desc_check(const uint8_t *d, uint32_t len, wsh_hid_summary *out)
{
    struct parser p;

    if (!d || !out)
        return WSH_E_PARAM;
    wsh_zero(out, sizeof *out);
    if (len == 0 || len > WSH_DESC_MAX)
        return WSH_E_DESC;
    wsh_zero(&p, sizeof p);
    wsh_err e = parse(&p, d, len);
    if (e != WSH_OK)
        return e;
    for (uint32_t i = 0; i < p.n_ids; i++) {
        uint32_t bytes = (p.rep[i].bits[0] + 7u) / 8u;
        if (bytes > p.s.max_input_bytes)
            p.s.max_input_bytes = bytes;
        if (p.rep[i].id != 0 && p.rep[i].bits[0] != 0)
            p.s.input_ids[p.s.n_input_ids++] = (uint8_t)p.rep[i].id;    /* n_ids <= WSH_HID_IDS_MAX */
    }
    wsh_copy(out, &p.s, sizeof *out);
    return WSH_OK;
}

wsh_err wsh_hid_frame_for_vhf(const wsh_hid_summary *s, bool child_needs_id, uint8_t id,
                              const uint8_t *report, uint32_t len,
                              uint8_t *out, uint32_t cap, uint32_t *out_len)
{
    if (!s || !report || !out || !out_len || len == 0)
        return WSH_E_PARAM;
    uint32_t pre = (!s->uses_report_ids && child_needs_id) ? 1u : 0u;
    if (cap < pre || len > cap - pre)
        return WSH_E_PARAM;
    if (pre)
        out[0] = id;
    wsh_copy(out + pre, report, len);
    *out_len = len + pre;
    return WSH_OK;
}
