/* SPDX-License-Identifier: MIT */
/* Discovery state machine: golden trace (synthetic fixture) and failure cases. */
#include <string.h>

#include "test_core_util.h"
#include "wsh_core.h"

#define MAX_LINES 128

struct lines {
    int  n, at;
    char text[MAX_LINES][600];
};

static void load(struct lines *l, const char *path)
{
    FILE *f = fopen(path, "r");
    CHECK(f);
    l->n = l->at = 0;
    while (l->n < MAX_LINES && fgets(l->text[l->n], sizeof l->text[0], f)) {
        l->text[l->n][strcspn(l->text[l->n], "\n")] = 0;
        if (l->text[l->n][0] != '#')
            l->n++;
    }
    fclose(f);
    CHECK(l->n > 0 && l->n < MAX_LINES);
}

/* `n` bytes on the line; the rest of the 256-byte buffer is zeroed */
static void next_packet(struct lines *l, const char *dir, uint8_t pkt[WSH_PKT_SIZE], unsigned n)
{
    CHECK(l->at < l->n);
    const char *s = l->text[l->at++];
    CHECK(strncmp(s, dir, 2) == 0 && strlen(s) == 3 + 2 * n);
    memset(pkt, 0, WSH_PKT_SIZE);
    for (unsigned i = 0; i < n; i++) {
        unsigned v;
        CHECK(sscanf(s + 3 + 2 * i, "%2x", &v) == 1);
        pkt[i] = (uint8_t)v;
    }
}

static wsh_err step(wsh_disc *d, enum wsh_ev_type type, const uint8_t *pkt, wsh_action *a)
{
    wsh_event ev = { .type = type, .pkt = pkt };
    return wsh_disc_step(d, &ev, a);
}

/* A completed write: the 4 status bytes come back in the same transaction. */
static wsh_err step_sent(wsh_disc *d, const uint8_t *status, wsh_action *a)
{
    wsh_event ev = { .type = WSH_EV_SENT, .status = status };
    return wsh_disc_step(d, &ev, a);
}

static struct lines trace, golden;
static wsh_disc disc;

/* Drive the machine with the trace; every action must match the golden line. */
static void test_golden(void)
{
    wsh_action a;
    uint8_t pkt[WSH_PKT_SIZE], want[WSH_PKT_SIZE];
    enum wsh_ev_type ev = WSH_EV_START;
    const uint8_t *in = NULL;
    char line[600];
    const uint8_t bad_status[4] = { 0, 0, 0, 0 };
    int sends = 0;

    load(&trace, "tests/fixtures/disc-ok.trace");
    load(&golden, "tests/fixtures/disc-ok.actions");
    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    for (int guard = 0; guard < MAX_LINES; guard++) {
        if (ev == WSH_EV_SENT)   /* the last write answers a wrong status: a warning only */
            CHECK(step_sent(&disc, sends == 5 ? bad_status : wsh_wire_apple.status_ok, &a)
                  == WSH_OK);
        else
            CHECK(step(&disc, ev, in, &a) == WSH_OK);
        in = NULL;
        switch (a.type) {
        case WSH_ACT_SEND_PACKET:
            snprintf(line, sizeof line, "SEND_PACKET %s %u", a.step, (unsigned)a.iface);
            next_packet(&trace, "tx", want, WSH_PKT_SIZE);
            CHECK(memcmp(a.pkt, want, sizeof want) == 0);
            CHECK(a.status_len == 4);
            sends++;
            ev = WSH_EV_SENT;
            break;
        case WSH_ACT_WAIT_READY:
            snprintf(line, sizeof line, "WAIT_READY %s %u %u", a.step, (unsigned)a.iface,
                     (unsigned)a.timeout_us);
            ev = WSH_EV_READY_SEEN;
            break;
        case WSH_ACT_READ_PACKET:
            snprintf(line, sizeof line, "READ_PACKET %s %u", a.step, (unsigned)a.iface);
            CHECK(a.rx_len == 256u);    /* the boot word is a whole packet too */
            next_packet(&trace, "rx", pkt, a.rx_len);
            ev = WSH_EV_PACKET_RX;
            in = pkt;
            break;
        case WSH_ACT_DONE:
            CHECK(a.result && a.result->n_iface == 3);
            snprintf(line, sizeof line, "DONE %u %u %u %u %u", (unsigned)a.result->n_iface,
                     (unsigned)a.result->iface[0].desc_len,
                     (unsigned)a.result->iface[1].desc_len,
                     (unsigned)a.result->iface[2].desc_len, (unsigned)a.result->status_bad);
            break;
        default:
            CHECK(!"unexpected FAIL");
        }
        CHECK(golden.at < golden.n);
        CHECK(strcmp(line, golden.text[golden.at++]) == 0);
        if (a.type == WSH_ACT_DONE)
            break;
    }
    CHECK(golden.at == golden.n && trace.at == trace.n);
    /* interface 0 is management: no descriptor is requested for it */
    CHECK(a.result->iface[1].summary.top[0].usage == WSH_HID_USAGE_KEYBOARD);
    CHECK(a.result->iface[2].summary.top[0].usage == WSH_HID_USAGE_MOUSE);
    CHECK(a.result->iface[1].desc[0] == 0x05 && a.result->iface[1].desc[62] == 0xC0);
    /* a finished machine accepts only START */
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_E_PROTO && a.type == WSH_ACT_FAIL);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
}

/* ---- a scripted device for the failure cases ---------------------------------------- */

/* One packet; `remaining` = bytes still to come after this fragment. */
static void raw(uint8_t pkt[WSH_PKT_SIZE], uint8_t flag, uint8_t dev, uint16_t offset,
                uint16_t remaining, const uint8_t *data, uint16_t len)
{
    wsh_pkt_hdr h = { .flags = wsh_wire_apple.flag[flag], .device = wsh_wire_apple.dev[dev],
                      .offset = offset, .remaining = remaining, .length = len };
    CHECK(wsh_pkt_encode(&wsh_wire_apple, &h, data, pkt) == WSH_OK);
}

/* A whole message (header, payload, CRC) in one packet; type bytes (0x20, t1, t2). */
static uint32_t mk(uint8_t pkt[WSH_PKT_SIZE], uint8_t flag, uint8_t dev, uint8_t t1, uint8_t t2,
                   const uint8_t *pl, uint16_t len)
{
    uint8_t m[300];
    uint32_t total;
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = t1, .type2 = t2, .length = len };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, pl, m, sizeof m, &total) == WSH_OK);
    raw(pkt, flag, dev, 0, 0, m, (uint16_t)total);
    return total;
}

/* The reply of the row `r` to the request for interface `iface`: flag 0x40, type bytes echoed. */
static uint32_t mk_reply(uint8_t pkt[WSH_PKT_SIZE], const wsh_disc_row *r, unsigned iface,
                         const uint8_t *pl, uint16_t len)
{
    uint8_t t2 = (r->opts & WSH_ROW_IFACE_T2) ? (uint8_t)iface : r->msg[2];
    return mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, r->msg[1], t2, pl, len);
}

/* A device-info payload: 24 bytes, the device count as LE16 at offset 4. */
static void devinfo(uint8_t pl[24], unsigned count)
{
    memset(pl, 0x11, 24);
    pl[4] = (uint8_t)count;
    pl[5] = (uint8_t)(count >> 8);
}

/* A keyboard input report (flag 0x20, message type 0x10) and a status message (device 0). */
static void input_report(uint8_t pkt[WSH_PKT_SIZE])
{
    static const uint8_t rep[8] = { 0, 0, 4, 0, 0, 0, 0, 0 };
    uint8_t m[32];
    uint32_t total;
    wsh_msg_hdr h = { .type0 = 0x10, .type1 = 0x01, .length = sizeof rep };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, rep, m, sizeof m, &total) == WSH_OK);
    raw(pkt, WSH_FLAG_READ, WSH_DEV_KEYBOARD, 0, 0, m, (uint16_t)total);
}

static void status_msg(uint8_t pkt[WSH_PKT_SIZE])
{
    static const uint8_t pl[5] = { 0xE0, 0, 0, 0, 0 };
    uint8_t m[32];
    uint32_t total;
    wsh_msg_hdr h = { .type0 = 0x10, .type1 = 0xE0, .length = sizeof pl };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, pl, m, sizeof m, &total) == WSH_OK);
    raw(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 0, m, (uint16_t)total);
}

static void boot_pkt(uint8_t pkt[WSH_PKT_SIZE])
{
    raw(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 0, wsh_wire_apple.boot, 4);
}

/* Drive up to the READ_PACKET of the row `name` for interface `iface`; valid replies before. */
static void run_to(const char *name, unsigned iface, wsh_action *a)
{
    static const uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
    uint8_t pkt[WSH_PKT_SIZE], one[1] = { 1 }, info[24];
    enum wsh_ev_type ev = WSH_EV_START;
    const uint8_t *in = NULL;

    devinfo(info, 3);
    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    for (int guard = 0; guard < 64; guard++) {
        CHECK(step(&disc, ev, in, a) == WSH_OK);
        in = NULL;
        if (a->type == WSH_ACT_SEND_PACKET) {
            ev = WSH_EV_SENT;
        } else if (a->type == WSH_ACT_WAIT_READY) {
            ev = WSH_EV_READY_SEEN;
        } else {
            CHECK(a->type == WSH_ACT_READ_PACKET);
            if (strcmp(a->step, name) == 0 && a->iface == iface)
                return;
            const wsh_disc_row *r = NULL;
            for (uint32_t i = 0; i < wsh_disc_script_m1.n; i++)
                if (strcmp(wsh_disc_script_m1.rows[i].name, a->step) == 0)
                    r = &wsh_disc_script_m1.rows[i];
            CHECK(r);
            if (r->opts & WSH_ROW_BOOT)
                boot_pkt(pkt);
            else if (r->take == WSH_TAKE_IFACE_COUNT)
                mk_reply(pkt, r, 0, info, sizeof info);
            else if (r->take == WSH_TAKE_DESCRIPTOR)
                mk_reply(pkt, r, a->iface, desc, sizeof desc);
            else
                mk_reply(pkt, r, a->iface, one, 1);
            ev = WSH_EV_PACKET_RX;
            in = pkt;
        }
    }
    CHECK(!"row not reached");
}

static void expect_fail(const uint8_t *pkt, wsh_err e, const char *name)
{
    wsh_action a;
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == e);
    CHECK(a.type == WSH_ACT_FAIL && a.err == e && strcmp(a.step, name) == 0);
    /* no retry inside the library: it stays failed until START */
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_E_PROTO && a.type == WSH_ACT_FAIL);
}

/* A packet the machine must skip: it asks for the next one, on the same row. */
static void expect_skip(const uint8_t *pkt, const char *name)
{
    wsh_action a;
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK);
    CHECK(a.type == WSH_ACT_WAIT_READY && strcmp(a.step, name) == 0);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK && a.type == WSH_ACT_READ_PACKET);
}

/* Send a whole descriptor message for iface 2 as fragments; returns the last status. */
static wsh_err feed_desc(unsigned iface, const uint8_t *desc, uint16_t len, wsh_action *a)
{
    uint8_t msg[1024], pkt[WSH_PKT_SIZE];
    uint32_t total, off = 0;
    wsh_err e = WSH_OK;
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x10, .type2 = (uint8_t)iface, .length = len };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, desc, msg, sizeof msg, &total) == WSH_OK);
    for (int guard = 0; guard < 8; guard++) {
        uint32_t n = total - off > 246 ? 246 : total - off;
        raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, (uint16_t)off, (uint16_t)(total - off - n),
            msg + off, (uint16_t)n);
        e = step(&disc, WSH_EV_PACKET_RX, pkt, a);
        off += n;
        if (e != WSH_OK || off == total || a->type == WSH_ACT_DONE)   /* an optional row was given up */
            break;
        CHECK(a->type == WSH_ACT_WAIT_READY);
        CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, a) == WSH_OK);
        CHECK(a->type == WSH_ACT_READ_PACKET);
    }
    return e;
}

static void test_descriptors(void)
{
    uint8_t d[WSH_DESC_MAX + 64];
    wsh_action a;
    uint32_t n = 0;

    d[n++] = 0xA1; d[n++] = 0x01;
    while (n < WSH_DESC_MAX - 2) { d[n++] = 0x15; d[n++] = 0x00; }
    d[n++] = 0x14; d[n++] = 0xC0;

    run_to("report-desc", 2, &a);               /* exactly at the cap */
    CHECK(feed_desc(2, d, (uint16_t)n, &a) == WSH_OK && a.type == WSH_ACT_DONE);
    CHECK(a.result->n_iface == 3 && a.result->iface[2].desc_len == WSH_DESC_MAX);
    CHECK(a.result->iface[0].desc_len == 0 && a.result->n_lost == 0);

    d[n - 1] = 0x14; d[n++] = 0xC0;             /* one byte over */
    /* the keyboard's descriptor is mandatory: over, far over (first fragment) and truncated are errors */
    run_to("report-desc", 1, &a);
    CHECK(feed_desc(1, d, (uint16_t)n, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);
    run_to("report-desc", 1, &a);
    CHECK(feed_desc(1, d, sizeof d, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);
    run_to("report-desc", 1, &a);               /* collection left open */
    CHECK(feed_desc(1, d, 100, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);

    /* the same three on the other interface: recorded, the script goes on */
    static const struct { uint16_t len; bool over; } other[] = { { 0, true }, { sizeof d, false }, { 100, false } };
    for (unsigned i = 0; i < 3; i++) {
        run_to("report-desc", 2, &a);
        CHECK(feed_desc(2, d, other[i].over ? (uint16_t)n : other[i].len, &a) == WSH_OK && a.type == WSH_ACT_DONE);
        CHECK(a.result->n_lost == 1 && a.result->lost[0].iface == 2 && a.result->lost[0].err == WSH_E_DESC);
        CHECK(a.result->iface[2].desc_len == 0 && a.result->iface[1].desc_len != 0);
    }

    /* an empty payload is "nothing to process" in the source: skipped, not a descriptor */
    run_to("report-desc", 2, &a);
    CHECK(feed_desc(2, d, 0, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
}

static void test_requests(void)
{
    /* the request of every row: type bytes, empty payload, rsplen, device and flag */
    static const struct { const char *row; unsigned iface; uint8_t t1, t2; uint16_t rsplen; }
    want[] = {
        { "device-info", 0, 0x01, 0xD0, 0 },
        { "iface-info", 0, 0x02, 0, 512 }, { "iface-info", 1, 0x02, 1, 512 },
        { "iface-info", 2, 0x02, 2, 512 },
        { "report-desc", 1, 0x10, 1, 512 }, { "report-desc", 2, 0x10, 2, 512 },
    };
    uint8_t pkt[WSH_PKT_SIZE], info[24];
    static const uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
    wsh_action a;
    wsh_pkt_hdr h;
    wsh_msg_hdr mh;
    const uint8_t *d, *p;
    unsigned k = 0;

    devinfo(info, 3);
    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    boot_pkt(pkt);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK);
    while (a.type == WSH_ACT_SEND_PACKET) {
        CHECK(k < sizeof want / sizeof want[0]);
        CHECK(strcmp(a.step, want[k].row) == 0 && a.iface == want[k].iface);
        CHECK(wsh_pkt_decode(&wsh_wire_apple, a.pkt, &h, &d) == WSH_OK);
        CHECK(h.flags == 0x40 && h.device == 0xD0 && h.offset == 0 && h.remaining == 0);
        CHECK(wsh_msg_parse(&wsh_wire_apple, d, h.length, &mh, &p) == WSH_OK);
        CHECK(mh.type0 == 0x20 && mh.type1 == want[k].t1 && mh.type2 == want[k].t2);
        CHECK(mh.length == 0 && h.length == 10 && mh.rsplen == want[k].rsplen);
        CHECK(mh.id == k);                       /* one counter, +1 per request */
        CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
        CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
        const wsh_disc_row *r = NULL;
        for (uint32_t i = 0; i < wsh_disc_script_m1.n; i++)
            if (strcmp(wsh_disc_script_m1.rows[i].name, want[k].row) == 0)
                r = &wsh_disc_script_m1.rows[i];
        CHECK(r);
        if (r->take == WSH_TAKE_IFACE_COUNT)
            mk_reply(pkt, r, 0, info, sizeof info);
        else if (r->take == WSH_TAKE_DESCRIPTOR)
            mk_reply(pkt, r, want[k].iface, desc, sizeof desc);
        else
            mk_reply(pkt, r, want[k].iface, info, 16);
        CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK);
        k++;
    }
    CHECK(k == sizeof want / sizeof want[0] && a.type == WSH_ACT_DONE);
}

static void test_failures(void)
{
    uint8_t pkt[WSH_PKT_SIZE], body[24], m[64];
    uint32_t total;
    wsh_action a;
    wsh_msg_hdr mh = { .type0 = 0x20, .type1 = 0x01, .type2 = 0xD0, .length = 24 };

    /* ---- the boot packet: everything else is dropped, the row goes on and the boot packet is still taken ---- */
    run_to("boot", 0, &a);
    memset(pkt, 0, sizeof pkt);                 expect_skip(pkt, "boot");   /* all zeros */
    memset(pkt, 0xff, sizeof pkt);              expect_skip(pkt, "boot");   /* all ones */
    memcpy(pkt, wsh_wire_apple.boot, 4);        expect_skip(pkt, "boot");   /* a bare 4-byte word: CRC fails */
    boot_pkt(pkt);
    pkt[8] ^= 1;                                expect_skip(pkt, "boot");   /* one flipped bit */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 0, (const uint8_t[]){ 0xA0, 0x81, 0, 0 }, 4);
    expect_skip(pkt, "boot");                                               /* right CRC, other word */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 0, (const uint8_t[]){ 0xA0, 0x80, 0, 0, 0 }, 5);
    expect_skip(pkt, "boot");                                               /* length 5 */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 0, wsh_wire_apple.boot, 3);
    expect_skip(pkt, "boot");                                               /* length 3 */
    devinfo(body, 3);
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
    expect_skip(pkt, "boot");                                               /* a message */
    boot_pkt(pkt);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(disc.res.dropped == 8 && disc.res.bad_crc == 3);
    run_to("boot", 0, &a);                      /* the source does not look at the boot flags */
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, wsh_wire_apple.boot, 4);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);

    /* ---- corruption of the awaited reply ---- */
    run_to("device-info", 0, &a);               /* one flipped bit: the packet CRC */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
    pkt[20] ^= 1;
    expect_skip(pkt, "device-info");            /* dropped, the wait goes on */
    pkt[20] ^= 1;
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);

    run_to("device-info", 0, &a);               /* a flipped bit in the message, packet sealed */
    CHECK(wsh_msg_build(&wsh_wire_apple, &mh, body, m, sizeof m, &total) == WSH_OK);
    m[8] ^= 0x01;
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, m, (uint16_t)total);
    expect_fail(pkt, WSH_E_CRC, "device-info");

    run_to("device-info", 0, &a);               /* header length beyond the data */
    CHECK(wsh_msg_build(&wsh_wire_apple, &mh, body, m, sizeof m, &total) == WSH_OK);
    m[6] = 100;
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, m, (uint16_t)total);
    expect_fail(pkt, WSH_E_FRAME, "device-info");

    run_to("device-info", 0, &a);               /* too short for the fields we read */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 23);
    expect_fail(pkt, WSH_E_FRAME, "device-info");

    /* ---- the device count: LE16 at payload offset 4, at least 3, more is clamped ---- */
    unsigned bad[] = { 0, 1, 2, 0x100 };        /* 0x100: the high byte must be read */
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        run_to("device-info", 0, &a);
        devinfo(body, bad[i]);
        mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
        if (bad[i] == 0x100) {                  /* 256 devices: clamped, not refused */
            CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK);
            CHECK(a.type == WSH_ACT_SEND_PACKET && disc.res.n_iface == WSH_IFACE_MAX);
        } else {
            expect_fail(pkt, WSH_E_UNSUPPORTED, "device-info");
        }
    }
    for (unsigned c = 3; c <= 9; c += 6) {
        run_to("device-info", 0, &a);
        devinfo(body, c);
        mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
        CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK);
        CHECK(a.type == WSH_ACT_SEND_PACKET && disc.res.n_iface == 3);
    }

    /* ---- fragments ---- */
    static const uint8_t head[16] = { 0x20, 0x01, 0xD0 };
    run_to("device-info", 0, &a);               /* a second fragment that skips ahead */
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 284, head, 16);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 32, 252, body, 16);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", 0, &a);               /* a second fragment that changes the total */
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 284, head, 16);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 16, 285, body, 16);
    expect_fail(pkt, WSH_E_PROTO, "device-info");
}

/* Packets that are not the awaited reply are dropped; with a clock that stays put, at most WSH_DISC_SKIP_MAX of them. */
static void test_skips(void)
{
    uint8_t pkt[WSH_PKT_SIZE], body[24];
    wsh_action a;

    devinfo(body, 3);
    run_to("device-info", 0, &a);
    input_report(pkt);                                   expect_skip(pkt, "device-info");
    status_msg(pkt);                                     expect_skip(pkt, "device-info");
    /* the right flag but another message type (the reply to something else) */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x02, 0, body, 24);   expect_skip(pkt, "device-info");
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0x00, body, 24); expect_skip(pkt, "device-info");
    /* the right types with the read flag: an input report, not a reply */
    mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0x01, 0xD0, body, 24);  expect_skip(pkt, "device-info");
    /* an empty payload is nothing to process; a short packet is ignored */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 0);  expect_skip(pkt, "device-info");
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, body, 3);       expect_skip(pkt, "device-info");
    /* a valid CRC but an unusable header (flags we do not know) */
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, body, 24);
    pkt[0] = 0x77;
    { uint16_t c = wsh_crc16_calc(&wsh_wire_apple.crc, pkt, wsh_wire_apple.crc_off);
      pkt[wsh_wire_apple.crc_off] = (uint8_t)c; pkt[wsh_wire_apple.crc_off + 1] = (uint8_t)(c >> 8); }
    expect_skip(pkt, "device-info");
    /* the device byte of a reply is not checked by the source */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_KEYBOARD, 0x01, 0xD0, body, 24);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);

    /* exactly WSH_DISC_SKIP_MAX skips are fine, one more is an error */
    run_to("device-info", 0, &a);
    input_report(pkt);
    for (unsigned i = 0; i < WSH_DISC_SKIP_MAX; i++)
        expect_skip(pkt, "device-info");
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    run_to("device-info", 0, &a);
    input_report(pkt);
    for (unsigned i = 0; i < WSH_DISC_SKIP_MAX; i++)
        expect_skip(pkt, "device-info");
    expect_fail(pkt, WSH_E_TIMEOUT, "device-info");

    /* the budget is per row: the next row may skip again */
    run_to("device-info", 0, &a);
    input_report(pkt);
    for (unsigned i = 0; i < WSH_DISC_SKIP_MAX; i++)
        expect_skip(pkt, "device-info");
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x01, 0xD0, body, 24);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK && a.type == WSH_ACT_READ_PACKET);
    input_report(pkt);
    for (unsigned i = 0; i < WSH_DISC_SKIP_MAX; i++)
        expect_skip(pkt, "iface-info");

    /* a partial reassembly of the awaited reply survives unrelated single packets */
    {
        uint8_t m[64], first[WSH_PKT_SIZE], second[WSH_PKT_SIZE], noise[WSH_PKT_SIZE];
        uint32_t total;
        wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x01, .type2 = 0xD0, .length = 24 };

        run_to("device-info", 0, &a);
        CHECK(wsh_msg_build(&wsh_wire_apple, &h, body, m, sizeof m, &total) == WSH_OK);
        raw(first, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, (uint16_t)(total - 20), m, 20);
        raw(second, WSH_FLAG_WRITE, WSH_DEV_INFO, 20, 0, m + 20, (uint16_t)(total - 20));
        CHECK(step(&disc, WSH_EV_PACKET_RX, first, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
        CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
        input_report(noise);
        expect_skip(noise, "device-info");
        status_msg(noise);
        expect_skip(noise, "device-info");
        /* a whole-message packet with the awaited flag (a reply to something else) */
        mk(noise, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x02, 0, body, 24);
        expect_skip(noise, "device-info");
        /* a fragment of another device with the awaited flag */
        raw(noise, WSH_FLAG_WRITE, WSH_DEV_KEYBOARD, 20, 0, m + 20, (uint16_t)(total - 20));
        expect_skip(noise, "device-info");
        CHECK(step(&disc, WSH_EV_PACKET_RX, second, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
        CHECK(strcmp(a.step, "iface-info") == 0 && disc.res.n_iface == 3);
    }
}

/* EV_TIMEOUT is only meaningful while waiting for the ready line. */
static void test_timeout_phases(void)
{
    wsh_action a, b;
    wsh_disc_result before;
    wsh_disc d2;

    /* a finished machine: the result is untouched, the error is a protocol error */
    run_to("report-desc", 2, &a);
    {
        uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
        CHECK(feed_desc(2, desc, sizeof desc, &a) == WSH_OK && a.type == WSH_ACT_DONE);
    }
    memcpy(&before, &disc.res, sizeof before);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_E_PROTO);
    CHECK(a.type == WSH_ACT_FAIL && a.err == WSH_E_PROTO && strcmp(a.step, "done") == 0);
    CHECK(memcmp(&before, &disc.res, sizeof before) == 0);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_E_PROTO);        /* and again */
    CHECK(memcmp(&before, &disc.res, sizeof before) == 0);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);

    /* an idle machine stays idle */
    CHECK(wsh_disc_init(&d2, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(wsh_disc_step(&d2, &(wsh_event){ .type = WSH_EV_TIMEOUT }, &b) == WSH_E_PROTO);
    CHECK(strcmp(b.step, "idle") == 0 && b.err == WSH_E_PROTO);
    CHECK(wsh_disc_step(&d2, &(wsh_event){ .type = WSH_EV_START }, &b) == WSH_OK);

    /* while reading a packet (ready was seen) a timeout is a protocol error, not a row timeout */
    CHECK(wsh_disc_init(&d2, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(wsh_disc_step(&d2, &(wsh_event){ .type = WSH_EV_START }, &b) == WSH_OK);
    CHECK(wsh_disc_step(&d2, &(wsh_event){ .type = WSH_EV_READY_SEEN }, &b) == WSH_OK);
    CHECK(b.type == WSH_ACT_READ_PACKET);       /* the machine is reading, not waiting */
    CHECK(wsh_disc_step(&d2, &(wsh_event){ .type = WSH_EV_TIMEOUT }, &b) == WSH_E_PROTO);
    CHECK(b.type == WSH_ACT_FAIL && b.err == WSH_E_PROTO);
}

static wsh_err step_at(wsh_disc *d, enum wsh_ev_type type, const uint8_t *pkt, uint64_t now, wsh_action *a)
{
    wsh_event ev = { .type = type, .pkt = pkt, .now_us = now };
    return wsh_disc_step(d, &ev, a);
}

/* The row's limit is one total by the clock, however many packets arrive; re-reads are spaced. */
static void test_time_bound(void)
{
    uint8_t pkt[WSH_PKT_SIZE] = { 0 };
    wsh_action a;
    uint64_t t = 1000;

    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(step_at(&disc, WSH_EV_START, NULL, t, &a) == WSH_OK);
    CHECK(a.timeout_us == 1000000 && a.pause_us == 0);
    for (unsigned i = 0; i < 999; i++) {       /* 999 blank packets, 1 ms apart: far over the old 16 */
        CHECK(step_at(&disc, WSH_EV_READY_SEEN, NULL, t, &a) == WSH_OK);
        CHECK(step_at(&disc, WSH_EV_PACKET_RX, pkt, t += 1000, &a) == WSH_OK);
        CHECK(a.type == WSH_ACT_WAIT_READY && a.pause_us == WSH_DISC_REREAD_US);
        CHECK(a.timeout_us == 1000000 - (i + 1) * 1000);
    }
    CHECK(step_at(&disc, WSH_EV_READY_SEEN, NULL, t, &a) == WSH_OK);
    CHECK(step_at(&disc, WSH_EV_PACKET_RX, pkt, t += 1000, &a) == WSH_E_TIMEOUT);   /* 1 s from the start of the row */
    CHECK(a.type == WSH_ACT_FAIL && strcmp(a.step, "boot") == 0);

    /* the boot packet at the last moment is still taken, and the next row has its own full second */
    CHECK(step_at(&disc, WSH_EV_START, NULL, 5000, &a) == WSH_OK);
    CHECK(step_at(&disc, WSH_EV_READY_SEEN, NULL, 5000, &a) == WSH_OK);
    boot_pkt(pkt);
    CHECK(step_at(&disc, WSH_EV_PACKET_RX, pkt, 2000000, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(step_at(&disc, WSH_EV_SENT, NULL, 2000100, &a) == WSH_OK && a.timeout_us == 1000000);
}

/* Optional steps: silence, a bad message and a late reply lose that step only. */
static void test_optional(void)
{
    static const uint8_t desc[] = { 0x05, 0x01, 0x09, 0x06, 0xA1, 0x01, 0xC0 };
    uint8_t pkt[WSH_PKT_SIZE], late[WSH_PKT_SIZE], one[1] = { 1 }, m[64];
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x02, .type2 = 1, .length = 1 };
    uint32_t total;
    wsh_action a;

    run_to("iface-info", 0, &a);
    CHECK(step(&disc, WSH_EV_PACKET_RX, (const uint8_t[WSH_PKT_SIZE]){ 0 }, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_OK);                    /* iface 0 silent */
    CHECK(a.type == WSH_ACT_SEND_PACKET && strcmp(a.step, "iface-info") == 0 && a.iface == 1);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    mk(late, WSH_FLAG_WRITE, WSH_DEV_INFO, 0x02, 0, one, 1);                   /* the late answer for iface 0 */
    expect_skip(late, "iface-info");
    CHECK(disc.iface == 1);
    CHECK(wsh_msg_build(&wsh_wire_apple, &h, one, m, sizeof m, &total) == WSH_OK);
    m[8] ^= 1;                                                                 /* iface 1: message CRC bad */
    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 0, m, (uint16_t)total);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET && a.iface == 2);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_OK);                    /* iface 2 silent */
    CHECK(a.type == WSH_ACT_SEND_PACKET && strcmp(a.step, "report-desc") == 0 && a.iface == 1);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    /* both fragments of a late reply: the first names another request, the second has no start */
    {
        static const uint8_t head[16] = { 0x20, 0x02, 0x00 };
        raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 100, head, 16);
        expect_skip(pkt, "report-desc");
        raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 16, 0, head, 16);
        expect_skip(pkt, "report-desc");
    }
    CHECK(feed_desc(1, desc, sizeof desc, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET && a.iface == 2);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_OK && a.type == WSH_ACT_DONE);   /* silent trackpad */
    CHECK(a.result->n_lost == 4 && a.result->iface[1].desc_len == sizeof desc && a.result->iface[2].desc_len == 0);
    CHECK(a.result->lost[1].err == WSH_E_CRC && a.result->lost[3].iface == 2);
    CHECK(strcmp(a.result->lost[3].name, "report-desc") == 0);

    /* mandatory: silent keyboard descriptor and silent device info */
    run_to("report-desc", 1, &a);
    CHECK(step(&disc, WSH_EV_PACKET_RX, (const uint8_t[WSH_PKT_SIZE]){ 0 }, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_E_TIMEOUT && a.type == WSH_ACT_FAIL);
    run_to("device-info", 0, &a);
    CHECK(step(&disc, WSH_EV_PACKET_RX, (const uint8_t[WSH_PKT_SIZE]){ 0 }, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_E_TIMEOUT && a.type == WSH_ACT_FAIL);
}

/* The first fragment of the awaited reply, again and again: it never completes the message. */
static unsigned repeat_fragment(uint64_t tick, wsh_action *a)
{
    uint8_t pkt[WSH_PKT_SIZE], head[16] = { disc.exp[0], disc.exp[1], disc.exp[2] };
    const char *row = a->step;
    uint32_t iface = a->iface;
    uint64_t t = 1000;
    unsigned n;

    raw(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 100, head, sizeof head);
    for (n = 0; n < 2 * WSH_DISC_SKIP_MAX; n++) {
        step_at(&disc, WSH_EV_PACKET_RX, pkt, t += tick, a);
        if (a->type != WSH_ACT_WAIT_READY || a->step != row || a->iface != iface)
            break;
        step_at(&disc, WSH_EV_READY_SEEN, NULL, t, a);
    }
    return n;
}

static void test_fragment_bound(void)
{
    wsh_action a;
    unsigned n;

    run_to("device-info", 0, &a);                  /* mandatory: by time */
    n = repeat_fragment(1000, &a);
    CHECK(a.type == WSH_ACT_FAIL && a.err == WSH_E_TIMEOUT && strcmp(a.step, "device-info") == 0);
    CHECK(n >= 990 && n <= 1010);

    run_to("device-info", 0, &a);                  /* a clock that does not move: by count */
    n = repeat_fragment(0, &a);
    CHECK(a.type == WSH_ACT_FAIL && a.err == WSH_E_TIMEOUT && n == WSH_DISC_SKIP_MAX);

    run_to("iface-info", 0, &a);                   /* optional: passed over */
    n = repeat_fragment(1000, &a);
    CHECK(a.type == WSH_ACT_SEND_PACKET && strcmp(a.step, "iface-info") == 0 && a.iface == 1);
    CHECK(n >= 990 && n <= 1010);
    CHECK(disc.res.n_lost == 1 && disc.res.lost[0].iface == 0 && disc.res.lost[0].err == WSH_E_TIMEOUT);
}

static void test_events(void)
{
    wsh_action a;
    uint8_t pkt[WSH_PKT_SIZE] = { 0 };

    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_E_PROTO);
    CHECK(strcmp(a.step, "idle") == 0);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(a.timeout_us == wsh_wire_apple.timing.cmd_timeout_us && a.rx_len == 256);
    CHECK(step(&disc, WSH_EV_TIMEOUT, NULL, &a) == WSH_E_TIMEOUT);  /* silent device */
    CHECK(a.type == WSH_ACT_FAIL && strcmp(a.step, "boot") == 0);

    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_E_PROTO);   /* not asked to read */

    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK);
    a.timeout_us = 12345;
    CHECK(step(&disc, WSH_EV_PACKET_RX, NULL, &a) == WSH_E_PARAM && a.timeout_us == 12345);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);      /* state untouched */
    CHECK(a.type == WSH_ACT_READ_PACKET);
    CHECK(wsh_disc_step(NULL, NULL, &a) == WSH_E_PARAM);
    CHECK(wsh_disc_step(&disc, NULL, &a) == WSH_E_PARAM);
}

static wsh_err init_with(const wsh_disc_row *rows, uint32_t n)
{
    wsh_disc_script s = { .name = "t", .n = n, .rows = rows };
    return wsh_disc_init(&disc, &wsh_wire_apple, &s);
}

static void test_script_checks(void)
{
    wsh_disc_row r[WSH_SCRIPT_MAX];
    wsh_wire w = wsh_wire_apple;
    uint32_t n = wsh_disc_script_m1.n;

#define RESET() memcpy(r, wsh_disc_script_m1.rows, n * sizeof r[0])
    RESET(); CHECK(init_with(r, n) == WSH_OK);
    CHECK(init_with(r, 0) == WSH_E_PARAM);
    CHECK(init_with(r, WSH_SCRIPT_MAX + 1) == WSH_E_PARAM);
    CHECK(init_with(NULL, n) == WSH_E_PARAM);
    RESET(); r[0].opts = 0;                  CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[0].opts |= WSH_ROW_SEND;      CHECK(init_with(r, n) == WSH_E_PARAM); /* boot + send */
    RESET(); r[0].take = WSH_TAKE_DESCRIPTOR; CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].opts = WSH_ROW_SEND | WSH_ROW_BOOT; CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[0].dev = WSH_DEV_COUNT;       CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].tx_flag = WSH_FLAG_COUNT;  CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].req_len = WSH_REQ_MAX + 1; CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[2].iface_off = 8;             CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].take = WSH_TAKE_NONE;      CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[3].opts = WSH_ROW_SEND | WSH_ROW_RECV;
    CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[3].iface_first = WSH_IFACE_MAX; CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].opts |= WSH_ROW_IFACE_T2;   CHECK(init_with(r, n) == WSH_E_PARAM); /* not per-iface */
    RESET(); r[0].opts |= WSH_ROW_OPTIONAL;   CHECK(init_with(r, n) == WSH_E_PARAM); /* the boot packet */
    RESET(); r[1].opts |= WSH_ROW_OPTIONAL;   CHECK(init_with(r, n) == WSH_E_PARAM); /* the device count */
    w.msg_hdr_size = WSH_MSG_HDR_MAX + 1;
    CHECK(wsh_disc_init(&disc, &w, &wsh_disc_script_m1) == WSH_E_PARAM);
    w = wsh_wire_apple; w.crc_off = 400;
    CHECK(wsh_disc_init(&disc, &w, &wsh_disc_script_m1) == WSH_E_PARAM);
    w = wsh_wire_apple; w.msg_crc_size = 3;
    CHECK(wsh_disc_init(&disc, &w, &wsh_disc_script_m1) == WSH_E_PARAM);
#undef RESET
}

/* The order of the requests is data: a two-row script runs without code changes. */
static void test_other_script(void)
{
    static wsh_disc_row r[2];
    static wsh_disc_script s = { .name = "t", .n = 2, .rows = r };
    uint8_t pkt[WSH_PKT_SIZE], body[24];
    wsh_action a;

    devinfo(body, 3);
    r[0] = wsh_disc_script_m1.rows[1]; /* device-info */
    r[1] = wsh_disc_script_m1.rows[1]; /* the same request again, send only */
    r[1].name = "again"; r[1].opts = WSH_ROW_SEND; r[1].take = WSH_TAKE_NONE;
    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &s) == WSH_OK);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(a.pkt[8 + 3] == 0);                                   /* message counter 0 */
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    mk_reply(pkt, &r[0], 0, body, sizeof body);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(a.pkt[8 + 3] == 1);                                   /* counter advanced */
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_DONE);
}

int main(void)
{
    test_golden();
    test_descriptors();
    test_requests();
    test_failures();
    test_skips();
    test_time_bound();
    test_optional();
    test_fragment_bound();
    test_timeout_phases();
    test_events();
    test_script_checks();
    test_other_script();
    printf("test_core_disc: ok\n");
    return 0;
}
