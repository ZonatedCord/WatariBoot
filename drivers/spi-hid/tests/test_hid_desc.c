/* SPDX-License-Identifier: MIT */
/* Report descriptor check. Example descriptors: HID 1.11, Appendix B.1 and B.2. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_hid.h"

static const uint8_t kbd[] = {
    0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x05, 0x07, 0x19, 0xE0, 0x29, 0xE7, 0x15, 0x00,
    0x25, 0x01, 0x75, 0x01, 0x95, 0x08, 0x81, 0x02, 0x95, 0x01, 0x75, 0x08, 0x81, 0x01,
    0x95, 0x05, 0x75, 0x01, 0x05, 0x08, 0x19, 0x01, 0x29, 0x05, 0x91, 0x02, 0x95, 0x01,
    0x75, 0x03, 0x91, 0x01, 0x95, 0x06, 0x75, 0x08, 0x15, 0x00, 0x25, 0x65, 0x05, 0x07,
    0x19, 0x00, 0x29, 0x65, 0x81, 0x00, 0xC0,
};
static const uint8_t mouse[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00, 0x05, 0x09, 0x19, 0x01,
    0x29, 0x03, 0x15, 0x00, 0x25, 0x01, 0x95, 0x03, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01,
    0x75, 0x05, 0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x02, 0x81, 0x06, 0xC0, 0xC0,
};

static wsh_err check(const uint8_t *d, uint32_t len)
{
    wsh_hid_summary s;
    return wsh_hid_desc_check(d, len, &s);
}

#define BAD(...) do { const uint8_t d_[] = { __VA_ARGS__ }; \
    CHECK(check(d_, sizeof d_) == WSH_E_DESC); } while (0)
#define GOOD(...) do { const uint8_t d_[] = { __VA_ARGS__ }; \
    CHECK(check(d_, sizeof d_) == WSH_OK); } while (0)

static void test_examples(void)
{
    wsh_hid_summary s;

    CHECK(wsh_hid_desc_check(kbd, sizeof kbd, &s) == WSH_OK);
    CHECK(!s.uses_report_ids && s.max_input_bytes == 8 && s.n_top == 1);
    CHECK(s.top[0].page == WSH_HID_PAGE_GENERIC_DESKTOP);
    CHECK(s.top[0].usage == WSH_HID_USAGE_KEYBOARD);

    CHECK(wsh_hid_desc_check(mouse, sizeof mouse, &s) == WSH_OK);
    CHECK(s.max_input_bytes == 3 && s.n_top == 1 && s.top[0].usage == WSH_HID_USAGE_MOUSE);
}

static void test_report_ids(void)
{
    /* two top-level collections, IDs 1 and 2; a 32-bit usage carries its own page */
    const uint8_t d[] = {
        0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0x85, 0x01, 0x75, 0x08, 0x95, 0x03, 0x81, 0x02,
        0x95, 0x02, 0x81, 0x02, 0xC0,
        0x0B, 0x01, 0x00, 0x0C, 0x00, 0xA1, 0x01, 0x85, 0x02, 0x75, 0x10, 0x95, 0x01,
        0x81, 0x02, 0x75, 0x08, 0x95, 0x40, 0xB1, 0x02, 0xC0,
    };
    wsh_hid_summary s;

    CHECK(wsh_hid_desc_check(d, sizeof d, &s) == WSH_OK);
    CHECK(s.uses_report_ids && s.max_input_bytes == 5 && s.n_top == 2);
    CHECK(s.top[1].page == 0x0C && s.top[1].usage == 0x01);
}

static void test_malformed(void)
{
    /* every truncation of a good descriptor is rejected: the collection stays open */
    for (uint32_t n = 0; n < sizeof kbd; n++)
        CHECK(check(kbd, n) == WSH_E_DESC);
    BAD(0xA1, 0x01);                                  /* open collection */
    BAD(0xC0);                                        /* end without start */
    BAD(0xA1, 0x01, 0xC0, 0xC0);
    BAD(0xA1, 0x01, 0xC0, 0x26, 0xFF);                /* short item past the end */
    BAD(0xA1, 0x01, 0xC0, 0xFE);                      /* long item past the end */
    BAD(0xA1, 0x01, 0xC0, 0xFE, 0x02, 0xF0, 0x00);
    GOOD(0xA1, 0x01, 0xFE, 0x02, 0xF0, 0x00, 0x00, 0xC0);
    BAD(0x75, 0x08, 0x95, 0x01, 0x81, 0x02);          /* report data outside a collection */
    BAD(0xA1, 0x01, 0x85, 0x00, 0xC0);                /* Report ID 0 is reserved */
    BAD(0xA1, 0x01, 0x86, 0x00, 0x01, 0xC0);          /* Report ID over one byte */
    BAD(0xA1, 0x01, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0x85, 0x01, 0x81, 0x02, 0xC0);
    BAD(0xA1, 0x01, 0xB4, 0xC0);                      /* Pop without Push */
    GOOD(0xA1, 0x01, 0xA4, 0xB4, 0xC0);
    BAD(0xA1, 0x01, 0xA4, 0xA4, 0xA4, 0xA4, 0xA4, 0xC0);
    BAD(0x0C, 0, 0, 0, 0);                            /* reserved item type */
    BAD(0x74, 0xA1, 0x01, 0xD4, 0xC0);                /* reserved global tag */
    BAD(0xA1, 0x01, 0xD0, 0xC0);                      /* reserved main tag */
    BAD(0x05, 0x01);                                  /* no collection at all */
    /* a report over the size limit, and a size x count that overflows 32 bits */
    BAD(0xA1, 0x01, 0x75, 0x08, 0x96, 0x01, 0x10, 0x81, 0x02, 0xC0);
    BAD(0xA1, 0x01, 0x77, 0x00, 0x00, 0x01, 0x00, 0x97, 0x00, 0x00, 0x01, 0x00,
        0x81, 0x02, 0xC0);
}

static void test_limits(void)
{
    uint8_t d[WSH_DESC_MAX + 1];
    uint32_t n = 0;

    /* exactly at the cap (empty collection padded with Logical Minimum items), one over */
    d[n++] = 0xA1; d[n++] = 0x01;
    while (n < WSH_DESC_MAX - 2) { d[n++] = 0x15; d[n++] = 0x00; }
    d[n++] = 0x14; d[n++] = 0xC0;
    CHECK(n == WSH_DESC_MAX && check(d, n) == WSH_OK);
    d[n - 1] = 0x14; d[n++] = 0xC0;
    CHECK(check(d, n) == WSH_E_DESC);

    /* nesting depth */
    for (uint32_t depth = WSH_HID_DEPTH_MAX; depth <= WSH_HID_DEPTH_MAX + 1; depth++) {
        n = 0;
        for (uint32_t i = 0; i < depth; i++) { d[n++] = 0xA1; d[n++] = 0x01; }
        for (uint32_t i = 0; i < depth; i++) d[n++] = 0xC0;
        CHECK(check(d, n) == (depth > WSH_HID_DEPTH_MAX ? WSH_E_DESC : WSH_OK));
    }
    /* top-level collections and distinct Report IDs */
    for (uint32_t tops = WSH_HID_TOP_MAX; tops <= WSH_HID_TOP_MAX + 1; tops++) {
        n = 0;
        for (uint32_t i = 0; i < tops; i++) { d[n++] = 0xA1; d[n++] = 0x01; d[n++] = 0xC0; }
        CHECK(check(d, n) == (tops > WSH_HID_TOP_MAX ? WSH_E_DESC : WSH_OK));
    }
    for (uint32_t ids = WSH_HID_IDS_MAX; ids <= WSH_HID_IDS_MAX + 1; ids++) {
        n = 0;
        d[n++] = 0xA1; d[n++] = 0x01;
        for (uint32_t i = 1; i <= ids; i++) {
            d[n++] = 0x85; d[n++] = (uint8_t)i; d[n++] = 0x81; d[n++] = 0x02;
        }
        d[n++] = 0xC0;
        CHECK(check(d, n) == (ids > WSH_HID_IDS_MAX ? WSH_E_DESC : WSH_OK));
    }
}

static void test_params(void)
{
    wsh_hid_summary s;

    CHECK(wsh_hid_desc_check(NULL, 4, &s) == WSH_E_PARAM);
    CHECK(wsh_hid_desc_check(kbd, sizeof kbd, NULL) == WSH_E_PARAM);
    s.n_top = 7;
    CHECK(wsh_hid_desc_check(kbd, sizeof kbd - 1, &s) == WSH_E_DESC && s.n_top == 0);
}

static void test_frame_for_vhf(void)
{
    const uint8_t rep[8] = { 0, 0, 4, 0, 0, 0, 0, 0 };
    uint8_t out[9];
    uint32_t n = 99;
    wsh_hid_summary s = { 0 };

    CHECK(wsh_hid_frame_for_vhf(&s, false, 5, rep, 8, out, sizeof out, &n) == WSH_OK);
    CHECK(n == 8 && memcmp(out, rep, 8) == 0);
    CHECK(wsh_hid_frame_for_vhf(&s, true, 5, rep, 8, out, sizeof out, &n) == WSH_OK);
    CHECK(n == 9 && out[0] == 5 && memcmp(out + 1, rep, 8) == 0);
    s.uses_report_ids = true; /* the report already starts with its ID */
    CHECK(wsh_hid_frame_for_vhf(&s, true, 5, rep, 8, out, sizeof out, &n) == WSH_OK);
    CHECK(n == 8 && memcmp(out, rep, 8) == 0);

    s.uses_report_ids = false;
    memset(out, 0xEE, sizeof out);
    CHECK(wsh_hid_frame_for_vhf(&s, true, 5, rep, 8, out, 8, &n) == WSH_E_PARAM);
    CHECK(out[0] == 0xEE && n == 8);
    CHECK(wsh_hid_frame_for_vhf(&s, false, 0, rep, 0, out, 9, &n) == WSH_E_PARAM);
    CHECK(wsh_hid_frame_for_vhf(NULL, false, 0, rep, 8, out, 9, &n) == WSH_E_PARAM);
    CHECK(wsh_hid_frame_for_vhf(&s, false, 0, NULL, 8, out, 9, &n) == WSH_E_PARAM);
}

int main(void)
{
    test_examples();
    test_report_ids();
    test_malformed();
    test_limits();
    test_params();
    test_frame_for_vhf();
    printf("test_hid_desc: ok\n");
    return 0;
}
