/* SPDX-License-Identifier: MIT */
/*
 * Host test of the portable glue of WatariSpiHid.sys: mode gate, property store, error mapping, reset pulse, chip select
 * timing, ready wait, discovery against a silent device, poll step with a scripted keyboard packet. Virtual time, fixed
 * data. The Windows calls (WDF, VHF, MMIO) are not covered here: they are not compiled on the host.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wshdrv_glue.h"

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)

static const wsh_wire *W = &wsh_wire_apple;

/* ---- fake platform ---- */
typedef struct fake {
    uint64_t now;
    bool     ready_level;            /* what the ready pin reads */
    bool     ready_once;             /* the line goes idle after the next transfer */
    uint8_t  next_pkt[WSH_PKT_SIZE]; /* what an RX transaction clocks in */
    bool     xfer_fail;
    bool     cs_state;
    uint32_t n_cs_on, n_cs_off, n_xfer;
    uint64_t cs_on_at, cs_off_at, last_off_at;
    uint64_t min_gap;                /* smallest observed (cs on) - (previous cs off) */
    uint64_t min_setup;              /* smallest (first xfer) - (cs on) */
    uint64_t on_at_xfer;
    bool     enable_log[8];
    uint32_t n_enable;
    uint64_t enable_at[8];
    uint32_t tx_len_seen;
    uint32_t max_timeout;            /* largest transfer timeout asked for */
    uint64_t busy_us;                /* time spent in stalls short enough to be busy waits (<= 1000 us) */
} fake;

static wsh_err f_enable(void *c, bool lvl) { fake *f = c; f->enable_log[f->n_enable % 8] = lvl; f->enable_at[f->n_enable % 8] = f->now; f->n_enable++; return WSH_OK; }
static wsh_err f_ready(void *c, bool *lvl) { fake *f = c; *lvl = f->ready_level; return WSH_OK; }
static wsh_err f_cs(void *c, bool a)
{
    fake *f = c;
    if (a) {
        CHECK(!f->cs_state);
        if (f->n_cs_off && f->now - f->last_off_at < f->min_gap)
            f->min_gap = f->now - f->last_off_at;
        f->cs_on_at = f->now;
        f->n_cs_on++;
    } else {
        CHECK(f->cs_state);
        f->last_off_at = f->now;
        f->cs_off_at = f->now;
        f->n_cs_off++;
    }
    f->cs_state = a;
    return WSH_OK;
}
static wsh_err f_xfer(void *c, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t to)
{
    fake *f = c;
    if (to > f->max_timeout)
        f->max_timeout = to;
    CHECK(f->cs_state);
    if (f->now - f->cs_on_at < f->min_setup)
        f->min_setup = f->now - f->cs_on_at;
    f->n_xfer++;
    if (f->xfer_fail) {
        if (f->ready_once) {
            f->ready_level = true;
            f->ready_once = false;
        }
        return WSH_E_TIMEOUT;
    }
    if (tx)
        f->tx_len_seen = len;
    if (rx)
        memcpy(rx, f->next_pkt, len < WSH_PKT_SIZE ? len : WSH_PKT_SIZE);
    if (f->ready_once) {
        f->ready_level = true;
        f->ready_once = false;
    }
    f->now += len;                       /* 1 us per byte: a bus around 8 MHz */
    return WSH_OK;
}
static uint64_t f_now(void *c) { return ((fake *)c)->now; }
static void f_stall(void *c, uint32_t us) { fake *f = c; f->now += us; if (us <= 1000u) f->busy_us += us; }

static fake fk;
static const wshdrv_ops OPS = { &fk, f_enable, f_ready, f_cs, f_xfer, f_now, f_stall };

static void fake_reset(void)
{
    memset(&fk, 0, sizeof fk);
    fk.min_gap = UINT64_MAX;
    fk.min_setup = UINT64_MAX;
}

static void build_kbd_packet(uint8_t pkt[WSH_PKT_SIZE], const uint8_t *rep, uint16_t n)
{
    uint8_t m[64];
    uint32_t total;
    wsh_msg_hdr mh = { .type0 = 0x10, .type1 = 0x01, .type2 = 0, .id = 1, .length = n };
    wsh_pkt_hdr ph = { .flags = W->flag[WSH_FLAG_READ], .device = W->dev[WSH_DEV_KEYBOARD], .length = 0 };

    CHECK(wsh_msg_build(W, &mh, rep, m, sizeof m, &total) == WSH_OK);
    ph.length = (uint16_t)total;
    CHECK(wsh_pkt_encode(W, &ph, m, pkt) == WSH_OK);
}

/* ---- tests ---- */
static void good_props(wshdrv_props *p, const char *mode)
{
    wshdrv_props_init(p);
    CHECK(wshdrv_props_set(p, "wsh,mode", mode, 0) == 1);
    CHECK(wshdrv_props_set(p, "wsh,regmap", "v1", 0) == 1);
    CHECK(wshdrv_props_set(p, "wsh,enable-pin", NULL, 195) == 1);
    CHECK(wshdrv_props_set(p, "wsh,ready-pin", NULL, 13) == 1);
    CHECK(wshdrv_props_set(p, "wsh,ref-clk-hz", NULL, 24000000u) == 1);
}

static void test_props_and_mode(void)
{
    wshdrv_props p;
    enum wsh_mode m = WSH_MODE_IRQ;

    good_props(&p, "poll");
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_OK && m == WSH_MODE_POLL);
    CHECK(p.bus_hz == WSHDRV_BUS_HZ_DEFAULT && p.enable_res == 1 && p.ready_res == 2);

    /* every mode but poll is refused, and says which */
    good_props(&p, "irq");   CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_IRQ && m == WSH_MODE_OFF);
    good_props(&p, "probe"); CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_PROBE);
    good_props(&p, "off");   CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_OFF);
    good_props(&p, "POLL");  CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_OFF);   /* case matters */
    good_props(&p, "dma");   CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_OFF);

    /* a mode refusal does not depend on the other properties */
    wshdrv_props_init(&p);
    CHECK(wshdrv_props_set(&p, "wsh,mode", "irq", 0) == 1);
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_MODE_IRQ);

    /* no mode property at all: refused, fail closed */
    wshdrv_props_init(&p);
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);

    /* a required property missing or with a bad value */
    good_props(&p, "poll"); p.seen &= ~WSHDRV_P_EN_PIN;    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);
    wshdrv_props_init(&p);
    CHECK(wshdrv_props_set(&p, "wsh,mode", "poll", 0) == 1);
    CHECK(wshdrv_props_set(&p, "wsh,regmap", "v1", 0) == 1);
    CHECK(wshdrv_props_set(&p, "wsh,enable-pin", "195", 0) == -1);              /* string where an integer belongs */
    CHECK(wshdrv_props_set(&p, "wsh,ready-pin", NULL, 0x100000000ull) == -1);   /* over 32 bits */
    CHECK(wshdrv_props_set(&p, "wsh,regmap", NULL, 1) == -1);                   /* integer where a string belongs */
    CHECK(wshdrv_props_set(&p, "wsh,regmap", "a-very-long-register-map-name", 0) == -1);
    CHECK(wshdrv_props_set(&p, "wsh,unknown", NULL, 1) == 0);                   /* not ours: ignored */
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);

    good_props(&p, "poll"); CHECK(wshdrv_props_set(&p, "wsh,regmap", "v9", 0) == 1);
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_REGMAP_NAME);
    good_props(&p, "poll"); p.ref_clk_hz = 0;                        CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);
    good_props(&p, "poll"); p.enable_res = p.ready_res;              CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);
    good_props(&p, "poll"); p.enable_res = 0;                        CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);
    good_props(&p, "poll"); p.ready_res = 3;                         CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PROPS);
    good_props(&p, "poll");
    CHECK(wshdrv_props_set(&p, "wsh,enable-res", NULL, 2) == 1 && wshdrv_props_set(&p, "wsh,ready-res", NULL, 1) == 1);
    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PINS);              /* only the roles measured on the machine may be written */
    good_props(&p, "poll"); p.enable_pin = 13; p.ready_pin = 195;    CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PINS);
    good_props(&p, "poll"); p.enable_pin = 196;                      CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PINS);
    good_props(&p, "poll"); p.ready_pin = 14;                        CHECK(wshdrv_check_props(&p, &m) == WSHDRV_E_PINS);
    CHECK(strcmp(wshdrv_verdict_str(WSHDRV_E_PINS), "pins") == 0);

    CHECK(wshdrv_regmap_by_name("v1") == &wsh_regmap_v1 && wshdrv_regmap_by_name(NULL) == NULL);
    CHECK(strcmp(wshdrv_verdict_str(WSHDRV_E_MODE_IRQ), "mode-irq") == 0);
}

static void test_error_map(void)
{
    CHECK(wshdrv_nt_of(WSH_OK) == WSHDRV_NT_SUCCESS);
    CHECK(wshdrv_nt_of(WSH_E_REGMAP) == WSHDRV_NT_CONFIG_ERROR);
    CHECK(wshdrv_nt_of(WSH_E_TIMEOUT) == WSHDRV_NT_IO_TIMEOUT);
    CHECK(wshdrv_nt_of(WSH_E_CRC) == WSHDRV_NT_CRC_ERROR);
    CHECK(wshdrv_nt_of(WSH_E_PROTO) == WSHDRV_NT_PROTOCOL_ERROR);
    CHECK(wshdrv_nt_of(WSH_E_NOTREADY) == WSHDRV_NT_NOT_READY);
    CHECK(wshdrv_nt_of(WSH_E_DESC) == WSHDRV_NT_DATA_ERROR);
    CHECK(wshdrv_nt_of((wsh_err)99) == WSHDRV_NT_DATA_ERROR);        /* a value outside the enum fails, never succeeds */
    for (int e = WSH_E_PARAM; e <= WSH_E_NOTREADY; e++)
        CHECK(wshdrv_nt_of((wsh_err)e) != WSHDRV_NT_SUCCESS);
}

static void test_reset_pulse(void)
{
    wshdrv_link l;
    uint64_t spent = 0;

    fake_reset();
    CHECK(wshdrv_link_init(&l, &OPS, W, true) == WSH_OK);
    CHECK(wshdrv_reset_pulse(&l) == WSH_OK);
    CHECK(fk.n_enable == W->timing.n_pwr);
    for (uint32_t i = 0; i < W->timing.n_pwr; i++) {
        CHECK(fk.enable_log[i] == (W->timing.pwr[i].level != 0));
        spent += wsh_wait_min_us(W->timing.pwr[i].wait_us);
    }
    CHECK(fk.now == spent);                                          /* every wait carries the minimum margin */
    CHECK(wshdrv_link_init(&l, &OPS, NULL, true) == WSH_E_PARAM);
}

static void test_cs_timing(void)
{
    wshdrv_link l;
    uint8_t pkt[WSH_PKT_SIZE];

    fake_reset();
    fk.ready_level = false;
    CHECK(wshdrv_link_init(&l, &OPS, W, true) == WSH_OK);
    CHECK(wshdrv_recv_packet(&l, pkt) == WSH_OK);
    CHECK(wshdrv_recv_packet(&l, pkt) == WSH_OK);
    CHECK(fk.n_cs_on == 2 && fk.n_cs_off == 2 && !fk.cs_state);
    CHECK(fk.min_gap >= wsh_wait_min_us(W->timing.cs_inactive_us));
    CHECK(fk.min_setup >= wsh_wait_min_us(W->timing.cs_setup_us));

    /* a failed transfer still releases chip select and reports the first error */
    fk.xfer_fail = true;
    CHECK(wshdrv_recv_packet(&l, pkt) == WSH_E_TIMEOUT);
    CHECK(!fk.cs_state && fk.n_cs_on == fk.n_cs_off);
    CHECK(wshdrv_recv_packet(&l, NULL) == WSH_E_PARAM);
}

static void test_silent_device(void)
{
    wshdrv_link l;
    static wsh_disc d;
    const wsh_disc_result *res = (const wsh_disc_result *)1;
    const char *step = NULL;
    wsh_err e;

    fake_reset();
    fk.ready_level = true;               /* never asserted (active low) */
    CHECK(wshdrv_link_init(&l, &OPS, W, true) == WSH_OK);
    e = wshdrv_discover(&l, &d, &wsh_disc_script_m1, &res, &step);
    CHECK(e == WSH_E_TIMEOUT);
    CHECK(res == NULL && step != NULL && step[0] != 0);              /* the failing row is named */
    CHECK(fk.n_cs_on == 0);                                          /* nothing was clocked at a silent line */
    CHECK(fk.now >= W->timing.cmd_timeout_us);                       /* and the wait lasted the table's timeout */
    CHECK(fk.busy_us <= 5000u);                                      /* most of it asleep, not spinning a core */
    CHECK(!fk.cs_state);

    /* null arguments */
    CHECK(wshdrv_discover(NULL, &d, &wsh_disc_script_m1, &res, &step) == WSH_E_PARAM);
    CHECK(wshdrv_discover(&l, &d, &wsh_disc_script_m1, NULL, &step) == WSH_E_PARAM);
}

static void test_poll_step(void)
{
    wshdrv_link l;
    static wsh_input in;
    static const uint8_t rep[8] = { 0x02, 0, 0x04, 0x05, 0, 0, 0, 0 };
    const uint8_t *r;
    uint32_t len;
    bool got;

    fake_reset();
    CHECK(wshdrv_link_init(&l, &OPS, W, true) == WSH_OK);
    CHECK(wsh_input_init(&in) == WSH_OK);

    /* line idle: nothing is clocked */
    fk.ready_level = true;
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_OK);
    CHECK(!got && r == NULL && len == 0 && fk.n_cs_on == 0 && l.idle_polls == 1);

    /* line asserted: one packet, one report */
    build_kbd_packet(fk.next_pkt, rep, sizeof rep);
    fk.ready_level = false;
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_OK);
    CHECK(got && r != NULL && len == 8 && memcmp(r, rep, 8) == 0);
    CHECK(fk.n_cs_on == 1 && fk.n_cs_off == 1);

    /* a corrupted packet is an error, counted, and the pump stays usable */
    fk.next_pkt[40] ^= 0xff;
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_E_CRC);
    CHECK(got && r == NULL && len == 0 && l.bus_errors == 1);
    build_kbd_packet(fk.next_pkt, rep, sizeof rep);
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_OK && len == 8);

    /* a bus error: counted, chip select released */
    fk.xfer_fail = true;
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_E_TIMEOUT);
    CHECK(!got && !fk.cs_state && l.bus_errors == 2);

    /* a packet of another device is consumed and delivers nothing */
    fk.xfer_fail = false;
    {
        uint8_t m[64], d0[4] = { 1, 2, 3, 4 };
        uint32_t total;
        wsh_msg_hdr mh = { .type0 = 0x10, .type1 = 1, .id = 2, .length = 4 };
        wsh_pkt_hdr ph = { .flags = W->flag[WSH_FLAG_READ], .device = W->dev[WSH_DEV_TRACKPAD] };
        CHECK(wsh_msg_build(W, &mh, d0, m, sizeof m, &total) == WSH_OK);
        ph.length = (uint16_t)total;
        CHECK(wsh_pkt_encode(W, &ph, m, fk.next_pkt) == WSH_OK);
    }
    CHECK(wshdrv_poll_step(&l, &in, &got, &r, &len) == WSH_OK && got && r == NULL && len == 0);

    CHECK(wshdrv_poll_step(&l, NULL, &got, &r, &len) == WSH_E_PARAM);
}

/* ---- the poll tick: lost packets, failed submits, a dead controller ---- */
typedef struct sink { uint8_t rep[64][8]; uint32_t n, fail_next, calls; } sink;

static wsh_err f_submit(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    sink *k = c;

    CHECK(len == 8 && id == 0 && k->n < 64);
    k->calls++;
    if (k->fail_next) {
        k->fail_next--;
        return WSH_E_NOTREADY;
    }
    memcpy(k->rep[k->n++], buf, len);
    return WSH_OK;
}

static const uint8_t ENTER[8] = { 0, 0, 0x28, 0, 0, 0, 0, 0 };
static const uint8_t KEY_A[8] = { 0, 0, 0x04, 0, 0, 0, 0, 0 };
static const uint8_t NONE[8]  = { 0 };

static struct { wshdrv_link l; wsh_input in; wshdrv_poll p; wsh_hid_summary s; uint8_t frame[64]; sink k; } T;

static void tick_setup(void)
{
    fake_reset();
    memset(&T.k, 0, sizeof T.k);
    memset(&T.s, 0, sizeof T.s);
    T.s.max_input_bytes = 8;
    CHECK(wshdrv_link_init(&T.l, &OPS, W, true) == WSH_OK);
    CHECK(wsh_input_init(&T.in) == WSH_OK);
    wshdrv_poll_init(&T.p);
    fk.ready_level = true;
}

/* one tick in which the keyboard offers `rep` once; corrupt: the packet fails its CRC */
static bool tick_packet(const uint8_t *rep, bool corrupt)
{
    build_kbd_packet(fk.next_pkt, rep, 8);
    if (corrupt)
        fk.next_pkt[40] ^= 0xff;
    fk.ready_level = false;
    fk.ready_once = true;
    return wshdrv_poll_tick(&T.p, &T.l, &T.in, &T.s, T.frame, sizeof T.frame, f_submit, &T.k);
}

static bool tick_idle(void)
{
    fk.ready_level = true;
    return wshdrv_poll_tick(&T.p, &T.l, &T.in, &T.s, T.frame, sizeof T.frame, f_submit, &T.k);
}

#define SENT(i, r) CHECK(T.k.n > (i) && memcmp(T.k.rep[i], (r), 8) == 0)

static void test_lost_key_up(void)
{
    tick_setup();
    CHECK(tick_packet(ENTER, false) && T.k.n == 1);
    CHECK(tick_packet(NONE, true));                  /* the release of Enter is corrupted */
    CHECK(T.k.n == 2); SENT(1, NONE);                /* released at once, not held until the next key */
    CHECK(tick_packet(KEY_A, false));                /* normal reports resume with the next one read */
    CHECK(T.k.n == 3); SENT(2, KEY_A);

    /* the same for a bus timeout and for a report longer than the descriptor allows */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    fk.xfer_fail = true;
    CHECK(tick_packet(NONE, false) && T.k.n == 2); SENT(1, NONE);

    tick_setup();
    CHECK(tick_packet(ENTER, false));
    T.s.max_input_bytes = 4;                         /* every further report is dropped by the framing check */
    CHECK(tick_packet(NONE, false) && T.p.dropped == 1 && T.k.n == 2); SENT(1, NONE);
}

static void test_lost_key_down(void)
{
    tick_setup();
    CHECK(tick_packet(ENTER, true) && T.k.n == 0);   /* nothing was ever given to the host: nothing to release */
    CHECK(tick_packet(NONE, false) && T.k.n == 1); SENT(0, NONE);
    CHECK(tick_packet(KEY_A, true) && T.k.n == 2); SENT(1, NONE);
}

static void test_failed_submit(void)
{
    /* the key-up is refused by the host: a release goes out in the same tick */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    T.k.fail_next = 1;
    CHECK(tick_packet(NONE, false));
    CHECK(T.k.n == 2 && T.p.submit_failed == 1); SENT(1, NONE);

    /* the release is refused too: it is retried on idle ticks, and no key report passes before it is in */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    T.k.fail_next = 3;
    CHECK(tick_packet(NONE, false) && T.k.n == 1);   /* report and release refused */
    CHECK(tick_packet(KEY_A, false) && T.k.n == 1);  /* release refused again: the new report is discarded */
    CHECK(T.p.discarded == 1);
    CHECK(tick_idle() && T.k.n == 2); SENT(1, NONE);
    CHECK(tick_idle() && T.k.n == 2);
    CHECK(tick_packet(KEY_A, false) && T.k.n == 3); SENT(2, KEY_A);

    /* D0 exit releases whatever was given to the host */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    wshdrv_poll_release(&T.p, f_submit, &T.k);
    CHECK(T.k.n == 2); SENT(1, NONE);
}

static void test_repeated_errors(void)
{
    uint32_t ticks = 0, attempts;

    tick_setup();
    CHECK(tick_packet(ENTER, false));
    fk.xfer_fail = true;
    fk.ready_level = false;
    fk.n_xfer = 0;
    while (wshdrv_poll_tick(&T.p, &T.l, &T.in, &T.s, T.frame, sizeof T.frame, f_submit, &T.k)) {
        ticks++;
        CHECK(ticks < 10000);
    }
    attempts = fk.n_xfer;
    CHECK(T.p.dead && attempts == WSHDRV_FAIL_MAX);  /* a bounded number of attempts */
    CHECK(ticks > 1000);                             /* spread out: the backoff skipped most ticks */
    CHECK(fk.max_timeout <= WSHDRV_XFER_TIMEOUT_US);
    CHECK(T.k.n >= 2); SENT(T.k.n - 1, NONE);
    CHECK(!tick_idle() && fk.n_xfer == attempts);    /* dead: the controller is not touched again */

    /* errors below the limit: a good packet clears the count and the backoff */
    tick_setup();
    fk.xfer_fail = true;
    for (int i = 0; i < 40; i++)
        CHECK(tick_packet(KEY_A, false));
    CHECK(T.p.fails > 3);
    fk.xfer_fail = false;
    while (T.p.skip)
        CHECK(tick_idle());
    CHECK(tick_packet(KEY_A, false) && T.p.fails == 0 && T.p.skip == 0 && T.k.n == 1);

    /* the first errors cost no tick: typing latency after a single bad packet is unchanged */
    tick_setup();
    CHECK(tick_packet(KEY_A, true) && T.p.skip == 0);
    CHECK(tick_packet(KEY_A, false) && T.k.n == 1);
}

static void test_frame_report(void)
{
    wsh_hid_summary s;
    uint8_t out[32], id = 9;
    uint32_t n = 0;
    static const uint8_t rep[8] = { 0, 0, 4, 0, 0, 0, 0, 0 };

    memset(&s, 0, sizeof s);
    s.max_input_bytes = 8;
    CHECK(wshdrv_frame_report(&s, rep, 8, out, sizeof out, &n, &id) == WSH_OK);
    CHECK(n == 8 && id == 0 && memcmp(out, rep, 8) == 0);           /* unchanged, no ID */
    CHECK(wshdrv_frame_report(&s, rep, 8, out, 4, &n, &id) == WSH_E_PARAM);   /* does not fit the buffer */
    {
        uint8_t big[16] = { 0 };
        CHECK(wshdrv_frame_report(&s, big, 9, out, sizeof out, &n, &id) == WSH_E_FRAME);   /* longer than the descriptor */
    }
    s.uses_report_ids = true;                                       /* the ID byte is part of the report */
    {
        uint8_t withid[9] = { 1, 0, 0, 4, 0, 0, 0, 0, 0 };
        CHECK(wshdrv_frame_report(&s, withid, 9, out, sizeof out, &n, &id) == WSH_OK && n == 9 && id == 1);
        CHECK(wshdrv_frame_report(&s, withid, 10, out, sizeof out, &n, &id) == WSH_E_FRAME);
    }
    CHECK(wshdrv_frame_report(&s, rep, 0, out, sizeof out, &n, &id) == WSH_E_PARAM);
}

static void test_find_keyboard(void)
{
    static wsh_disc_result r;

    memset(&r, 0, sizeof r);
    CHECK(wshdrv_find_keyboard(&r) == -1 && wshdrv_find_keyboard(NULL) == -1);
    r.n_iface = 3;
    r.iface[1].desc_len = 10; r.iface[1].summary.n_top = 1;
    r.iface[1].summary.top[0].page = 1; r.iface[1].summary.top[0].usage = WSH_HID_USAGE_MOUSE;
    CHECK(wshdrv_find_keyboard(&r) == -1);
    r.iface[2].desc_len = 10; r.iface[2].summary.n_top = 1;
    r.iface[2].summary.top[0].page = 1; r.iface[2].summary.top[0].usage = WSH_HID_USAGE_KEYBOARD;
    CHECK(wshdrv_find_keyboard(&r) == 2);
}

/* A register file for the SPI3 pin function words: no write callback exists. */
static uint32_t func_rd(void *c, uint64_t off) { return ((uint32_t *)c)[off / 4]; }

static void test_pinfunc(void)
{
    static uint32_t reg[64];
    wsh_io io = { reg, func_rd, NULL, NULL, NULL };
    wsh_pinmap pm = wsh_pinmap_v1;

    pm.win_len = sizeof reg;
    pm.mode = WSH_MODE_POLL;
    /* the words read on the j293 before the first write (re/m3a-spikbd-measurements.md) */
    reg[46] = 0x00874220; reg[47] = 0x00874220; reg[48] = 0x008742a0; reg[49] = 0x00874221;
    CHECK(wshdrv_check_pinfunc(&io, &pm) == WSH_OK);
    reg[48] = 0x00874200;                                            /* GPIO function: SPI3 does not reach the keyboard */
    CHECK(wshdrv_check_pinfunc(&io, &pm) == WSH_E_UNSUPPORTED);
    reg[48] = 0xffffffffu;
    CHECK(wshdrv_check_pinfunc(&io, &pm) == WSH_E_TIMEOUT);
    pm.n_func = 0;
    CHECK(wshdrv_check_pinfunc(&io, &pm) == WSH_E_REGMAP);           /* nothing to check is a refusal, never a pass */
    CHECK(wshdrv_check_pinfunc(&io, NULL) == WSH_E_PARAM);
}

static void test_first_collection(void)
{
    static const uint8_t two[] = {
        0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x85, 0x01, 0x75, 0x08, 0x95, 0x08, 0x81, 0x02, 0xc0,   /* keyboard */
        0x05, 0x0c, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x52, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02, 0xc0,   /* consumer */
    };
    static const uint8_t nested[] = { 0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0xa1, 0x00, 0xc0, 0xc0 };
    static const uint8_t open_end[] = { 0x05, 0x01, 0x09, 0x06, 0xa1, 0x01 };
    static const uint8_t cut[] = { 0x05, 0x01, 0x26, 0xff };
    wsh_hid_summary s;

    CHECK(wshdrv_first_collection_len(two, sizeof two) == 15);
    CHECK(wsh_hid_desc_check(two, 15, &s) == WSH_OK && s.n_top == 1 && s.top[0].usage == WSH_HID_USAGE_KEYBOARD);
    CHECK(wshdrv_first_collection_len(two, 15) == 15);
    CHECK(wshdrv_first_collection_len(nested, sizeof nested) == sizeof nested);
    CHECK(wshdrv_first_collection_len(open_end, sizeof open_end) == 0);
    CHECK(wshdrv_first_collection_len(cut, sizeof cut) == 0);
    CHECK(wshdrv_first_collection_len(NULL, 4) == 0);
}

int main(void)
{
    test_lost_key_up();
    test_lost_key_down();
    test_failed_submit();
    test_repeated_errors();
    test_pinfunc();
    test_first_collection();
    test_props_and_mode();
    test_error_map();
    test_reset_pulse();
    test_cs_timing();
    test_silent_device();
    test_poll_step();
    test_frame_report();
    test_find_keyboard();
    puts("wshdrv glue tests passed");
    return 0;
}
