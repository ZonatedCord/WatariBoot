/* SPDX-License-Identifier: MIT */
/*
 * Keyboard input layout of a report descriptor. Item format: HID 1.11 section 6.2.2.2; Input item
 * data bits (Constant, Variable): 6.2.2.5; Global items: 6.2.2.7; Local items (Usage, Usage
 * Minimum, Usage Maximum, extended 4-byte usages): 6.2.2.8; keyboard page and usage ranges: HID
 * Usage Tables, page 0x07 (E0..E7 modifiers); boot report: HID 1.11 Appendix B.1.
 * Fail closed: the descriptor must already pass wsh_hid_desc_check.
 */
#include <stddef.h>

#include "wsh_core_mem.h"
#include "wsh_hid.h"

#define PAGE_KEYBOARD 0x07u
#define USAGE_MOD_MIN 0xE0u
#define USAGE_MOD_MAX 0xE7u
#define LOCAL_USAGES  16u

struct kglobals {
    uint32_t page, size, count, id;
    int32_t  lmin;
};

struct kparser {
    struct kglobals g, stack[WSH_HID_PUSH_MAX];
    uint32_t n_push;
    uint32_t n_usage, usage[LOCAL_USAGES], usage_n[LOCAL_USAGES];  /* raw value and item size */
    bool     has_min, has_max;
    uint32_t umin, umax, umin_n, umax_n;      /* raw value and item size, resolved at the Main item */
    uint32_t n_ids;
    struct { uint32_t id, pos; } rep[WSH_HID_IDS_MAX];  /* pos: bits used so far, ID byte included */
    unsigned n_mod, n_key;
    bool     bad;                                      /* a field claims to be one of ours but is not usable */
    uint32_t mod_id, mod_off, key_id, key_off, key_count;
};

static void locals_clear(struct kparser *p)
{
    p->n_usage = 0;
    p->has_min = p->has_max = false;
}

/* A 4-byte usage item carries its page in the high half; a 1 or 2-byte one takes the Usage Page in force at the
 * Main item, wherever the Usage Page item sits among the locals (6.2.2.8). */
static uint32_t usage_page_of(const struct kparser *p, uint32_t v, uint32_t n)
{
    return n == 4 ? v >> 16 : p->g.page;
}

static uint32_t usage_id_of(uint32_t v, uint32_t n)
{
    return n == 4 ? (v & 0xFFFFu) : v;
}

static void input_item(struct kparser *p, uint32_t flags)
{
    uint32_t i, pos;
    uint64_t bits = (uint64_t)p->g.size * p->g.count;
    bool constant = (flags & 1u) != 0, variable = (flags & 2u) != 0;
    uint32_t umin_page = usage_page_of(p, p->umin, p->umin_n), umax_page = usage_page_of(p, p->umax, p->umax_n);
    uint32_t umin = usage_id_of(p->umin, p->umin_n), umax = usage_id_of(p->umax, p->umax_n);

    for (i = 0; i < p->n_ids && p->rep[i].id != p->g.id; i++)
        ;
    if (i == p->n_ids) {
        p->rep[i].id = p->g.id;
        p->rep[i].pos = p->g.id ? 8u : 0u;
        p->n_ids++;
    }
    pos = p->rep[i].pos;
    p->rep[i].pos = pos + (uint32_t)bits;   /* wsh_hid_desc_check bounded size * count */

    if (constant)
        return;
    if (variable && p->has_min && p->has_max && umin_page == PAGE_KEYBOARD
        && umax_page == PAGE_KEYBOARD && umin == USAGE_MOD_MIN && umax == USAGE_MOD_MAX) {
        if (p->g.size != 1 || p->g.count != 8 || (pos & 7u))
            p->bad = true;
        p->n_mod++;
        p->mod_id = p->g.id;
        p->mod_off = pos;
    } else if (!variable && p->has_min && p->has_max && umin_page == PAGE_KEYBOARD
               && umax_page == PAGE_KEYBOARD) {
        /* array item on the keyboard page */
        if (p->g.size != 8 || p->g.count == 0 || (pos & 7u) || umin > umax
            || umax > 0xFFu || umin > 0x04u || umax < 0x1Du
            || p->g.lmin != (int32_t)umin)
            p->bad = true;
        p->n_key++;
        p->key_id = p->g.id;
        p->key_off = pos;
        p->key_count = p->g.count;
    }
}

static wsh_err kparse(struct kparser *p, const uint8_t *d, uint32_t len)
{
    uint32_t at = 0;

    while (at < len) {
        uint8_t prefix = d[at++];

        if (prefix == 0xFEu) {                      /* long item: skipped */
            if (len - at < 2 || len - at - 2 < d[at])
                return WSH_E_DESC;
            at += 2u + d[at];
            continue;
        }
        uint32_t n = prefix & 3u, v = 0;
        unsigned type = (prefix >> 2) & 3u, tag = prefix >> 4;

        if (n == 3)
            n = 4;
        if (len - at < n)
            return WSH_E_DESC;
        for (uint32_t i = 0; i < n; i++)
            v |= (uint32_t)d[at + i] << (8u * i);
        at += n;

        if (type == 0) {                            /* main */
            if (tag == 0x8)
                input_item(p, v);
            locals_clear(p);
        } else if (type == 1) {                     /* global */
            switch (tag) {
            case 0x0: p->g.page = v; break;
            case 0x1:                               /* Logical Minimum: signed (6.2.2.7) */
                if (n == 0)
                    p->g.lmin = 0;
                else if (n == 4)
                    p->g.lmin = (int32_t)v;
                else
                    p->g.lmin = (int32_t)(v ^ (1u << (8u * n - 1))) - (int32_t)(1u << (8u * n - 1));
                break;
            case 0x7: p->g.size = v; break;
            case 0x8: p->g.id = v; break;
            case 0x9: p->g.count = v; break;
            case 0xA:
                if (p->n_push == WSH_HID_PUSH_MAX)
                    return WSH_E_DESC;
                p->stack[p->n_push++] = p->g;
                break;
            case 0xB:
                if (p->n_push == 0)
                    return WSH_E_DESC;
                p->g = p->stack[--p->n_push];
                break;
            default: break;
            }
        } else if (type == 2) {                     /* local */
            if (tag == 0x0 && p->n_usage < LOCAL_USAGES) {
                p->usage[p->n_usage] = v;
                p->usage_n[p->n_usage] = n;
                p->n_usage++;
            } else if (tag == 0x1) {
                p->umin = v;
                p->umin_n = n;
                p->has_min = true;
            } else if (tag == 0x2) {
                p->umax = v;
                p->umax_n = n;
                p->has_max = true;
            }
        } else {
            return WSH_E_DESC;
        }
    }
    return WSH_OK;
}

wsh_err wsh_hid_kbd_layout_find(const uint8_t *d, uint32_t len, wsh_hid_kbd_layout *out)
{
    wsh_hid_summary s;
    struct kparser p;
    wsh_err e;
    uint32_t total_bits = 0;

    if (!d || !out)
        return WSH_E_PARAM;
    wsh_zero(out, sizeof *out);
    e = wsh_hid_desc_check(d, len, &s);
    if (e != WSH_OK)
        return e;
    wsh_zero(&p, sizeof p);
    e = kparse(&p, d, len);
    if (e != WSH_OK)
        return e;
    if (p.n_mod != 1 || p.n_key != 1 || p.bad || p.mod_id != p.key_id)
        return WSH_E_UNSUPPORTED;
    for (uint32_t i = 0; i < p.n_ids; i++)
        if (p.rep[i].id == p.key_id)
            total_bits = p.rep[i].pos;
    uint32_t bytes = (total_bits + 7u) / 8u;
    if (p.mod_off + 8u > bytes * 8u || p.key_off + 8u * p.key_count > bytes * 8u
        || p.mod_off % 8u || p.key_off % 8u || bytes == 0 || bytes > 0xFFFFu)
        return WSH_E_UNSUPPORTED;
    out->report_id = (uint8_t)p.key_id;
    out->mod_off = p.mod_off;
    out->mod_count = 8;
    out->key_off = p.key_off;
    out->key_size = 8;
    out->key_count = p.key_count;
    out->report_len = bytes;
    return WSH_OK;
}
