/* SPDX-License-Identifier: MIT */
/*
 * Input reports after discovery: the pure parser and the packet pump.
 * Rules under test [verified: Asahi spi-hid-apple-core.c, spihid_process_message and
 * spihid_process_input_report: packet flag 0x20, message type0 0x10, payload length > 0,
 * device 1 is the keyboard; the payload is handed on as the HID report].
 */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

static const wsh_wire *W = &wsh_wire_apple;

static uint32_t build(uint8_t *m, uint32_t cap, uint8_t t0, uint8_t t1, const uint8_t *pl,
                      uint16_t len)
{
    uint32_t total;
    wsh_msg_hdr h = { .type0 = t0, .type1 = t1, .type2 = 0, .id = 3, .length = len };

    CHECK(wsh_msg_build(W, &h, pl, m, cap, &total) == WSH_OK);
    return total;
}

static void put_pkt(uint8_t *pkt, uint8_t flags, uint8_t dev, uint16_t off, uint16_t rem,
                    const uint8_t *data, uint16_t len)
{
    wsh_pkt_hdr h = { .flags = flags, .device = dev, .offset = off, .remaining = rem,
                      .length = len };
    CHECK(wsh_pkt_encode(W, &h, data, pkt) == WSH_OK);
}

#define RD W->flag[WSH_FLAG_READ]
#define WR W->flag[WSH_FLAG_WRITE]
#define KB W->dev[WSH_DEV_KEYBOARD]

static void test_report(void)
{
    static const uint8_t rep[8] = { 0x02, 0, 0x04, 0x05, 0, 0, 0, 0 };
    uint8_t m[64], bad[64];
    const uint8_t *r = (const uint8_t *)1;
    uint32_t len = 99, total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);

    CHECK(wsh_input_report(W, RD, KB, m, total, &r, &len) == WSH_OK);
    CHECK(r == m + 8 && len == 8 && memcmp(r, rep, 8) == 0);

    /* the keyboard report type1 is not looked at (the source does not either) */
    total = build(m, sizeof m, 0x10, 0x77, rep, sizeof rep);
    CHECK(wsh_input_report(W, RD, KB, m, total, &r, &len) == WSH_OK && len == 8);

    /* padded message: CRC at the end, the payload stays the declared one */
    {
        uint8_t p[40];
        uint32_t t = build(p, sizeof p, 0x10, 0x01, rep, sizeof rep);
        uint16_t c;
        p[t - 2] = 0xEE; p[t - 1] = 0xDD;                 /* two padding bytes after the payload */
        c = wsh_crc16_calc(&W->crc, p, t);
        p[t] = (uint8_t)c; p[t + 1] = (uint8_t)(c >> 8);
        CHECK(wsh_input_report(W, RD, KB, p, t + 2, &r, &len) == WSH_OK);
        CHECK(r == p + 8 && len == 8);
    }

    /* everything else is refused, and the outputs are cleared */
#define REFUSED(e, ...) do { r = (const uint8_t *)1; len = 99; \
    CHECK(wsh_input_report(__VA_ARGS__, &r, &len) == (e)); CHECK(r == NULL && len == 0); } while (0)
    total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);
    REFUSED(WSH_E_UNSUPPORTED, W, WR, KB, m, total);                       /* a reply, not input */
    REFUSED(WSH_E_UNSUPPORTED, W, 0x77, KB, m, total);
    REFUSED(WSH_E_UNSUPPORTED, W, RD, W->dev[WSH_DEV_TRACKPAD], m, total); /* other devices */
    REFUSED(WSH_E_UNSUPPORTED, W, RD, W->dev[WSH_DEV_MGMT], m, total);
    REFUSED(WSH_E_UNSUPPORTED, W, RD, W->dev[WSH_DEV_INFO], m, total);
    total = build(bad, sizeof bad, 0x20, 0x01, rep, sizeof rep);            /* a response type */
    REFUSED(WSH_E_UNSUPPORTED, W, RD, KB, bad, total);
    total = build(bad, sizeof bad, 0x52, 0x01, rep, sizeof rep);
    REFUSED(WSH_E_UNSUPPORTED, W, RD, KB, bad, total);
    total = build(bad, sizeof bad, 0x10, 0x01, NULL, 0);                    /* nothing to process */
    REFUSED(WSH_E_UNSUPPORTED, W, RD, KB, bad, total);

    total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);
    memcpy(bad, m, total);
    bad[9] ^= 1;
    REFUSED(WSH_E_CRC, W, RD, KB, bad, total);                              /* message CRC */
    memcpy(bad, m, total);
    bad[6] = 200;                                                           /* length too big */
    REFUSED(WSH_E_FRAME, W, RD, KB, bad, total);
    REFUSED(WSH_E_FRAME, W, RD, KB, m, 9);                                  /* shorter than 10 */
    REFUSED(WSH_E_FRAME, W, RD, KB, m, 0);
    REFUSED(WSH_E_PARAM, NULL, RD, KB, m, total);
    REFUSED(WSH_E_PARAM, W, RD, KB, NULL, total);
    CHECK(wsh_input_report(W, RD, KB, m, total, NULL, &len) == WSH_E_PARAM);
    CHECK(wsh_input_report(W, RD, KB, m, total, &r, NULL) == WSH_E_PARAM);
#undef REFUSED
}

static void test_pump(void)
{
    static wsh_input in;
    static const uint8_t rep[8] = { 0, 0, 0x1E, 0, 0, 0, 0, 0 };
    uint8_t m[400], big[300], pkt[WSH_PKT_SIZE];
    const uint8_t *r;
    uint32_t len, total;
    uint32_t s = TEST_SEED;

    CHECK(wsh_input_init(&in) == WSH_OK && wsh_input_init(NULL) == WSH_E_PARAM);

    /* one packet, one report */
    total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);
    put_pkt(pkt, RD, KB, 0, 0, m, (uint16_t)total);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK);
    CHECK(r && len == 8 && memcmp(r, rep, 8) == 0 && r >= pkt && r + len <= pkt + WSH_PKT_SIZE);

    /* packets that carry no keyboard report: ignored, no error, no report */
    put_pkt(pkt, WR, KB, 0, 0, m, (uint16_t)total);                         /* a reply */
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL && len == 0);
    put_pkt(pkt, RD, W->dev[WSH_DEV_TRACKPAD], 0, 0, m, (uint16_t)total);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    put_pkt(pkt, RD, W->dev[WSH_DEV_MGMT], 0, 0, W->boot, 4);               /* a boot packet */
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    put_pkt(pkt, RD, KB, 0, 0, W->boot, 3);                                 /* short packet */
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    {
        uint8_t st[5] = { 0xE0, 0, 0, 0, 0 }, t2;
        t2 = (uint8_t)build(m, sizeof m, 0x10, 0xE0, st, sizeof st);
        put_pkt(pkt, RD, W->dev[WSH_DEV_MGMT], 0, 0, m, t2);                /* status message */
        CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    }

    /* packet CRC and message CRC errors are reported */
    total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);
    put_pkt(pkt, RD, KB, 0, 0, m, (uint16_t)total);
    pkt[20] ^= 1;
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_E_CRC && r == NULL);
    m[9] ^= 1;
    put_pkt(pkt, RD, KB, 0, 0, m, (uint16_t)total);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_E_CRC && r == NULL);
    CHECK(wsh_input_feed(NULL, W, pkt, &r, &len) == WSH_E_PARAM);
    CHECK(wsh_input_feed(&in, W, NULL, &r, &len) == WSH_E_PARAM);

    /* a report in two fragments, with other devices' packets in between */
    for (unsigned i = 0; i < sizeof big; i++)
        big[i] = (uint8_t)rnd(&s);
    total = build(m, sizeof m, 0x10, 0x01, big, sizeof big);                /* 310 bytes */
    put_pkt(pkt, RD, KB, 0, (uint16_t)(total - 246), m, 246);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    {
        uint8_t other[WSH_PKT_SIZE];
        put_pkt(other, RD, W->dev[WSH_DEV_TRACKPAD], 0, 20, m, 30);         /* a trackpad fragment */
        CHECK(wsh_input_feed(&in, W, other, &r, &len) == WSH_OK && r == NULL);
        put_pkt(other, RD, KB, 0, 0, m, 0);                                 /* nothing at all */
        CHECK(wsh_input_feed(&in, W, other, &r, &len) == WSH_OK && r == NULL);
    }
    put_pkt(pkt, RD, KB, 246, 0, m + 246, (uint16_t)(total - 246));
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK);
    CHECK(r && len == sizeof big && memcmp(r, big, sizeof big) == 0);

    /* a gap drops the partial message; the next report works */
    put_pkt(pkt, RD, KB, 0, (uint16_t)(total - 246), m, 246);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r == NULL);
    put_pkt(pkt, RD, KB, 100, 0, m + 100, (uint16_t)(total - 100));
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_E_PROTO && r == NULL);
    total = build(m, sizeof m, 0x10, 0x01, rep, sizeof rep);
    put_pkt(pkt, RD, KB, 0, 0, m, (uint16_t)total);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_OK && r && len == 8);

    /* a message larger than the pump's buffer is refused, not truncated */
    put_pkt(pkt, RD, KB, 0, (uint16_t)(WSH_MSG_MAX + 100), m, 200);
    CHECK(wsh_input_feed(&in, W, pkt, &r, &len) == WSH_E_FRAME && r == NULL);
}

int main(void)
{
    test_report();
    test_pump();
    printf("test_core_input: ok\n");
    return 0;
}
