/* SPDX-License-Identifier: MIT */
/* Fixed-seed fuzz of the report descriptor check; run under ASan and UBSan. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_hid.h"

static uint32_t n_ok, n_bad;

/* The input sits in a buffer of exactly its size, so ASan sees any read past `len`. */
static void one(const uint8_t *src, uint32_t len)
{
    uint8_t *d = malloc(len ? len : 1);
    wsh_hid_summary s;

    CHECK(d);
    memcpy(d, src, len);
    wsh_err e = wsh_hid_desc_check(d, len, &s);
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
    CHECK(n_ok > 1000 && n_bad > 1000);
    printf("test_hid_fuzz: ok\n");
    return 0;
}
