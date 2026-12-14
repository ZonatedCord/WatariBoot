/* SPDX-License-Identifier: MIT */
/* Fixed-seed fuzz of decode, reassembly and discovery; run under ASan and UBSan. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

static const wsh_wire *W = &wsh_wire_apple;

static void seal(uint8_t *pkt)
{
    uint16_t c = wsh_crc16_calc(&W->crc, pkt, W->crc_off);
    pkt[W->crc_off] = (uint8_t)c;
    pkt[W->crc_off + 1] = (uint8_t)(c >> 8);
}

static void fuzz_decode(void)
{
    uint32_t s = TEST_SEED, ok = 0;
    uint8_t *pkt = malloc(WSH_PKT_SIZE); /* exact size: ASan sees any overrun */
    wsh_pkt_hdr h;
    const uint8_t *d;

    CHECK(pkt);
    for (int i = 0; i < 200000; i++) {
        for (unsigned k = 0; k < WSH_PKT_SIZE; k++)
            pkt[k] = (uint8_t)rnd(&s);
        if (i & 1) { /* a correct CRC, so that the header checks are reached */
            if (i & 2) {
                pkt[W->flags_off] = W->flag[rnd(&s) & 1];
                pkt[W->offset_off + 1] = pkt[W->remaining_off + 1] = pkt[W->length_off + 1] = 0;
            }
            seal(pkt);
        }
        wsh_err e = wsh_pkt_decode(W, pkt, &h, &d);
        CHECK(e == WSH_OK || e == WSH_E_CRC || e == WSH_E_FRAME);
        if (e != WSH_OK)
            continue;
        ok++;
        uint16_t c = wsh_crc16_calc(&W->crc, pkt, W->crc_off);
        CHECK(c == (uint16_t)(pkt[W->crc_off] | (pkt[W->crc_off + 1] << 8)));
        CHECK(h.length <= W->data_size && (uint32_t)h.offset + h.length + h.remaining <= 0xffffu);
        uint32_t sum = 0;
        for (uint32_t k = 0; k < h.length; k++)
            sum += d[k];
        (void)sum;
    }
    CHECK(ok > 1000);
    free(pkt);
}

static void fuzz_msg(void)
{
    uint32_t s = TEST_SEED, done_count = 0;
    enum { CAP = 600 };
    uint8_t *buf = malloc(CAP), *data = malloc(WSH_PKT_SIZE);
    wsh_msg m;
    bool done;

    CHECK(buf && data && wsh_msg_init(&m, buf, CAP) == WSH_OK);
    memset(data, 0x5A, WSH_PKT_SIZE);
    for (int i = 0; i < 300000; i++) {
        wsh_pkt_hdr h = { .flags = 1, .device = 1 };
        h.length = (uint16_t)(rnd(&s) % (WSH_PKT_SIZE + 1));
        if (rnd(&s) % 4) { /* the expected continuation */
            h.offset = (uint16_t)(m.active ? m.got : 0);
            if (m.active && h.length > m.total - m.got && rnd(&s) % 4)
                h.length = (uint16_t)(m.total - m.got);
            h.remaining = (uint16_t)(m.active ? m.total - m.got - h.length
                                              : rnd(&s) % 500);
        } else {
            h.offset = (uint16_t)rnd(&s);
            h.remaining = (uint16_t)(rnd(&s) % 2 ? rnd(&s) : rnd(&s) % 700);
            h.flags = (uint8_t)(rnd(&s) % 3);
        }
        if (h.length > WSH_PKT_SIZE)
            h.length = WSH_PKT_SIZE;
        wsh_err e = wsh_msg_feed(&m, &h, data, &done);
        CHECK(e == WSH_OK || e == WSH_E_FRAME || e == WSH_E_PROTO);
        CHECK(e == WSH_OK || (!m.active && !done));
        CHECK(m.got <= m.total && m.total <= CAP);
        if (done) {
            CHECK(!m.active && m.got == m.total);
            done_count++;
        }
    }
    CHECK(done_count > 1000);
    free(buf);
    free(data);
}

/* Mostly the expected event and a plausible answer, sometimes anything. */
static void fuzz_disc(void)
{
    static wsh_disc disc;
    static const uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
    uint32_t s = TEST_SEED, done = 0, failed = 0;
    uint8_t *pkt = malloc(WSH_PKT_SIZE);
    enum wsh_ev_type ev = WSH_EV_START;
    wsh_action a;

    CHECK(pkt && wsh_disc_init(&disc, W, &wsh_disc_script_m1) == WSH_OK);
    memset(&a, 0, sizeof a);
    for (int i = 0; i < 300000; i++) {
        uint32_t roll = rnd(&s) % 100;
        if (roll < 3)
            ev = (enum wsh_ev_type)(rnd(&s) % 5);
        wsh_event e = { .type = ev, .pkt = pkt };
        wsh_err r = wsh_disc_step(&disc, &e, &a);
        CHECK(a.type <= WSH_ACT_FAIL && a.step && r == (a.type == WSH_ACT_FAIL ? a.err : WSH_OK));
        CHECK(disc.res.n_iface <= WSH_IFACE_MAX && a.iface < WSH_IFACE_MAX);

        switch (a.type) {
        case WSH_ACT_SEND_PACKET: ev = WSH_EV_SENT; break;
        case WSH_ACT_WAIT_READY:  ev = WSH_EV_READY_SEEN; break;
        case WSH_ACT_READ_PACKET: {
            const wsh_disc_row *row = &wsh_disc_script_m1.rows[disc.row];
            uint8_t body[64] = { 0 }, cnt = (uint8_t)(1 + rnd(&s) % 3);
            uint32_t len;
            wsh_msg_hdr mh = { .type0 = 0x20, .type1 = 0x01 };
            mh.length = row->take == WSH_TAKE_IFACE_COUNT ? 1
                      : row->take == WSH_TAKE_DESCRIPTOR ? (uint16_t)sizeof desc : 1;
            CHECK(wsh_msg_build(W, &mh, row->take == WSH_TAKE_DESCRIPTOR ? desc : &cnt, body,
                                sizeof body, &len) == WSH_OK);
            if (row->opts & WSH_ROW_BOOT) {
                memset(pkt, 0, WSH_PKT_SIZE);
                memcpy(pkt, W->boot, sizeof W->boot);
                len = sizeof W->boot;
                if (rnd(&s) % 8 == 0)
                    pkt[rnd(&s) % 4] ^= (uint8_t)(1u << (rnd(&s) % 8));
            } else {
                wsh_pkt_hdr h = { .flags = W->flag[row->rx_flag], .device = W->dev[row->dev],
                                  .remaining = 0, .length = (uint16_t)len };
                CHECK(wsh_pkt_encode(W, &h, body, pkt) == WSH_OK);
                if (rnd(&s) % 8 == 0) { /* damage it, with or without repairing the CRC */
                    pkt[rnd(&s) % (W->data_off + len)] ^= (uint8_t)(1u << (rnd(&s) % 8));
                    if (rnd(&s) % 4)
                        seal(pkt);
                }
            }
            ev = WSH_EV_PACKET_RX;
            break;
        }
        case WSH_ACT_DONE: done++; ev = WSH_EV_START; break;
        default:           failed++; ev = WSH_EV_START; break;
        }
    }
    CHECK(done > 100 && failed > 100);
    free(pkt);
}

int main(void)
{
    fuzz_decode();
    fuzz_msg();
    fuzz_disc();
    printf("test_core_fuzz: ok\n");
    return 0;
}
