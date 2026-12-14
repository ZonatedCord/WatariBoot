/* SPDX-License-Identifier: MIT */
/* Reassembly of 1, 2 and N fragments, and its errors. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

static wsh_pkt_hdr hdr(uint16_t offset, uint16_t total, uint16_t length)
{
    wsh_pkt_hdr h = { .flags = 1, .device = 2, .offset = offset, .remaining = total,
                      .length = length };
    return h;
}

static void test_fragments(void)
{
    uint8_t src[1000], buf[1000];
    uint32_t s = TEST_SEED;
    wsh_msg m;
    bool done;

    for (int i = 0; i < 1000; i++)
        src[i] = (uint8_t)rnd(&s);
    CHECK(wsh_msg_init(&m, buf, sizeof buf) == WSH_OK);
    /* 1, 2 and N fragments, including a message that fills the buffer and an empty one */
    const uint16_t totals[] = { 0, 1, 246, 247, 492, 1000 };
    for (unsigned t = 0; t < sizeof totals / sizeof totals[0]; t++) {
        uint16_t total = totals[t], off = 0;
        memset(buf, 0, sizeof buf);
        do {
            uint16_t n = (uint16_t)(total - off > 246 ? 246 : total - off);
            wsh_pkt_hdr h = hdr(off, total, n);
            CHECK(wsh_msg_feed(&m, &h, src + off, &done) == WSH_OK);
            off = (uint16_t)(off + n);
            CHECK(done == (off == total));
        } while (off < total);
        CHECK(m.total == total && memcmp(buf, src, total) == 0);
    }
}

static wsh_err second(wsh_msg *m, wsh_pkt_hdr h2)
{
    uint8_t d[246] = { 0 };
    wsh_pkt_hdr h1 = hdr(0, 400, 200);
    bool done;

    CHECK(wsh_msg_feed(m, &h1, d, &done) == WSH_OK && !done);
    wsh_err e = wsh_msg_feed(m, &h2, d, &done);
    CHECK(!done);
    CHECK(!m->active); /* every error drops the partial message */
    return e;
}

static void test_errors(void)
{
    uint8_t buf[512], d[246] = { 0 };
    wsh_msg m;
    bool done;
    wsh_pkt_hdr h;

    CHECK(wsh_msg_init(&m, buf, sizeof buf) == WSH_OK);
    CHECK(second(&m, hdr(0, 400, 200)) == WSH_E_PROTO);   /* repeated */
    CHECK(second(&m, hdr(300, 400, 100)) == WSH_E_PROTO); /* gap */
    CHECK(second(&m, hdr(100, 400, 100)) == WSH_E_PROTO); /* overlap */
    CHECK(second(&m, hdr(200, 401, 200)) == WSH_E_PROTO); /* total changed */
    h = hdr(200, 400, 200); h.device = 3;
    CHECK(second(&m, h) == WSH_E_PROTO);
    h = hdr(200, 400, 200); h.flags = 3;
    CHECK(second(&m, h) == WSH_E_PROTO);
    CHECK(second(&m, hdr(200, 400, 201)) == WSH_E_FRAME); /* over the total */
    CHECK(second(&m, hdr(200, 400, 0)) == WSH_E_FRAME);   /* no progress */

    h = hdr(100, 200, 100);                               /* starts in the middle */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_PROTO);
    h = hdr(0, 513, 246);                                 /* larger than the buffer */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_FRAME && !m.active);
    h = hdr(0, 100, 101);
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_FRAME);
    h = hdr(0, 100, 100);                                 /* usable again */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_OK && done);

    CHECK(wsh_msg_init(&m, NULL, 1) == WSH_E_PARAM);
    CHECK(wsh_msg_init(&m, buf, 0) == WSH_E_PARAM);
    CHECK(wsh_msg_init(&m, buf, sizeof buf) == WSH_OK);
    h = hdr(0, 1, 1);
    CHECK(wsh_msg_feed(&m, &h, NULL, &done) == WSH_E_PARAM);
    CHECK(wsh_msg_feed(NULL, &h, d, &done) == WSH_E_PARAM);
}

int main(void)
{
    test_fragments();
    test_errors();
    printf("test_core_msg: ok\n");
    return 0;
}
