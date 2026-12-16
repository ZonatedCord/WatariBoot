/* SPDX-License-Identifier: MIT */
/*
 * Reassembly of 1, 2 and N fragments, its errors, and the message header and CRC.
 * Rules under test [verified: Asahi spi-hid-apple-core.c, facts note 2026-12-14, sections 2, 3].
 */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

/* `remaining` = bytes still to come after this fragment */
static wsh_pkt_hdr hdr(uint16_t offset, uint16_t remaining, uint16_t length)
{
    wsh_pkt_hdr h = { .flags = 1, .device = 2, .offset = offset, .remaining = remaining,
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
            wsh_pkt_hdr h = hdr(off, (uint16_t)(total - off - n), n);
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
    wsh_pkt_hdr h1 = hdr(0, 200, 200);          /* first fragment: total 400 */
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
    CHECK(second(&m, hdr(300, 0, 100)) == WSH_E_PROTO);   /* gap */
    CHECK(second(&m, hdr(100, 200, 100)) == WSH_E_PROTO); /* overlap */
    CHECK(second(&m, hdr(200, 1, 200)) == WSH_E_PROTO);   /* total changed (401) */
    CHECK(second(&m, hdr(200, 0, 199)) == WSH_E_PROTO);   /* total changed (399) */
    h = hdr(200, 0, 200); h.device = 3;
    CHECK(second(&m, h) == WSH_E_PROTO);                  /* device mismatch resets */
    h = hdr(200, 0, 200); h.flags = 3;
    CHECK(second(&m, h) == WSH_E_PROTO);                  /* flags mismatch resets */
    CHECK(second(&m, hdr(200, 200, 0)) == WSH_E_FRAME);   /* no progress */

    /* a new first fragment during a partial message drops it and starts again with itself */
    {
        wsh_pkt_hdr h1 = hdr(0, 200, 200), h2 = hdr(0, 50, 100);
        uint8_t a[246], b[246];
        memset(a, 0xA1, sizeof a); memset(b, 0xB2, sizeof b);
        CHECK(wsh_msg_feed(&m, &h1, a, &done) == WSH_OK && !done && m.got == 200);
        CHECK(wsh_msg_feed(&m, &h2, b, &done) == WSH_OK && !done && m.active);
        CHECK(m.got == 100 && m.total == 150 && buf[0] == 0xB2 && buf[99] == 0xB2);
        h2 = hdr(100, 0, 50);
        CHECK(wsh_msg_feed(&m, &h2, b, &done) == WSH_OK && done && m.total == 150);
    }

    /* after a reset the next message starts clean */
    CHECK(second(&m, hdr(100, 200, 100)) == WSH_E_PROTO);
    h = hdr(0, 0, 100);
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_OK && done && m.total == 100);

    h = hdr(100, 0, 100);                                 /* starts in the middle */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_PROTO);
    h = hdr(0, 513 - 246, 246);                           /* total 513: over the buffer */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_FRAME && !m.active);
    h = hdr(0, 5, 0);                                     /* empty first fragment, more to come */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_FRAME && !m.active);
    h = hdr(0, 0, 100);                                   /* usable again */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_OK && done);

    CHECK(wsh_msg_init(&m, NULL, 1) == WSH_E_PARAM);
    CHECK(wsh_msg_init(&m, buf, 0) == WSH_E_PARAM);
    CHECK(wsh_msg_init(&m, buf, sizeof buf) == WSH_OK);
    h = hdr(0, 0, 1);
    CHECK(wsh_msg_feed(&m, &h, NULL, &done) == WSH_E_PARAM);
    CHECK(wsh_msg_feed(NULL, &h, d, &done) == WSH_E_PARAM);
}

/* A message over 0xFFFF bytes is rejected even when the buffer would be large enough. */
static void test_over_ffff(void)
{
    static uint8_t big[0x20000];
    uint8_t d[246] = { 0 };
    wsh_msg m;
    bool done;

    CHECK(wsh_msg_init(&m, big, sizeof big) == WSH_OK);
    wsh_pkt_hdr h = hdr(0, 0xffff - 245, 246);            /* 246 + 0xFF0A = 0x10000 */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_FRAME && !m.active);
    h = hdr(0, 0xffff - 246, 246);                        /* exactly 0xFFFF: accepted */
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_OK && !done && m.active && m.total == 0xffff);
    /* a continuation whose sum passes 0xFFFF is a mismatch of the declared total */
    h = hdr(246, 0xffff - 246 - 246 + 1, 246);
    CHECK(wsh_msg_feed(&m, &h, d, &done) == WSH_E_PROTO && !m.active);
}

/* ---- message header and CRC -------------------------------------------------------- */

static void test_message(void)
{
    const wsh_wire *w = &wsh_wire_apple;
    /* built by hand: header 20 01 00 | id 07 | rsplen 0000 | length 0003, payload 01 02 03,
     * message CRC 0x42EF little-endian over those 11 bytes (computed independently). */
    const uint8_t want[13] = { 0x20, 0x01, 0x00, 0x07, 0x00, 0x00, 0x03, 0x00,
                               0x01, 0x02, 0x03, 0xEF, 0x42 };
    const uint8_t pl[3] = { 1, 2, 3 };
    uint8_t out[32], bad[13];
    uint32_t total = 0;
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x01, .type2 = 0, .id = 7, .rsplen = 0,
                      .length = 3 }, got;
    const uint8_t *p;

    CHECK(wsh_msg_build(w, &h, pl, out, sizeof out, &total) == WSH_OK);
    CHECK(total == 3u + 10u && memcmp(out, want, sizeof want) == 0);   /* total = length + 10 */
    CHECK(wsh_msg_parse(w, want, sizeof want, &got, &p) == WSH_OK);
    CHECK(got.type0 == 0x20 && got.type1 == 1 && got.type2 == 0 && got.id == 7
          && got.rsplen == 0 && got.length == 3 && p == want + 8 && memcmp(p, pl, 3) == 0);

    /* a flipped bit in the header, the payload or the CRC is caught */
    for (unsigned bit = 0; bit < 13 * 8; bit++) {
        memcpy(bad, want, sizeof bad);
        bad[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        wsh_err e = wsh_msg_parse(w, bad, sizeof bad, &got, &p);
        /* a flip in the length field breaks the length rule first, any other the CRC */
        CHECK(e == WSH_E_CRC || e == WSH_E_FRAME);
    }
    /* length and size must agree */
    CHECK(wsh_msg_parse(w, want, 12, &got, &p) == WSH_E_FRAME);
    CHECK(wsh_msg_parse(w, want, 9, &got, &p) == WSH_E_FRAME);
    CHECK(wsh_msg_parse(w, want, 10, &got, &p) == WSH_E_FRAME);
    CHECK(wsh_msg_parse(w, want, 0, &got, &p) == WSH_E_FRAME);

    /* A message may be longer than length + 10 (the source accepts payload_len + 10 <= total):
     * the message CRC is then the LAST two bytes of the whole message and covers everything
     * before them, the padding included [verified: Asahi spihid_verify_msg]. */
    {
        uint8_t pad[15];
        uint16_t c;
        memcpy(pad, want, 11);
        pad[11] = 0xAA; pad[12] = 0x55;
        c = wsh_crc16_calc(&w->crc, pad, 13);
        pad[13] = (uint8_t)c; pad[14] = (uint8_t)(c >> 8);
        CHECK(wsh_msg_parse(w, pad, sizeof pad, &got, &p) == WSH_OK);
        CHECK(got.length == 3 && p == pad + 8 && memcmp(p, pl, 3) == 0);
        pad[12] ^= 1;                                    /* a padding bit: the CRC catches it */
        CHECK(wsh_msg_parse(w, pad, sizeof pad, &got, &p) == WSH_E_CRC);
        /* the CRC of the exact-length message does not sit at the end of the longer one
         * (the CRC of "message + its own CRC" is 0, so the last two bytes must not be 0) */
        memcpy(pad, want, 13); pad[13] = 0x01; pad[14] = 0;
        CHECK(wsh_msg_parse(w, pad, sizeof pad, &got, &p) == WSH_E_CRC);
    }

    /* an empty payload: a 10-byte message */
    h.length = 0; h.id = 255; h.rsplen = 0x0200;
    CHECK(wsh_msg_build(w, &h, NULL, out, sizeof out, &total) == WSH_OK && total == 10);
    CHECK(out[4] == 0x00 && out[5] == 0x02);                           /* rsplen LE */
    CHECK(wsh_msg_parse(w, out, total, &got, &p) == WSH_OK
          && got.id == 255 && got.rsplen == 0x0200 && got.length == 0);
    /* length 0 parses (the caller decides it is nothing to process) */

    /* params */
    CHECK(wsh_msg_build(w, &h, NULL, out, 9, &total) == WSH_E_PARAM);  /* cap too small */
    h.length = 1;
    CHECK(wsh_msg_build(w, &h, NULL, out, sizeof out, &total) == WSH_E_PARAM);
    CHECK(wsh_msg_build(NULL, &h, pl, out, sizeof out, &total) == WSH_E_PARAM);
    CHECK(wsh_msg_parse(w, NULL, 13, &got, &p) == WSH_E_PARAM);
}

/* A two-fragment message end to end: build, fragment, encode, decode, reassemble, parse. */
static void test_message_through_packets(void)
{
    const wsh_wire *w = &wsh_wire_apple;
    uint8_t pl[300], msg[400], buf[400], pkt[WSH_PKT_SIZE];
    uint32_t s = TEST_SEED, total, off = 0;
    wsh_msg_hdr h = { .type0 = 0x10, .type1 = 0x01, .type2 = 0, .id = 1, .length = 300 }, got;
    wsh_msg m;
    bool done = false;
    const uint8_t *d, *p;
    wsh_pkt_hdr ph, rx;

    for (unsigned i = 0; i < sizeof pl; i++)
        pl[i] = (uint8_t)rnd(&s);
    CHECK(wsh_msg_build(w, &h, pl, msg, sizeof msg, &total) == WSH_OK && total == 310);
    CHECK(wsh_msg_init(&m, buf, sizeof buf) == WSH_OK);
    while (off < total) {
        uint32_t n = total - off > w->data_size ? w->data_size : total - off;
        ph = (wsh_pkt_hdr){ .flags = w->flag[WSH_FLAG_READ], .device = w->dev[WSH_DEV_KEYBOARD],
                            .offset = (uint16_t)off, .remaining = (uint16_t)(total - off - n),
                            .length = (uint16_t)n };
        CHECK(wsh_pkt_encode(w, &ph, msg + off, pkt) == WSH_OK);
        CHECK(wsh_pkt_decode(w, pkt, &rx, &d) == WSH_OK);
        CHECK(wsh_msg_feed(&m, &rx, d, &done) == WSH_OK);
        off += n;
    }
    CHECK(done && m.total == total);
    CHECK(wsh_msg_parse(w, buf, m.total, &got, &p) == WSH_OK && got.length == 300
          && memcmp(p, pl, 300) == 0);
}

int main(void)
{
    test_fragments();
    test_errors();
    test_over_ffff();
    test_message();
    test_message_through_packets();
    printf("test_core_msg: ok\n");
    return 0;
}
