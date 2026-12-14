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

static void next_packet(struct lines *l, const char *dir, uint8_t pkt[WSH_PKT_SIZE])
{
    CHECK(l->at < l->n);
    const char *s = l->text[l->at++];
    CHECK(strncmp(s, dir, 2) == 0 && strlen(s) == 3 + 2 * WSH_PKT_SIZE);
    for (unsigned i = 0; i < WSH_PKT_SIZE; i++) {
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

    load(&trace, "tests/fixtures/disc-ok.trace");
    load(&golden, "tests/fixtures/disc-ok.actions");
    CHECK(wsh_disc_init(&disc, &wsh_wire_asm, &wsh_disc_script_asm) == WSH_OK);
    for (int guard = 0; guard < MAX_LINES; guard++) {
        CHECK(step(&disc, ev, in, &a) == WSH_OK);
        in = NULL;
        switch (a.type) {
        case WSH_ACT_SEND_PACKET:
            snprintf(line, sizeof line, "SEND_PACKET %s %u", a.step, (unsigned)a.iface);
            next_packet(&trace, "tx", want);
            CHECK(memcmp(a.pkt, want, sizeof want) == 0);
            ev = WSH_EV_SENT;
            break;
        case WSH_ACT_WAIT_READY:
            snprintf(line, sizeof line, "WAIT_READY %s %u %u", a.step, (unsigned)a.iface,
                     (unsigned)a.timeout_us);
            ev = WSH_EV_READY_SEEN;
            break;
        case WSH_ACT_READ_PACKET:
            snprintf(line, sizeof line, "READ_PACKET %s %u", a.step, (unsigned)a.iface);
            next_packet(&trace, "rx", pkt);
            ev = WSH_EV_PACKET_RX;
            in = pkt;
            break;
        case WSH_ACT_DONE:
            CHECK(a.result && a.result->n_iface == 2);
            snprintf(line, sizeof line, "DONE %u %u %u", (unsigned)a.result->n_iface,
                     (unsigned)a.result->iface[0].desc_len,
                     (unsigned)a.result->iface[1].desc_len);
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

static void message(uint8_t pkt[WSH_PKT_SIZE], uint8_t flag, uint8_t dev, uint16_t offset,
                    uint16_t total, const uint8_t *data, uint16_t len)
{
    wsh_pkt_hdr h = { .flags = wsh_wire_asm.flag[flag], .device = wsh_wire_asm.dev[dev],
                      .offset = offset, .remaining = total, .length = len };
    CHECK(wsh_pkt_encode(&wsh_wire_asm, &h, data, pkt) == WSH_OK);
}

/* Drive up to the first READ_PACKET of the row `name`. */
static void run_to(const char *name, wsh_action *a)
{
    uint8_t pkt[WSH_PKT_SIZE], body[16] = { 0 };
    enum wsh_ev_type ev = WSH_EV_START;
    const uint8_t *in = NULL;

    CHECK(wsh_disc_init(&disc, &wsh_wire_asm, &wsh_disc_script_asm) == WSH_OK);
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
            for (uint32_t i = 0; i < wsh_disc_script_asm.n; i++)
                if (strcmp(wsh_disc_script_asm.rows[i].name, a->step) == 0)
                    r = &wsh_disc_script_asm.rows[i];
            CHECK(r);
            body[wsh_wire_asm.msg_hdr_size] = 1; /* one interface */
            message(pkt, r->rx_flag, r->dev, 0, 9, body, 9);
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
    uint8_t msg[1024] = { 0 }, pkt[WSH_PKT_SIZE];
    uint16_t total = (uint16_t)(wsh_wire_asm.msg_hdr_size + len), off = 0;
    wsh_err e = WSH_OK;

    memcpy(msg + wsh_wire_asm.msg_hdr_size, desc, len);
    for (int guard = 0; guard < 8; guard++) {
        uint16_t n = (uint16_t)(total - off > 246 ? 246 : total - off);
        message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, off, total, msg + off, n);
        e = step(&disc, WSH_EV_PACKET_RX, pkt, a);
        off = (uint16_t)(off + n);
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
    uint8_t pkt[WSH_PKT_SIZE], body[16] = { 0 };
    wsh_action a;

    run_to("device-info", &a);                  /* one flipped bit */
    body[8] = 1;
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 9, body, 9);
    pkt[20] ^= 1;
    expect_fail(pkt, WSH_E_CRC, "device-info");

    run_to("device-info", &a);                  /* wrong device code */
    message(pkt, WSH_FLAG_READ, WSH_DEV_MGMT, 0, 9, body, 9);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", &a);                  /* wrong flags */
    message(pkt, WSH_FLAG_WRITE, WSH_DEV_INFO, 0, 9, body, 9);
    expect_fail(pkt, WSH_E_PROTO, "device-info");

    run_to("device-info", &a);                  /* shorter than the count byte */
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 8, body, 8);
    expect_fail(pkt, WSH_E_FRAME, "device-info");
    run_to("device-info", &a);                  /* shorter than the message header */
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 3, body, 3);
    expect_fail(pkt, WSH_E_FRAME, "device-info");

    for (int count = 0; count <= (int)WSH_IFACE_MAX + 1; count += WSH_IFACE_MAX + 1) {
        run_to("device-info", &a);              /* no interface, or too many */
        body[8] = (uint8_t)count;
        message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 9, body, 9);
        expect_fail(pkt, WSH_E_UNSUPPORTED, "device-info");
    }

    run_to("boot", &a);                         /* answers in the wrong order */
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 9, body, 9);
    expect_fail(pkt, WSH_E_PROTO, "boot");

    run_to("device-info", &a);                  /* a second fragment that skips ahead */
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 300, body, 16);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 32, 300, body, 16);
    expect_fail(pkt, WSH_E_PROTO, "device-info");
}

static void test_events(void)
{
    wsh_action a;
    uint8_t pkt[WSH_PKT_SIZE] = { 0 };

    CHECK(wsh_disc_init(&disc, &wsh_wire_asm, &wsh_disc_script_asm) == WSH_OK);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_E_PROTO);
    CHECK(strcmp(a.step, "idle") == 0);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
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
    return wsh_disc_init(&disc, &wsh_wire_asm, &s);
}

static void test_script_checks(void)
{
    wsh_disc_row r[WSH_SCRIPT_MAX];
    wsh_wire w = wsh_wire_asm;
    uint32_t n = wsh_disc_script_asm.n;

#define RESET() memcpy(r, wsh_disc_script_asm.rows, n * sizeof r[0])
    RESET(); CHECK(init_with(r, n) == WSH_OK);
    CHECK(init_with(r, 0) == WSH_E_PARAM);
    CHECK(init_with(r, WSH_SCRIPT_MAX + 1) == WSH_E_PARAM);
    CHECK(init_with(NULL, n) == WSH_E_PARAM);
    RESET(); r[0].opts = 0;                  CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[0].dev = WSH_DEV_COUNT;       CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].tx_flag = WSH_FLAG_COUNT;  CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[1].req_len = WSH_REQ_MAX + 1; CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[4].iface_off = 8;             CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[3].take = WSH_TAKE_NONE;      CHECK(init_with(r, n) == WSH_E_PARAM);
    RESET(); r[5].opts = WSH_ROW_SEND | WSH_ROW_RECV;
    CHECK(init_with(r, n) == WSH_E_PARAM);
    w.msg_hdr_size = WSH_MSG_HDR_MAX + 1;
    CHECK(wsh_disc_init(&disc, &w, &wsh_disc_script_asm) == WSH_E_PARAM);
    w = wsh_wire_asm; w.crc_off = 400;
    CHECK(wsh_disc_init(&disc, &w, &wsh_disc_script_asm) == WSH_E_PARAM);
#undef RESET
}

/* The order of the requests is data: a two-row script runs without code changes. */
static void test_other_script(void)
{
    static wsh_disc_row r[2];
    static wsh_disc_script s = { .name = "t", .n = 2, .rows = r };
    uint8_t pkt[WSH_PKT_SIZE], body[9] = { 0 };
    wsh_action a;

    r[0] = wsh_disc_script_asm.rows[3]; /* device-info */
    r[1] = wsh_disc_script_asm.rows[1]; /* cs-timing, send only */
    CHECK(wsh_disc_init(&disc, &wsh_wire_asm, &s) == WSH_OK);
    CHECK(step(&disc, WSH_EV_START, NULL, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
    CHECK(step(&disc, WSH_EV_SENT, NULL, &a) == WSH_OK && a.type == WSH_ACT_WAIT_READY);
    CHECK(step(&disc, WSH_EV_READY_SEEN, NULL, &a) == WSH_OK);
    body[8] = 2;
    message(pkt, WSH_FLAG_READ, WSH_DEV_INFO, 0, 9, body, 9);
    CHECK(step(&disc, WSH_EV_PACKET_RX, pkt, &a) == WSH_OK && a.type == WSH_ACT_SEND_PACKET);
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
