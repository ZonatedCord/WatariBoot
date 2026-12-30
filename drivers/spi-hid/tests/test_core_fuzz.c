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

/* Queue of packets the fake device still has to send. */
typedef struct { uint8_t p[4][WSH_PKT_SIZE]; unsigned n, at; } pktq;

static void q_add_msg(pktq *q, uint8_t flags, uint8_t dev, const uint8_t *m, uint32_t total,
                      uint32_t s0)
{
    uint32_t s = s0, off = 0, parts = 1 + rnd(&s) % 3, per = (total + parts - 1) / parts;
    wsh_pkt_hdr h;

    if (per > W->data_size)
        per = W->data_size;
    while (off < total && q->n < 4) {
        uint32_t n = total - off > per ? per : total - off;
        h = (wsh_pkt_hdr){ .flags = flags, .device = dev, .offset = (uint16_t)off,
                           .remaining = (uint16_t)(total - off - n), .length = (uint16_t)n };
        CHECK(wsh_pkt_encode(W, &h, m + off, q->p[q->n++]) == WSH_OK);
        off += n;
    }
}

/* The discovery machine against a hostile device: valid replies, noise, wrong types and flags,
 * random bytes, damaged packets. Fixed seed; the number of steps between two restarts is
 * bounded, so a hang shows as a failed CHECK. */
static void fuzz_disc(void)
{
    static wsh_disc disc;
    static const uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
    uint32_t s = TEST_SEED, done = 0, failed = 0, since = 0, worst = 0;
    uint8_t *pkt = malloc(WSH_PKT_SIZE);
    enum wsh_ev_type ev = WSH_EV_START;
    wsh_action a;
    pktq q = { .n = 0, .at = 0 };

    CHECK(pkt && wsh_disc_init(&disc, W, &wsh_disc_script_m1) == WSH_OK);
    memset(&a, 0, sizeof a);
    for (int i = 0; i < 400000; i++) {
        uint32_t roll = rnd(&s) % 100;
        if (roll < 3)
            ev = (enum wsh_ev_type)(rnd(&s) % 5);
        wsh_event e = { .type = ev, .pkt = pkt, .now_us = (uint64_t)i * 20000 };
        wsh_err r = wsh_disc_step(&disc, &e, &a);
        CHECK(a.type <= WSH_ACT_FAIL && a.step && r == (a.type == WSH_ACT_FAIL ? a.err : WSH_OK));
        CHECK(disc.res.n_iface <= WSH_IFACE_MAX && a.iface < WSH_IFACE_MAX);
        CHECK(disc.skips <= WSH_DISC_SKIP_MAX);
        if (++since > worst)
            worst = since;
        CHECK(since < 3000);                         /* no hang between two restarts */

        switch (a.type) {
        case WSH_ACT_SEND_PACKET: ev = WSH_EV_SENT; break;
        case WSH_ACT_WAIT_READY:  ev = WSH_EV_READY_SEEN; break;
        case WSH_ACT_READ_PACKET: {
            if (q.at == q.n) {                       /* the device has nothing queued: make it */
                const wsh_disc_row *row = &wsh_disc_script_m1.rows[disc.row];
                uint8_t body[WSH_MSG_MAX], pl[64];
                uint32_t len, kind = rnd(&s) % 100, cnt = rnd(&s) % 6;
                wsh_msg_hdr mh = { .type0 = 0x20, .type1 = row->msg[1],
                                   .type2 = (row->opts & WSH_ROW_IFACE_T2) ? (uint8_t)disc.iface
                                                                           : row->msg[2] };
                q.n = q.at = 0;
                memset(pl, 0x22, sizeof pl);
                pl[4] = (uint8_t)cnt;
                pl[5] = (uint8_t)(rnd(&s) % 8 == 0);
                mh.length = row->take == WSH_TAKE_DESCRIPTOR ? (uint16_t)sizeof desc
                          : row->take == WSH_TAKE_IFACE_COUNT ? 24 : 16;
                if (kind % 10 == 0)         /* any length up to the descriptor's / the buffer's */
                    mh.length = (uint16_t)(rnd(&s) % (row->take == WSH_TAKE_DESCRIPTOR
                                                      ? sizeof desc + 1 : sizeof pl + 1));
                if (kind >= 65 && kind < 75)         /* wrong message types */
                    mh.type1 ^= (uint8_t)(1 + rnd(&s) % 255);
                CHECK(wsh_msg_build(W, &mh, row->take == WSH_TAKE_DESCRIPTOR ? desc : pl, body,
                                    sizeof body, &len) == WSH_OK);
                if (row->opts & WSH_ROW_BOOT) {
                    q_add_msg(&q, W->flag[WSH_FLAG_READ], 0, W->boot, 4, s);
                    if (kind % 8 == 0)
                        q.p[0][8 + rnd(&s) % 4] ^= (uint8_t)(1u << (rnd(&s) % 8));
                } else if (kind < 50 || kind >= 93) {
                    q_add_msg(&q, W->flag[WSH_FLAG_WRITE], W->dev[WSH_DEV_INFO], body, len, s);
                } else if (kind < 65) {
                    static const uint8_t rep[8] = { 0, 0, 4, 0, 0, 0, 0, 0 };
                    mh = (wsh_msg_hdr){ .type0 = 0x10, .type1 = (uint8_t)(kind % 2 ? 0xE0 : 1),
                                        .length = sizeof rep };
                    CHECK(wsh_msg_build(W, &mh, rep, body, sizeof body, &len) == WSH_OK);
                    q_add_msg(&q, W->flag[WSH_FLAG_READ], (uint8_t)(kind % 3), body, len, s);
                } else if (kind < 85) {              /* right or wrong flag/device, any types */
                    q_add_msg(&q, W->flag[rnd(&s) % 2], (uint8_t)rnd(&s), body, len, s);
                } else {                             /* garbage, sealed or not */
                    for (unsigned k = 0; k < WSH_PKT_SIZE; k++)
                        q.p[0][k] = (uint8_t)rnd(&s);
                    if (rnd(&s) % 2)
                        seal(q.p[0]);
                    q.n = 1;
                }
                if (kind >= 93 && q.n) {             /* damage one packet, maybe repair its CRC */
                    uint8_t *p = q.p[rnd(&s) % q.n];
                    p[rnd(&s) % (W->data_off + 40)] ^= (uint8_t)(1u << (rnd(&s) % 8));
                    if (rnd(&s) % 4)
                        seal(p);
                }
            }
            memcpy(pkt, q.p[q.at++], WSH_PKT_SIZE);
            ev = WSH_EV_PACKET_RX;
            break;
        }
        case WSH_ACT_DONE: done++; since = 0; q.n = q.at = 0; ev = WSH_EV_START; break;
        default:           failed++; since = 0; q.n = q.at = 0; ev = WSH_EV_START; break;
        }
        if (ev == WSH_EV_START)
            q.n = q.at = 0;
    }
    CHECK(done > 50 && failed > 100);
    free(pkt);
}

/* Only hostile packets: the machine must give up within a bounded number of reads. */
static void fuzz_disc_hostile(void)
{
    static wsh_disc disc;
    uint32_t s = TEST_SEED;
    uint8_t pkt[WSH_PKT_SIZE];
    wsh_action a;

    for (int round = 0; round < 2000; round++) {
        CHECK(wsh_disc_init(&disc, W, &wsh_disc_script_m1) == WSH_OK);
        if (round & 1)
            wsh_disc_resend(&disc, WSH_DISC_RESENDS);
        wsh_event st = { .type = WSH_EV_START };
        CHECK(wsh_disc_step(&disc, &st, &a) == WSH_OK);
        for (unsigned reads = 0; a.type != WSH_ACT_FAIL && a.type != WSH_ACT_DONE; reads++) {
            CHECK(reads < 1200);                     /* at most 1.5 s per row at 50 ms per event */
            wsh_event e = { .type = WSH_EV_PACKET_RX, .pkt = pkt, .now_us = reads * 50000u };
            switch (a.type) {
            case WSH_ACT_SEND_PACKET: e.type = WSH_EV_SENT; break;
            case WSH_ACT_WAIT_READY:  e.type = WSH_EV_READY_SEEN; break;
            default:
                for (unsigned k = 0; k < WSH_PKT_SIZE; k++)
                    pkt[k] = (uint8_t)(rnd(&s) % 3 ? rnd(&s) : 0);
                if (rnd(&s) % 4)
                    seal(pkt);
                if (rnd(&s) % 2) {                   /* a plausible header, unrelated content */
                    pkt[W->flags_off] = W->flag[rnd(&s) % 2];
                    pkt[W->offset_off] = pkt[W->offset_off + 1] = 0;
                    pkt[W->remaining_off] = pkt[W->remaining_off + 1] = 0;
                    pkt[W->length_off] = (uint8_t)(10 + rnd(&s) % 40);
                    pkt[W->length_off + 1] = 0;
                    seal(pkt);
                }
            }
            (void)wsh_disc_step(&disc, &e, &a);
        }
    }
}

/* The input parser and the pump against random bytes; exact-size heap blocks for ASan. */
static void fuzz_input(void)
{
    static wsh_input in;
    uint32_t s = TEST_SEED, reports = 0, pumped = 0;
    uint8_t *pkt = malloc(WSH_PKT_SIZE);
    const uint8_t *r;
    uint32_t len;

    CHECK(pkt && wsh_input_init(&in) == WSH_OK);
    for (int i = 0; i < 200000; i++) {          /* the pure parser on a message of random size */
        uint32_t total = rnd(&s) % 40;
        uint8_t *m = malloc(total ? total : 1);
        CHECK(m);
        for (uint32_t k = 0; k < total; k++)
            m[k] = (uint8_t)rnd(&s);
        if (total >= 10 && rnd(&s) % 2) {       /* a plausible header, a correct CRC */
            m[0] = 0x10;
            m[6] = (uint8_t)(rnd(&s) % (total - 9));
            m[7] = 0;
            uint16_t c = wsh_crc16_calc(&W->crc, m, total - 2);
            m[total - 2] = (uint8_t)c;
            m[total - 1] = (uint8_t)(c >> 8);
        }
        wsh_err e = wsh_input_report(W, W->flag[WSH_FLAG_READ], W->dev[WSH_DEV_KEYBOARD], m,
                                     total, &r, &len);
        CHECK(e == WSH_OK || e == WSH_E_UNSUPPORTED || e == WSH_E_FRAME || e == WSH_E_CRC);
        if (e == WSH_OK) {
            CHECK(len > 0 && r >= m + 8 && r + len <= m + total - 2);
            reports++;
        } else {
            CHECK(r == NULL && len == 0);
        }
        free(m);
    }
    CHECK(reports > 1000);
    for (int i = 0; i < 300000; i++) {          /* the pump on random packets */
        for (unsigned k = 0; k < WSH_PKT_SIZE; k++)
            pkt[k] = (uint8_t)rnd(&s);
        if (rnd(&s) % 4) {
            pkt[W->flags_off] = W->flag[WSH_FLAG_READ];
            pkt[W->dev_off] = W->dev[WSH_DEV_KEYBOARD];
            for (unsigned k = 1; k < 6; k += 2)  /* offset, remaining, length: small */
                pkt[2 + k] = 0;
            pkt[W->offset_off] = (uint8_t)(rnd(&s) % 3 ? 0 : rnd(&s) % 64);
            pkt[W->remaining_off] = (uint8_t)(rnd(&s) % 2 ? 0 : rnd(&s) % 64);
            pkt[W->length_off] = (uint8_t)(rnd(&s) % 8 ? 10 + rnd(&s) % 30 : rnd(&s));
            if (rnd(&s) % 2) {                   /* a message that is valid inside */
                uint32_t n = pkt[W->length_off];
                if (n > 246) n = 246;
                if (n >= 10) {
                    uint8_t *m = pkt + W->data_off;
                    m[0] = 0x10;
                    m[6] = (uint8_t)(n - 10);
                    m[7] = 0;
                    uint16_t c = wsh_crc16_calc(&W->crc, m, n - 2);
                    m[n - 2] = (uint8_t)c;
                    m[n - 1] = (uint8_t)(c >> 8);
                }
            }
            seal(pkt);
        }
        wsh_err e = wsh_input_feed(&in, W, pkt, &r, &len);
        CHECK(e == WSH_OK || e == WSH_E_CRC || e == WSH_E_FRAME || e == WSH_E_PROTO);
        if (e == WSH_OK && r) {
            bool in_pkt = r >= pkt && r + len <= pkt + WSH_PKT_SIZE;
            bool in_buf = r >= in.buf && r + len <= in.buf + sizeof in.buf;
            CHECK(len > 0 && (in_pkt || in_buf));
            pumped++;
        } else {
            CHECK(!r && len == 0);
        }
    }
    CHECK(pumped > 500);
    free(pkt);
}

int main(void)
{
    fuzz_decode();
    fuzz_msg();
    fuzz_disc();
    fuzz_disc_hostile();
    fuzz_input();
    printf("test_core_fuzz: ok\n");
    return 0;
}
