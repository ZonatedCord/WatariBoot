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
            CHECK(a.rx_len == (strcmp(a.step, "boot") == 0 ? 4u : 256u));
            next_packet(&trace, "rx", pkt, a.rx_len);
            ev = WSH_EV_PACKET_RX;
            in = pkt;
            break;
        case WSH_ACT_DONE:
            CHECK(a.result && a.result->n_iface == 2);
            snprintf(line, sizeof line, "DONE %u %u %u %u", (unsigned)a.result->n_iface,
                     (unsigned)a.result->iface[0].desc_len,
                     (unsigned)a.result->iface[1].desc_len, (unsigned)a.result->status_bad);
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
    CHECK(a.result->iface[0].summary.top[0].usage == WSH_HID_USAGE_KEYBOARD);
    CHECK(a.result->iface[1].summary.top[0].usage == WSH_HID_USAGE_MOUSE);
    CHECK(a.result->iface[0].desc[0] == 0x05 && a.result->iface[0].desc[62] == 0xC0);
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

/* A whole response message (header, payload, CRC) in one packet. */
static uint32_t mk(uint8_t pkt[WSH_PKT_SIZE], uint8_t flag, uint8_t dev, const uint8_t *pl,
                   uint16_t len)
{
    uint8_t m[300];
    uint32_t total;
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x01, .length = len };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, pl, m, sizeof m, &total) == WSH_OK);
    raw(pkt, flag, dev, 0, 0, m, (uint16_t)total);
    return total;
}

/* Drive up to the first READ_PACKET of the row `name`. */
static void run_to(const char *name, wsh_action *a)
{
    uint8_t pkt[WSH_PKT_SIZE], one[1] = { 1 };      /* one interface */
    enum wsh_ev_type ev = WSH_EV_START;
    const uint8_t *in = NULL;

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
            if (strcmp(a->step, name) == 0)
                return;
            const wsh_disc_row *r = NULL;
            for (uint32_t i = 0; i < wsh_disc_script_m1.n; i++)
                if (strcmp(wsh_disc_script_m1.rows[i].name, a->step) == 0)
                    r = &wsh_disc_script_m1.rows[i];
            CHECK(r);
            if (r->opts & WSH_ROW_BOOT) {
                memset(pkt, 0, sizeof pkt);
                memcpy(pkt, wsh_wire_apple.boot, 4);
            } else {
                mk(pkt, r->rx_flag, r->dev, one, 1);
            }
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

/* Send a whole descriptor message as fragments; returns the last status. */
static wsh_err feed_desc(const uint8_t *desc, uint16_t len, wsh_action *a)
{
    uint8_t msg[1024], pkt[WSH_PKT_SIZE];
    uint32_t total, off = 0;
    wsh_err e = WSH_OK;
    wsh_msg_hdr h = { .type0 = 0x20, .type1 = 0x10, .length = len };

    CHECK(wsh_msg_build(&wsh_wire_apple, &h, desc, msg, sizeof msg, &total) == WSH_OK);
    for (int guard = 0; guard < 8; guard++) {
        uint32_t n = total - off > 246 ? 246 : total - off;
        raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, (uint16_t)off, (uint16_t)(total - off - n),
            msg + off, (uint16_t)n);
        e = step(&disc, WSH_EV_PACKET_RX, pkt, a);
        off += n;
        if (e != WSH_OK || off == total)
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

    run_to("report-desc", &a);                  /* exactly at the cap */
    CHECK(feed_desc(d, (uint16_t)n, &a) == WSH_OK && a.type == WSH_ACT_DONE);
    CHECK(a.result->n_iface == 1 && a.result->iface[0].desc_len == WSH_DESC_MAX);

    d[n - 1] = 0x14; d[n++] = 0xC0;             /* one byte over */
    run_to("report-desc", &a);
    CHECK(feed_desc(d, (uint16_t)n, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);

    run_to("report-desc", &a);                  /* far over: refused on the first fragment */
    CHECK(feed_desc(d, sizeof d, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);

    run_to("report-desc", &a);                  /* truncated: collection left open */
    CHECK(feed_desc(d, 100, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);

    run_to("report-desc", &a);                  /* empty */
    CHECK(feed_desc(d, 0, &a) == WSH_E_DESC && a.type == WSH_ACT_FAIL);
}

static void test_failures(void)
{
    uint8_t pkt[WSH_PKT_SIZE], body[16] = { 0 }, m[64];
    uint32_t total;
    wsh_action a;
    wsh_msg_hdr mh = { .type0 = 0x20, .type1 = 0x01, .length = 1 };

    run_to("device-info", &a);                  /* one flipped bit: the packet CRC */
    body[0] = 1;
    mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, body, 1);
    pkt[20] ^= 1;
    expect_fail(pkt, WSH_E_CRC, "device-info");

    run_to("device-info", &a);                  /* a flipped bit in the message, packet sealed */
    CHECK(wsh_msg_build(&wsh_wire_apple, &mh, body, m, sizeof m, &total) == WSH_OK);
    m[8] ^= 0x01;
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 0, m, (uint16_t)total);
    expect_fail(pkt, WSH_E_CRC, "device-info");

    run_to("device-info", &a);                  /* wrong device code */
    mk(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, body, 1);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", &a);                  /* wrong flags */
    mk(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, body, 1);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", &a);                  /* an empty payload: no count byte */
    mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, body, 0);
    expect_fail(pkt, WSH_E_FRAME, "device-info");
    run_to("device-info", &a);                  /* shorter than the message header */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 0, body, 3);
    expect_fail(pkt, WSH_E_FRAME, "device-info");
    run_to("device-info", &a);                  /* header length disagrees with the size */
    CHECK(wsh_msg_build(&wsh_wire_apple, &mh, body, m, sizeof m, &total) == WSH_OK);
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 0, m, (uint16_t)(total + 1));
    expect_fail(pkt, WSH_E_FRAME, "device-info");

    for (int count = 0; count <= (int)WSH_IFACE_MAX + 1; count += WSH_IFACE_MAX + 1) {
        run_to("device-info", &a);              /* no interface, or too many */
        body[0] = (uint8_t)count;
        mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, body, 1);
        expect_fail(pkt, WSH_E_UNSUPPORTED, "device-info");
    }

    run_to("boot", &a);                         /* answers in the wrong order */
    body[0] = 1;
    mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, body, 1);
    expect_fail(pkt, WSH_E_PROTO, "boot");

    run_to("device-info", &a);                  /* a second fragment that skips ahead */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 284, body, 16);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 32, 252, body, 16);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", &a);                  /* a second fragment that changes the total */
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 284, body, 16);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    raw(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 16, 285, body, 16);
    expect_fail(pkt, WSH_E_PROTO, "device-info");
}

static void test_events(void)
{
    wsh_action a;
    uint8_t pkt[WSH_PKT_SIZE] = { 0 };

    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &wsh_disc_script_m1) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_E_PROTO);
    CHECK(strcmp(a.step, "idle") == 0);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(a.timeout_us == wsh_wire_apple.timing.cmd_timeout_us && a.rx_len == 4);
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
    uint8_t pkt[WSH_PKT_SIZE], body[1] = { 2 };
    wsh_action a;

    r[0] = wsh_disc_script_m1.rows[1]; /* device-info */
    r[1] = wsh_disc_script_m1.rows[1]; /* the same request again, send only */
    r[1].name = "again"; r[1].opts = WSH_ROW_SEND; r[1].take = WSH_TAKE_NONE;
    CHECK(wsh_disc_init(&disc, &wsh_wire_apple, &s) == WSH_OK);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(a.pkt[8 + 3] == 0);                                   /* message counter 0 */
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    mk(pkt, WSH_FLAG_READ, WSH_DEV_INFO, body, 1);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(a.pkt[8 + 3] == 1);                                   /* counter advanced */
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_DONE);
}

int main(void)
{
    test_golden();
    test_descriptors();
    test_failures();
    test_events();
    test_script_checks();
    test_other_script();
    printf("test_core_disc: ok\n");
    return 0;
}
