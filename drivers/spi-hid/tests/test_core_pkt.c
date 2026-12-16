/* SPDX-License-Identifier: MIT */
/*
 * Packet framing and CRC (TEST-STRATEGY 4.1). The first test is the flipped payload bit.
 * Layout and constants under test are [verified: Asahi spi-hid-apple-core.c, facts note
 * 2026-12-14]; the golden vectors were built by hand from that layout, not captured.
 */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

static const wsh_wire *W = &wsh_wire_apple;

/* `remaining` = message bytes still to come after this fragment */
static wsh_pkt_hdr hdr(uint16_t offset, uint16_t remaining, uint16_t length)
{
    wsh_pkt_hdr h = { .flags = W->flag[WSH_FLAG_READ], .device = W->dev[WSH_DEV_KEYBOARD],
                      .offset = offset, .remaining = remaining, .length = length };
    return h;
}

static void test_flipped_payload_bit(void)
{
    uint8_t data[10] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10 }, pkt[WSH_PKT_SIZE];
    wsh_pkt_hdr h = hdr(0, 0, 10), got;
    const uint8_t *d;

    CHECK(wsh_pkt_encode(W, &h, data, pkt) == WSH_OK);
    pkt[W->data_off + 3] ^= 0x10;
    CHECK(wsh_pkt_decode(W, pkt, &got, &d) == WSH_E_CRC);
}

/* Published check values of CRC-16 over "123456789": ARC, CCITT-FALSE, MODBUS. */
static void test_crc_vectors(void)
{
    const uint8_t *s = (const uint8_t *)"123456789";
    CHECK(wsh_crc16_calc(&W->crc, s, 9) == 0xBB3D);   /* the profile uses CRC-16/ARC */
    CHECK(wsh_crc16_calc(&wsh_crc_arc, s, 9) == 0xBB3D);
    CHECK(wsh_crc16_calc(&wsh_crc_asm_b, s, 9) == 0x29B1);
    CHECK(wsh_crc16_calc(&wsh_crc_asm_c, s, 9) == 0x4B37);
}

static void roundtrip(const wsh_wire *w, const wsh_pkt_hdr *h, const uint8_t *data)
{
    uint8_t pkt[WSH_PKT_SIZE];
    wsh_pkt_hdr got;
    const uint8_t *d = NULL;

    CHECK(wsh_pkt_encode(w, h, data, pkt) == WSH_OK);
    CHECK(wsh_pkt_decode(w, pkt, &got, &d) == WSH_OK);
    CHECK(got.flags == h->flags && got.device == h->device);
    CHECK(got.offset == h->offset && got.remaining == h->remaining && got.length == h->length);
    CHECK(d == pkt + w->data_off);
    CHECK(h->length == 0 || memcmp(d, data, h->length) == 0);
}

static void random_valid(uint32_t *s, wsh_pkt_hdr *h, uint8_t *data)
{
    h->flags = W->flag[rnd(s) % WSH_FLAG_COUNT];
    h->device = (uint8_t)rnd(s);
    h->length = (uint16_t)(rnd(s) % (W->data_size + 1u));
    h->offset = (uint16_t)(rnd(s) % 1000u);
    h->remaining = (uint16_t)(h->length ? rnd(s) % 1000u : 0u);
    for (uint32_t i = 0; i < W->data_size; i++)
        data[i] = (uint8_t)rnd(s);
}

static void test_roundtrip(void)
{
    uint32_t s = TEST_SEED;
    uint8_t data[WSH_PKT_SIZE];
    wsh_pkt_hdr h;

    h = hdr(0, 0, 0);
    roundtrip(W, &h, NULL);
    memset(data, 0xff, sizeof data);
    h = hdr(0, 0, W->data_size);
    roundtrip(W, &h, data);
    h = hdr(0xffff - 246 - 5, 5, 246);                 /* the largest total, 0xFFFF */
    roundtrip(W, &h, data);
    for (int i = 0; i < 20000; i++) {
        random_valid(&s, &h, data);
        roundtrip(W, &h, data);
    }
}

/* The layout is table data: another profile round-trips too. */
static void test_other_profile(void)
{
    wsh_wire w = wsh_wire_apple;
    uint8_t data[4] = { 9, 8, 7, 6 };
    wsh_pkt_hdr h = hdr(0, 0, 4);

    w.pkt_size = 64; w.data_off = 10; w.data_size = 50; w.crc_off = 60;
    w.flags_off = 9; w.dev_off = 8; w.offset_off = 4; w.remaining_off = 2; w.length_off = 0;
    w.big_endian = true;
    w.crc = wsh_crc_asm_b;
    roundtrip(&w, &h, data);
}

static void test_any_single_bit(void)
{
    uint32_t s = TEST_SEED;
    uint8_t data[WSH_PKT_SIZE], pkt[WSH_PKT_SIZE];
    wsh_pkt_hdr h, got;
    const uint8_t *d;
    const wsh_crc16 *v[] = { &wsh_crc_arc, &wsh_crc_asm_b, &wsh_crc_asm_c };

    /* every bit of one packet, for each CRC variant */
    for (int k = 0; k < 3; k++) {
        wsh_wire w = wsh_wire_apple;
        w.crc = *v[k];
        random_valid(&s, &h, data);
        CHECK(wsh_pkt_encode(&w, &h, data, pkt) == WSH_OK);
        for (uint32_t bit = 0; bit < w.pkt_size * 8u; bit++) {
            pkt[bit / 8] ^= (uint8_t)(1u << (bit % 8));
            wsh_err e = wsh_pkt_decode(&w, pkt, &got, &d);
            CHECK(e == WSH_E_CRC || e == WSH_E_FRAME);
            pkt[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        }
    }
    /* one random bit in 10000 random packets */
    for (int i = 0; i < 10000; i++) {
        random_valid(&s, &h, data);
        CHECK(wsh_pkt_encode(W, &h, data, pkt) == WSH_OK);
        uint32_t bit = rnd(&s) % (W->pkt_size * 8u);
        pkt[bit / 8] ^= (uint8_t)(1u << (bit % 8));
        wsh_err e = wsh_pkt_decode(W, pkt, &got, &d);
        CHECK(e == WSH_E_CRC || e == WSH_E_FRAME);
    }
}

/* A packet with a correct CRC and a bad header, built by hand. */
static wsh_err decode_patched(uint8_t flags, uint16_t off, uint16_t rem, uint16_t len)
{
    uint8_t pkt[WSH_PKT_SIZE] = { 0 };
    wsh_pkt_hdr got;
    const uint8_t *d;

    pkt[W->flags_off] = flags;
    pkt[W->offset_off] = (uint8_t)off;    pkt[W->offset_off + 1] = (uint8_t)(off >> 8);
    pkt[W->remaining_off] = (uint8_t)rem; pkt[W->remaining_off + 1] = (uint8_t)(rem >> 8);
    pkt[W->length_off] = (uint8_t)len;    pkt[W->length_off + 1] = (uint8_t)(len >> 8);
    uint16_t c = wsh_crc16_calc(&W->crc, pkt, W->crc_off);
    pkt[W->crc_off] = (uint8_t)c;         pkt[W->crc_off + 1] = (uint8_t)(c >> 8);
    return wsh_pkt_decode(W, pkt, &got, &d);
}

static void test_frame_errors(void)
{
    uint8_t r = W->flag[WSH_FLAG_READ];
    uint16_t max = W->data_size;

    CHECK(decode_patched(r, 0, 0, max) == WSH_OK);
    CHECK(decode_patched(r, 0, 100, max) == WSH_OK);          /* first of several */
    CHECK(decode_patched(r, 0, 0, (uint16_t)(max + 1)) == WSH_E_FRAME); /* over the data area */
    CHECK(decode_patched(r, 0xffff, 0, 1) == WSH_E_FRAME);    /* total over 0xFFFF */
    CHECK(decode_patched(r, 0xff00, 0x00ff, 1) == WSH_E_FRAME);
    CHECK(decode_patched(r, 0xff00, 0x00fe, 1) == WSH_OK);    /* exactly 0xFFFF */
    CHECK(decode_patched(r, 0, 5, 0) == WSH_E_FRAME);         /* no progress */
    CHECK(decode_patched(r, 0, 0, 0) == WSH_OK);              /* empty single packet */
    CHECK(decode_patched(0x7f, 0, 0, 1) == WSH_E_FRAME);      /* unknown flags */

    uint8_t pkt[WSH_PKT_SIZE], data[1] = { 0 };
    wsh_pkt_hdr h = hdr(0xffff, 1, 1);
    CHECK(wsh_pkt_encode(W, &h, data, pkt) == WSH_E_FRAME);
}

/* The profile values are the sourced ones, and a hand-built packet decodes (golden vector). */
static void test_golden(void)
{
    CHECK(W->pkt_size == 256 && W->data_off == 8 && W->data_size == 246 && W->crc_off == 254);
    CHECK(W->flag[WSH_FLAG_WRITE] == 0x40 && W->flag[WSH_FLAG_READ] == 0x20);
    CHECK(W->dev[WSH_DEV_MGMT] == 0 && W->dev[WSH_DEV_KEYBOARD] == 1
          && W->dev[WSH_DEV_TRACKPAD] == 2 && W->dev[WSH_DEV_INFO] == 0xD0);
    CHECK(WSH_IFACE_MAX == 3);
    CHECK(W->boot[0] == 0xA0 && W->boot[1] == 0x80 && W->boot[2] == 0 && W->boot[3] == 0);
    CHECK(W->status_ok[0] == 0xAC && W->status_ok[1] == 0x27
          && W->status_ok[2] == 0x68 && W->status_ok[3] == 0xD5);
    CHECK(W->timing.cmd_timeout_us == 1000000 && W->timing.change_delay_us == 200);
    CHECK(W->timing.cs_setup_us == 65 && W->timing.cs_hold_us == 65 && W->timing.cs_inactive_us == 250);   /* t8103-j293.dts spi3 */
    CHECK(W->timing.n_pwr == 3
          && W->timing.pwr[0].level == 1 && W->timing.pwr[0].wait_us == 5000
          && W->timing.pwr[1].level == 0 && W->timing.pwr[1].wait_us == 5000
          && W->timing.pwr[2].level == 1 && W->timing.pwr[2].wait_us == 50000);

    /* write, keyboard, offset 0, remain 0, length 4, data DE AD BE EF, CRC 0xF12E at 254 LE.
     * The CRC was computed independently over the first 254 bytes (poly 0xA001 reflected). */
    uint8_t want[WSH_PKT_SIZE] = { 0x40, 0x01, 0x00, 0x00, 0x00, 0x00, 0x04, 0x00,
                                   0xDE, 0xAD, 0xBE, 0xEF }, pkt[WSH_PKT_SIZE], dat[4] =
                                 { 0xDE, 0xAD, 0xBE, 0xEF };
    want[254] = 0x2E; want[255] = 0xF1;
    wsh_pkt_hdr h = { .flags = 0x40, .device = 1, .offset = 0, .remaining = 0, .length = 4 }, got;
    const uint8_t *d;

    CHECK(wsh_pkt_encode(W, &h, dat, pkt) == WSH_OK);
    CHECK(memcmp(pkt, want, sizeof want) == 0);
    CHECK(wsh_pkt_decode(W, want, &got, &d) == WSH_OK);
    CHECK(got.flags == 0x40 && got.device == 1 && got.offset == 0 && got.remaining == 0
          && got.length == 4 && memcmp(d, dat, 4) == 0);

    /* a middle fragment: offset 0x0102, remain 0x0304, length 2: every field little-endian */
    wsh_pkt_hdr f = { .flags = 0x20, .device = 0xD0, .offset = 0x0102, .remaining = 0x0304,
                      .length = 2 };
    CHECK(wsh_pkt_encode(W, &f, dat, pkt) == WSH_OK);
    CHECK(pkt[0] == 0x20 && pkt[1] == 0xD0 && pkt[2] == 0x02 && pkt[3] == 0x01
          && pkt[4] == 0x04 && pkt[5] == 0x03 && pkt[6] == 0x02 && pkt[7] == 0x00);
}

static void test_params(void)
{
    uint8_t pkt[WSH_PKT_SIZE] = { 0 }, data[1] = { 0 };
    wsh_pkt_hdr h = hdr(0, 1, 1);
    const uint8_t *d;
    wsh_wire bad = wsh_wire_apple;

    CHECK(wsh_pkt_encode(NULL, &h, data, pkt) == WSH_E_PARAM);
    CHECK(wsh_pkt_encode(W, NULL, data, pkt) == WSH_E_PARAM);
    CHECK(wsh_pkt_encode(W, &h, NULL, pkt) == WSH_E_PARAM);
    CHECK(wsh_pkt_encode(W, &h, data, NULL) == WSH_E_PARAM);
    CHECK(wsh_pkt_decode(W, NULL, &h, &d) == WSH_E_PARAM);
    CHECK(wsh_pkt_decode(W, pkt, NULL, &d) == WSH_E_PARAM);
    CHECK(wsh_pkt_decode(W, pkt, &h, NULL) == WSH_E_PARAM);
    bad.crc_off = WSH_PKT_SIZE - 1;
    CHECK(wsh_pkt_encode(&bad, &h, data, pkt) == WSH_E_PARAM);
    bad = wsh_wire_apple;
    bad.data_size = WSH_PKT_SIZE;
    CHECK(wsh_pkt_decode(&bad, pkt, &h, &d) == WSH_E_PARAM);
}

/* All-zero and all-ones packets are what an idle or absent device may produce (H-6). */
static void test_idle_bytes(void)
{
    uint8_t pkt[WSH_PKT_SIZE];
    wsh_pkt_hdr h;
    const uint8_t *d;

    memset(pkt, 0, sizeof pkt);
    CHECK(wsh_pkt_decode(W, pkt, &h, &d) != WSH_OK);
    memset(pkt, 0xff, sizeof pkt);
    CHECK(wsh_pkt_decode(W, pkt, &h, &d) != WSH_OK);
}

int main(void)
{
    test_flipped_payload_bit();
    test_crc_vectors();
    test_roundtrip();
    test_other_profile();
    test_any_single_bit();
    test_frame_errors();
    test_golden();
    test_params();
    test_idle_bytes();
    printf("test_core_pkt: ok\n");
    return 0;
}
