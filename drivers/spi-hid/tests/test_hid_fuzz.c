/* SPDX-License-Identifier: MIT */
/* Fixed-seed fuzz of the report descriptor check; run under ASan and UBSan. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_hid.h"

static uint32_t n_ok, n_bad, n_lay, n_unsup;

/* The input sits in a buffer of exactly its size, so ASan sees any read past `len`. */
static void one(const uint8_t *src, uint32_t len)
{
    uint8_t *d = malloc(len ? len : 1);
    wsh_hid_summary s;

    CHECK(d);
    memcpy(d, src, len);
    wsh_hid_kbd_layout l;
    wsh_err e = wsh_hid_desc_check(d, len, &s);
    wsh_err el;

    memset(&l, 0xAA, sizeof l);
    el = wsh_hid_kbd_layout_find(d, len, &l);
    if (el == WSH_OK) {                    /* every offset inside the report, byte aligned, id byte first */
        uint32_t bits = l.report_len * 8u;

        CHECK(e == WSH_OK && l.report_len >= 1 && l.report_len <= 0xFFFFu);
        CHECK(l.mod_count == 8 && l.key_size == 8 && l.key_count >= 1);
        CHECK(l.mod_off % 8 == 0 && l.key_off % 8 == 0);
        CHECK(l.mod_off <= bits - 8 && l.key_off <= bits && l.key_count <= (bits - l.key_off) / 8);
        CHECK(l.report_id == 0 || (l.mod_off >= 8 && l.key_off >= 8));
        CHECK(l.mod_off + 8 <= l.key_off || l.key_off + 8 * l.key_count <= l.mod_off);   /* no overlap */
        n_lay++;
    } else {
        CHECK((el == WSH_E_DESC) == (e == WSH_E_DESC) && (el == WSH_E_DESC || el == WSH_E_UNSUPPORTED));
        CHECK(l.report_id == 0 && l.mod_off == 0 && l.mod_count == 0 && l.key_off == 0
              && l.key_size == 0 && l.key_count == 0 && l.report_len == 0);
        if (el == WSH_E_UNSUPPORTED)
            n_unsup++;
    }
    CHECK(e == WSH_OK || e == WSH_E_DESC);
    if (e == WSH_OK) {
        CHECK(s.n_top >= 1 && s.n_top <= WSH_HID_TOP_MAX);
        CHECK(s.max_input_bytes <= WSH_HID_REPORT_BITS_MAX / 8);
        n_ok++;
    } else {
        CHECK(s.n_top == 0 && s.max_input_bytes == 0 && !s.uses_report_ids);
        n_bad++;
    }
    free(d);
}

int main(void)
{
    /* item prefixes the parser acts on: main, global, local, long */
    static const uint8_t pre[] = {
        0xA1, 0xC0, 0x81, 0x91, 0xB1, 0x05, 0x75, 0x85, 0x95, 0xA4, 0xB4, 0x09, 0x0B,
        0x15, 0x77, 0x97, 0xFE,
    };
    static const uint8_t size_of[4] = { 0, 1, 2, 4 };
    uint32_t s = TEST_SEED;
    uint8_t d[WSH_DESC_MAX + 16];

    /* pure noise */
    for (int i = 0; i < 100000; i++) {
        uint32_t len = rnd(&s) % sizeof d;
        for (uint32_t k = 0; k < len; k++)
            d[k] = (uint8_t)rnd(&s);
        one(d, len);
    }
    /* well-shaped item streams, inside a collection, then sometimes damaged */
    for (int i = 0; i < 200000; i++) {
        uint32_t len = 0, items = rnd(&s) % 40;
        d[len++] = 0xA1; d[len++] = 0x01;
        for (uint32_t k = 0; k < items; k++) {
            uint8_t p = pre[rnd(&s) % sizeof pre];
            if (p == 0xFE) {
                d[len++] = p; d[len++] = 1; d[len++] = 0; d[len++] = 0;
                continue;
            }
            d[len++] = p;
            for (uint8_t n = 0; n < size_of[p & 3]; n++)
                d[len++] = n ? 0 : (uint8_t)(1 + rnd(&s) % 16);
        }
        d[len++] = 0xC0;
        if (i & 1) {
            d[rnd(&s) % len] ^= (uint8_t)(1u << (rnd(&s) % 8));
            if (i & 2)
                len = rnd(&s) % (len + 1);
        }
        one(d, len);
    }
    /* mutated keyboard descriptors: a layout must survive or fail closed, with offsets inside the report */
    static const uint8_t base[2][64] = {
        { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
          0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65,
          0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0 },
        { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00, 0x25, 0x01,
          0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00,
          0x25, 0x65, 0x05, 0x07, 0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0 },
    };
    static const uint32_t base_len[2] = { 45, 47 };
    for (int i = 0; i < 300000; i++) {
        uint32_t w = rnd(&s) & 1, len = base_len[w];
        uint8_t m[64 + 16];

        memcpy(m, base[w], len);
        for (uint32_t k = rnd(&s) % 4; k; k--) {
            uint32_t at = rnd(&s) % len;
            if (rnd(&s) & 1)
                m[at] ^= (uint8_t)(1u << (rnd(&s) % 8));
            else
                m[at] = (uint8_t)rnd(&s);
        }
        if (rnd(&s) % 8 == 0)
            len = rnd(&s) % (len + 1);
        one(m, len);
    }
    CHECK(n_ok > 1000 && n_bad > 1000 && n_lay > 1000 && n_unsup > 1000);
    printf("test_hid_fuzz: ok\n");
    return 0;
}
