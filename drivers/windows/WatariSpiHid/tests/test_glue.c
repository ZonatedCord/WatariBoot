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
    uint8_t  q[64][WSH_PKT_SIZE];    /* a queue of packets; while it holds any, the ready line is asserted (active low) */
    uint32_t q_n, q_at;
} fake;

static wsh_err f_enable(void *c, bool lvl) { fake *f = c; f->enable_log[f->n_enable % 8] = lvl; f->enable_at[f->n_enable % 8] = f->now; f->n_enable++; return WSH_OK; }
static wsh_err f_ready(void *c, bool *lvl) { fake *f = c; *lvl = f->q_at < f->q_n ? false : f->ready_level; return WSH_OK; }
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
        memcpy(rx, f->q_at < f->q_n ? f->q[f->q_at++] : f->next_pkt, len < WSH_PKT_SIZE ? len : WSH_PKT_SIZE);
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
    CHECK(strcmp(step, "device-info") == 0);
    CHECK(fk.n_cs_on == 1 + WSH_DISC_RESENDS && fk.n_xfer == 2 * fk.n_cs_on);   /* only the request and its status, never a read */
    CHECK(fk.now >= W->timing.cmd_timeout_us);                       /* and the wait lasted the table's timeout */
    CHECK(fk.busy_us <= 5000u * (2u + WSH_DISC_RESENDS));             /* per wait; most of it asleep, not spinning a core */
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

/* ---- the poll tick: lost packets, failed submits, a failing bus ---- */
typedef struct sink { uint8_t rep[64][8]; uint32_t n, fail_next, calls; } sink;

static wsh_err f_submit(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    sink *k = c;

    CHECK(len == 8 && id == 0);
    k->calls++;
    if (k->fail_next) {
        k->fail_next--;
        return WSH_E_NOTREADY;
    }
    if (k->n == 64) {                        /* a long fault releases hundreds of times: keep the last 64 */
        memmove(k->rep[0], k->rep[1], 63 * sizeof k->rep[0]);
        k->n--;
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
    CHECK(tick_packet(NONE, false) && T.p.kbd.dropped == 1 && T.k.n == 2); SENT(1, NONE);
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
    CHECK(T.k.n == 2 && T.p.kbd.submit_failed == 1); SENT(1, NONE);

    /* the release is refused too: it is retried on idle ticks, and no key report passes before it is in */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    T.k.fail_next = 3;
    CHECK(tick_packet(NONE, false) && T.k.n == 1);   /* report and release refused */
    CHECK(tick_packet(KEY_A, false) && T.k.n == 1);  /* release refused again: the new report is discarded */
    CHECK(T.p.kbd.discarded == 1);
    CHECK(tick_idle() && T.k.n == 2); SENT(1, NONE);
    CHECK(tick_idle() && T.k.n == 2);
    CHECK(tick_packet(KEY_A, false) && T.k.n == 3); SENT(2, KEY_A);

    /* D0 exit releases whatever was given to the host */
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    wshdrv_poll_release(&T.p, f_submit, &T.k);
    CHECK(T.k.n == 2); SENT(1, NONE);
}

static bool tick_raw(void)
{
    return wshdrv_poll_tick(&T.p, &T.l, &T.in, &T.s, T.frame, sizeof T.frame, f_submit, &T.k);
}

/* the ready line asserted and every transfer failing, for `n` ticks */
static void fail_ticks(uint32_t n)
{
    fk.xfer_fail = true;
    fk.ready_level = false;
    fk.ready_once = false;
    for (uint32_t i = 0; i < n; i++)
        CHECK(tick_raw() && T.p.skip <= 32u);        /* never gives up, never pauses longer than 32 ticks */
}

static void test_long_failure(void)
{
    uint32_t attempts, n;

    tick_setup();
    CHECK(tick_packet(ENTER, false));
    fk.n_xfer = 0;
    fail_ticks(10000);
    attempts = fk.n_xfer;
    CHECK(attempts > 290 && attempts < 320 && T.p.fails == attempts);   /* one in 33 ticks: still trying, rarely */
    CHECK(fk.max_timeout <= WSHDRV_XFER_TIMEOUT_US);
    CHECK(T.k.n >= 2); SENT(T.k.n - 1, NONE);
    /* the fault ends with a key waiting: it is read within one pause, and speed is normal at once */
    fk.xfer_fail = false;
    T.k.n = 0;
    build_kbd_packet(fk.next_pkt, KEY_A, 8);
    fk.ready_level = false;
    fk.ready_once = true;
    for (n = 0; fk.ready_once; n++)
        CHECK(n < 33 && tick_raw());
    CHECK(T.p.fails == 0 && T.p.skip == 0 && T.k.n == 1); SENT(0, KEY_A);
    CHECK(tick_packet(NONE, false) && T.k.n == 2); SENT(1, NONE);
}

/* the host refused the releases during the fault: they go out before the first new report */
static void test_release_first_after_failure(void)
{
    tick_setup();
    CHECK(tick_packet(ENTER, false));
    T.k.fail_next = 100000;
    fail_ticks(2000);
    CHECK(T.k.n == 1);
    T.k.fail_next = 0;
    fk.xfer_fail = false;
    build_kbd_packet(fk.next_pkt, KEY_A, 8);
    fk.ready_once = true;
    for (uint32_t n = 0; fk.ready_once; n++)
        CHECK(n < 33 && tick_raw());
    CHECK(T.k.n == 3);
    SENT(1, NONE);
    SENT(2, KEY_A);
}

static void test_no_wrap(void)
{
    tick_setup();
    T.p.fails = UINT32_MAX - 1u;
    for (int i = 0; i < 5; i++) {
        T.p.skip = 0;
        fail_ticks(1);
        CHECK(T.p.fails == UINT32_MAX && T.p.skip == 32u);
    }
    T.p.skip = 0;
    CHECK(tick_packet(KEY_A, true) && T.p.fails == UINT32_MAX && T.p.skip == 32u);   /* the bad packet path too */
}

/* an idle line after errors: 4 quiet polls forget them, one does not */
static void test_idle_after_errors(void)
{
    tick_setup();
    fail_ticks(2000);
    fk.xfer_fail = false;
    while (T.p.skip)
        CHECK(tick_idle());
    for (int i = 0; i < 3; i++)
        CHECK(tick_idle() && T.p.fails > 3 && T.p.skip == 0);        /* still polled every tick */
    CHECK(tick_idle() && T.p.fails == 0);
    CHECK(tick_packet(KEY_A, true) && T.p.fails == 1 && T.p.skip == 0);   /* a later bad packet costs no pause */

    /* a line that flaps between errors and one idle tick keeps backing off */
    tick_setup();
    for (int i = 0; i < 20; i++) {
        T.p.skip = 0;
        fail_ticks(1);
        T.p.skip = 0;
        CHECK(tick_idle());
    }
    CHECK(T.p.fails == 20);
}

static void test_repeated_errors(void)
{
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

/* ---- the optional pointer ---- */
typedef struct psink { uint8_t rep[96][4]; uint32_t n, fail_next, calls; } psink;

static struct { wsh_input in; wsh_hid_summary s; psink k; } P;

static wsh_err f_submit_ptr(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    psink *k = c;

    CHECK(c == &P.k && len == 4 && id == 2 && buf[0] == 2 && k->n < 96);
    k->calls++;
    if (k->fail_next) {
        k->fail_next--;
        return WSH_E_NOTREADY;
    }
    memcpy(k->rep[k->n++], buf, len);
    return WSH_OK;
}

static const uint8_t MOVE[4]  = { 2, 1, 5, 0xFB };     /* id 2, button 1, dx 5, dy -5 */
static const uint8_t STILL[4] = { 2, 0, 0, 0 };        /* the release */

#define PSENT(i, r) CHECK(P.k.n > (i) && memcmp(P.k.rep[i], (r), 4) == 0)

static void ptr_setup(bool attach)
{
    tick_setup();
    memset(&P, 0, sizeof P);
    P.s.uses_report_ids = true;
    P.s.max_input_bytes = 3;
    P.s.n_input_ids = 1;
    P.s.input_ids[0] = 2;
    CHECK(wsh_input_init_dev(&P.in, WSH_DEV_TRACKPAD) == WSH_OK);
    if (attach)
        wshdrv_poll_pointer(&T.p, &P.in, &P.s, f_submit_ptr, &P.k);
}

static void build_packet(uint8_t pkt[WSH_PKT_SIZE], enum wsh_dev_kind dev, const uint8_t *m, uint16_t off, uint16_t rem,
                         uint16_t n)
{
    wsh_pkt_hdr ph = { .flags = W->flag[WSH_FLAG_READ], .device = W->dev[dev], .offset = off, .remaining = rem, .length = n };

    CHECK(wsh_pkt_encode(W, &ph, m + off, pkt) == WSH_OK);
}

static uint32_t build_msg(uint8_t *m, uint32_t cap, const uint8_t *rep, uint16_t n)
{
    wsh_msg_hdr mh = { .type0 = 0x10, .type1 = 1, .id = 4, .length = n };
    uint32_t total;

    CHECK(wsh_msg_build(W, &mh, rep, m, cap, &total) == WSH_OK);
    return total;
}

static void queue_reset(void) { fk.q_n = fk.q_at = 0; }

static uint8_t *queue_slot(void) { CHECK(fk.q_n < 64); return fk.q[fk.q_n++]; }

static void queue_report(enum wsh_dev_kind dev, const uint8_t *rep, uint16_t n)
{
    uint8_t m[64];
    uint32_t total = build_msg(m, sizeof m, rep, n);

    build_packet(queue_slot(), dev, m, 0, 0, (uint16_t)total);
}

static bool tick_queue(void)
{
    fk.ready_level = true;               /* idle once the queue is empty */
    return wshdrv_poll_tick(&T.p, &T.l, &T.in, &T.s, T.frame, sizeof T.frame, f_submit, &T.k);
}

/* the keyboard still types, and the pointer's trouble has not touched it */
static void check_keyboard_unharmed(uint32_t sent_before)
{
    queue_reset();
    queue_report(WSH_DEV_KEYBOARD, KEY_A, 8);
    CHECK(tick_queue() && T.k.n == sent_before + 1);
    SENT(sent_before, KEY_A);
    CHECK(T.p.fails == 0 && T.p.skip == 0 && T.l.bus_errors == 0);
    CHECK(T.p.kbd.dropped == 0 && T.p.kbd.discarded == 0 && T.p.kbd.submit_failed == 0);
}

static void test_find_pointer(void)
{
    static wsh_disc_result r;

    memset(&r, 0, sizeof r);
    CHECK(wshdrv_find_pointer(NULL) == -1 && wshdrv_find_pointer(&r) == -1);
    r.n_iface = 3;
    CHECK(wshdrv_find_pointer(&r) == -1);                            /* lost: no descriptor */
    r.iface[2].desc_len = 10; r.iface[2].summary.n_top = 1;
    r.iface[2].summary.top[0].page = 1; r.iface[2].summary.top[0].usage = WSH_HID_USAGE_MOUSE;
    CHECK(wshdrv_find_pointer(&r) == 2);
    r.iface[2].summary.top[0].usage = WSH_HID_USAGE_KEYBOARD;        /* not a mouse */
    CHECK(wshdrv_find_pointer(&r) == -1);
    r.iface[2].summary.top[0].usage = WSH_HID_USAGE_MOUSE;
    r.iface[2].summary.top[0].page = 0x0d;                           /* digitizer page */
    CHECK(wshdrv_find_pointer(&r) == -1);
    r.iface[2].summary.top[0].page = 1;
    r.n_iface = 2;                                                   /* no such interface */
    CHECK(wshdrv_find_pointer(&r) == -1);
    r.n_iface = 3;
    r.iface[1] = r.iface[2]; r.iface[2].desc_len = 0;                /* a mouse that is not the trackpad device */
    CHECK(wshdrv_find_pointer(&r) == -1);
}

static void test_routing(void)
{
    ptr_setup(true);
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    queue_report(WSH_DEV_KEYBOARD, ENTER, 8);
    queue_report(WSH_DEV_MGMT, MOVE, 4);
    CHECK(tick_queue() && T.k.n == 1 && P.k.n == 1);
    SENT(0, ENTER);
    PSENT(0, MOVE);
    CHECK(T.p.kbd.submitted == 1 && T.p.ptr.submitted == 1);
}

static void test_interleaved_fragments(void)
{
    static const uint8_t long_key[8] = { 0, 0, 0x04, 0x05, 0, 0, 0, 0 };
    uint8_t km[64], tm[64];
    uint32_t kt, tt;

    ptr_setup(true);
    kt = build_msg(km, sizeof km, long_key, 8);
    tt = build_msg(tm, sizeof tm, MOVE, 4);
    build_packet(queue_slot(), WSH_DEV_KEYBOARD, km, 0, (uint16_t)(kt - 6), 6);
    build_packet(queue_slot(), WSH_DEV_TRACKPAD, tm, 0, (uint16_t)(tt - 6), 6);
    build_packet(queue_slot(), WSH_DEV_KEYBOARD, km, 6, 0, (uint16_t)(kt - 6));
    build_packet(queue_slot(), WSH_DEV_TRACKPAD, tm, 6, 0, (uint16_t)(tt - 6));
    CHECK(tick_queue() && T.k.n == 1 && P.k.n == 1);
    SENT(0, long_key);
    PSENT(0, MOVE);
    CHECK(T.p.ptr.bad_msg == 0 && T.p.fails == 0);
}

/* no pointer attached, or detached: trackpad packets are ignored whatever they hold */
static void test_no_pointer(void)
{
    for (int detach = 0; detach < 2; detach++) {
        ptr_setup(detach != 0);
        if (detach)
            wshdrv_poll_pointer(&T.p, NULL, NULL, NULL, NULL);
        CHECK(tick_packet(ENTER, false) && T.k.n == 1);
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        build_packet(queue_slot(), WSH_DEV_TRACKPAD, T.frame, 0, 600, 200);   /* would overflow any pump */
        CHECK(tick_queue() && T.k.n == 1 && P.k.calls == 0);
        check_keyboard_unharmed(1);
    }
    /* a NULL piece does not attach half a pointer */
    ptr_setup(false);
    wshdrv_poll_pointer(&T.p, &P.in, &P.s, NULL, &P.k);
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    CHECK(tick_queue() && P.k.calls == 0 && T.p.ptr.dropped == 0);    /* ignored, not framed and dropped */
}

/* reports longer than the descriptor, and multitouch-like messages: the pointer's loss only */
static void test_pointer_long_reports(void)
{
    static const uint8_t wide[12] = { 2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    static uint8_t huge[700];

    ptr_setup(true);
    CHECK(tick_packet(ENTER, false));
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    CHECK(tick_queue() && P.k.n == 1);
    queue_reset();
    queue_report(WSH_DEV_TRACKPAD, wide, sizeof wide);
    CHECK(tick_queue() && T.p.ptr.dropped == 1);
    CHECK(P.k.n == 2); PSENT(1, STILL);                               /* the button is released */
    CHECK(T.k.n == 1);
    check_keyboard_unharmed(1);

    /* a message larger than the pump: first fragment refused, the rest out of order; many of them */
    ptr_setup(true);
    CHECK(tick_packet(ENTER, false));
    for (int round = 0; round < 8; round++) {
        queue_reset();
        for (int i = 0; i < 4; i++) {
            build_packet(queue_slot(), WSH_DEV_TRACKPAD, huge, 0, 500, 200);
            build_packet(queue_slot(), WSH_DEV_TRACKPAD, huge, 200, 300, 200);
        }
        CHECK(tick_queue());
    }
    CHECK(T.p.ptr.bad_msg == 64);
    CHECK(T.k.n == 1 && P.k.calls == 0);
    check_keyboard_unharmed(1);
}

static void test_pointer_submit_fails(void)
{
    ptr_setup(true);
    CHECK(tick_packet(ENTER, false));
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    CHECK(tick_queue() && P.k.n == 1);
    P.k.fail_next = 1000;                                             /* and it stays broken */
    for (int i = 0; i < 40; i++) {
        queue_reset();
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        queue_report(WSH_DEV_KEYBOARD, (i & 1) ? ENTER : KEY_A, 8);
        CHECK(tick_queue() && T.k.n == 2u + (uint32_t)i);             /* the keyboard report of this tick is in */
    }
    CHECK(T.p.ptr.submit_failed > 40 && T.p.ptr.discarded == 39);
    CHECK(T.p.kbd.submit_failed == 0 && T.p.kbd.discarded == 0 && T.p.fails == 0);
    /* the host takes it again: the release first, then reports */
    P.k.fail_next = 0;
    queue_reset();
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    CHECK(tick_queue() && P.k.n == 3);
    PSENT(1, STILL);
    PSENT(2, MOVE);
}

static void test_releases_per_sink(void)
{
    uint8_t m[64];

    /* a bus error and a corrupted packet: the device is unknown, both release */
    for (int crc = 0; crc < 2; crc++) {
        ptr_setup(true);
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        queue_report(WSH_DEV_KEYBOARD, ENTER, 8);
        CHECK(tick_queue() && T.k.n == 1 && P.k.n == 1);
        queue_reset();
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        if (crc)
            fk.q[0][40] ^= 0xff;
        else
            fk.xfer_fail = true;
        CHECK(tick_queue());
        CHECK(T.k.n == 2 && P.k.n == 2 && T.p.fails == 1);
        SENT(1, NONE);
        PSENT(1, STILL);
        fk.xfer_fail = false;
    }

    /* a bad keyboard message releases the keyboard only, a bad pointer message the pointer only */
    for (int ptr_bad = 0; ptr_bad < 2; ptr_bad++) {
        uint32_t total;

        ptr_setup(true);
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        queue_report(WSH_DEV_KEYBOARD, ENTER, 8);
        CHECK(tick_queue());
        queue_reset();
        total = build_msg(m, sizeof m, MOVE, 4);
        m[9] ^= 1;                                                    /* message CRC, packet CRC good */
        build_packet(queue_slot(), ptr_bad ? WSH_DEV_TRACKPAD : WSH_DEV_KEYBOARD, m, 0, 0, (uint16_t)total);
        CHECK(tick_queue());
        CHECK(T.k.n == (ptr_bad ? 1u : 2u) && P.k.n == (ptr_bad ? 2u : 1u));
        CHECK(T.p.fails == (ptr_bad ? 0u : 1u) && T.p.ptr.bad_msg == (ptr_bad ? 1u : 0u));
    }

    /* a refused keyboard submit leaves the pointer alone; D0 exit releases both */
    ptr_setup(true);
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
    CHECK(tick_queue() && P.k.n == 1);
    queue_reset();
    T.k.fail_next = 1;
    queue_report(WSH_DEV_KEYBOARD, ENTER, 8);
    CHECK(tick_queue() && P.k.n == 1);
    queue_reset();
    queue_report(WSH_DEV_KEYBOARD, ENTER, 8);
    CHECK(tick_queue() && T.k.n == 1 && P.k.n == 1);
    wshdrv_poll_release(&T.p, f_submit, &T.k);
    CHECK(T.k.n == 2 && P.k.n == 2);
    SENT(1, NONE);
    PSENT(1, STILL);
}

static wsh_err f_submit_count(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    CHECK(len == 4 && id == 0 && buf[0] == 0x31);
    ((psink *)c)->calls++;
    return WSH_OK;
}

/* reports of a collection the child does not have: ignored, neither released nor submitted */
static void test_pointer_foreign_ids(void)
{
    static const uint8_t two[] = {
        0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x02, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,         /* mouse, id 2 */
        0x85, 0x07, 0x95, 0x01, 0xb1, 0x02, 0xc0,                                                   /* feature id 7 */
        0x06, 0x00, 0xff, 0x09, 0x01, 0xa1, 0x01, 0x85, 0x31, 0x75, 0x08, 0x95, 0x10, 0x81, 0x02, 0xc0,   /* vendor */
    };
    static const uint8_t plain[] = { 0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x75, 0x08, 0x95, 0x04, 0x81, 0x06, 0xc0 };
    static const uint8_t foreign_long[12] = { 0x31, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    static const uint8_t foreign_short[4] = { 0x31, 1, 2, 3 };
    static const uint8_t feature_id[4] = { 7, 1, 2, 3 };
    static const uint8_t right_long[12] = { 2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 };
    wsh_hid_summary s;
    uint32_t cut;

    /* only Input report IDs of the descriptor given */
    CHECK(wsh_hid_desc_check(two, sizeof two, &s) == WSH_OK);
    CHECK(s.n_input_ids == 2 && s.input_ids[0] == 2 && s.input_ids[1] == 0x31);
    cut = wshdrv_first_collection_len(two, sizeof two);
    CHECK(wsh_hid_desc_check(two, cut, &s) == WSH_OK && s.n_input_ids == 1 && s.input_ids[0] == 2);

    ptr_setup(true);
    P.s = s;
    CHECK(tick_packet(ENTER, false));
    queue_report(WSH_DEV_TRACKPAD, MOVE, 4);                         /* the button goes down and stays */
    CHECK(tick_queue() && P.k.n == 1);
    queue_reset();
    queue_report(WSH_DEV_TRACKPAD, foreign_long, sizeof foreign_long);
    queue_report(WSH_DEV_TRACKPAD, foreign_short, sizeof foreign_short);
    queue_report(WSH_DEV_TRACKPAD, feature_id, sizeof feature_id);
    CHECK(tick_queue() && P.k.calls == 1 && T.p.ptr.ignored == 3);    /* no release, no submit */
    CHECK(T.p.ptr.dropped == 0 && T.p.ptr.discarded == 0 && T.p.ptr.submit_failed == 0);
    CHECK(T.k.n == 1);
    check_keyboard_unharmed(1);
    /* the right ID, too long: dropped and released, as before */
    queue_reset();
    queue_report(WSH_DEV_TRACKPAD, right_long, sizeof right_long);
    CHECK(tick_queue() && T.p.ptr.dropped == 1 && P.k.n == 2);
    PSENT(1, STILL);

    /* without Report IDs the first byte is data: nothing is ignored */
    ptr_setup(false);
    CHECK(wsh_hid_desc_check(plain, sizeof plain, &P.s) == WSH_OK && P.s.n_input_ids == 0);
    wshdrv_poll_pointer(&T.p, &P.in, &P.s, f_submit_count, &P.k);
    queue_report(WSH_DEV_TRACKPAD, foreign_short, sizeof foreign_short);
    CHECK(tick_queue() && T.p.ptr.ignored == 0 && T.p.ptr.submitted == 1 && P.k.calls == 1);
}

static void test_flood(void)
{
    uint32_t keys = 0;

    ptr_setup(true);
    for (int tick = 0; tick < 50; tick++) {
        /* a full burst: a key report behind 7 pointer reports (more than 2 ticks' worth at 125 per second and 15.6 ms) */
        const uint8_t *key = (tick & 1) ? NONE : KEY_A;

        queue_reset();
        P.k.n = 0;
        T.k.n = 0;
        for (int i = 0; i < 7; i++)
            queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        queue_report(WSH_DEV_KEYBOARD, key, 8);
        CHECK(tick_queue());
        CHECK(T.k.n == 1 && P.k.n == 7 && fk.q_at == fk.q_n);         /* in the same tick, nothing left behind */
        SENT(0, key);
        keys++;
    }
    CHECK(T.p.kbd.submitted == keys && T.p.ptr.submitted == 350 && T.p.fails == 0);

    /* bad packets keep their own, smaller bound per tick */
    ptr_setup(true);
    for (int i = 0; i < 8; i++) {
        queue_report(WSH_DEV_TRACKPAD, MOVE, 4);
        fk.q[i][40] ^= 0xff;
    }
    CHECK(tick_queue() && fk.q_at == WSHDRV_BAD_BURST && T.p.fails == WSHDRV_BAD_BURST);
}

/* ---- discovery against a simulated device with faults ---- */
enum { F_NONE, F_PKT_CRC, F_MSG_CRC, F_LENGTH, F_HALF, F_SILENT };

typedef struct sim {
    uint64_t now;
    bool     high;
    struct { uint64_t at; uint8_t p[WSH_PKT_SIZE]; } q[64];
    uint32_t qn;
    uint32_t mult;               /* every device delay times this */
    uint32_t fault, faults_left; /* the next `faults_left` replies after each power-on are damaged */
    uint32_t left;
    uint32_t reply_us;           /* reply delay before `mult` */
    uint32_t boots, requests, mute_after;   /* requests of t1 `mute_after` and later get nothing (0: none) */
    bool     no_boot, bad_boot;  /* boot packet lost, or with a wrong checksum, at every power-on */
    uint32_t boot_us;            /* boot packet delay before `mult` */
} sim;

static sim M;

static void sim_push(const uint8_t p[WSH_PKT_SIZE], uint64_t at)
{
    uint32_t i;

    CHECK(M.qn < 64);
    for (i = M.qn++; i > 0 && M.q[i - 1].at > at; i--)
        M.q[i] = M.q[i - 1];
    M.q[i].at = at;
    memcpy(M.q[i].p, p, WSH_PKT_SIZE);
}

static wsh_err s_enable(void *c, bool lvl)
{
    (void)c;
    if (!lvl) {
        M.qn = 0;
    } else if (!M.high) {
        uint8_t p[WSH_PKT_SIZE];
        wsh_pkt_hdr h = { .flags = W->flag[WSH_FLAG_READ], .length = 4 };

        M.left = M.faults_left;
        M.boots++;
        CHECK(wsh_pkt_encode(W, &h, W->boot, p) == WSH_OK);
        if (M.bad_boot)
            p[W->crc_off] ^= 1;
        if (!M.no_boot)
            sim_push(p, M.now + (uint64_t)M.boot_us * M.mult);
    }
    M.high = lvl;
    return WSH_OK;
}
static wsh_err s_ready(void *c, bool *lvl) { (void)c; *lvl = !(M.qn && M.now >= M.q[0].at); return WSH_OK; }
static wsh_err s_cs(void *c, bool a) { (void)c; (void)a; return WSH_OK; }

static void sim_reply(const uint8_t *req)
{
    static const uint8_t kbd[] = { 0x05, 0x01, 0x09, 0x06, 0xa1, 0x01, 0x75, 0x08, 0x95, 0x08, 0x81, 0x02, 0xc0 };
    static const uint8_t ptr[] = { 0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x75, 0x08, 0x95, 0x04, 0x81, 0x06, 0xc0 };
    const uint8_t t0 = req[W->data_off], t1 = req[W->data_off + 1], t2 = req[W->data_off + 2];
    uint8_t pl[64] = { 0 }, m[128], p[WSH_PKT_SIZE];
    uint32_t n, total, fault = F_NONE, chunk = 20;
    uint64_t at;
    wsh_msg_hdr mh = { .type0 = t0, .type1 = t1, .type2 = t2, .id = 1 };

    M.requests++;
    if (M.mute_after && t1 >= M.mute_after)
        return;
    if (t1 == 0x01) {
        n = 24; pl[4] = 3;
    } else if (t1 == 0x02) {
        n = 8; pl[0] = 1;
    } else {
        CHECK(t1 == 0x10 && (t2 == 1 || t2 == 2));
        n = t2 == 1 ? sizeof kbd : sizeof ptr;
        memcpy(pl, t2 == 1 ? kbd : ptr, n);
    }
    if (M.left) {
        M.left--;
        fault = M.fault;
    }
    mh.length = (uint16_t)n;
    CHECK(wsh_msg_build(W, &mh, pl, m, sizeof m, &total) == WSH_OK);
    if (fault == F_SILENT)
        return;
    if (fault == F_MSG_CRC)
        m[total - 1] ^= 1;
    at = M.now + (uint64_t)M.reply_us * M.mult;
    for (uint32_t off = 0; off < total; off += chunk) {
        uint32_t len = total - off < chunk ? total - off : chunk;
        wsh_pkt_hdr h = { .flags = W->flag[WSH_FLAG_WRITE], .device = W->dev[WSH_DEV_INFO], .offset = (uint16_t)off,
                          .remaining = (uint16_t)(total - off - len), .length = (uint16_t)len };

        CHECK(wsh_pkt_encode(W, &h, m + off, p) == WSH_OK);
        if (fault == F_PKT_CRC && off == 0)
            p[W->crc_off] ^= 1;
        if (fault == F_LENGTH && off == 0) {
            uint16_t crc;
            p[W->length_off + 1] = 1;                       /* longer than the data area, checksum right */
            crc = wsh_crc16_calc(&W->crc, p, W->crc_off);
            p[W->crc_off] = (uint8_t)crc; p[W->crc_off + 1] = (uint8_t)(crc >> 8);
        }
        sim_push(p, at);
        if (fault == F_HALF)
            break;
    }
}

static wsh_err s_xfer(void *c, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t to)
{
    (void)c; (void)to;
    M.now += len;
    if (tx) {
        sim_reply(tx);
    } else if (rx && len == WSH_PKT_SIZE) {
        if (M.qn && M.now >= M.q[0].at) {
            memcpy(rx, M.q[0].p, len);
            memmove(&M.q[0], &M.q[1], --M.qn * sizeof M.q[0]);
        } else {
            memset(rx, 0, len);
        }
    } else if (rx) {
        memcpy(rx, W->status_ok, len);
    }
    return WSH_OK;
}
static uint64_t s_now(void *c) { (void)c; return M.now; }
static void s_stall(void *c, uint32_t us) { (void)c; M.now += us; }
static const wshdrv_ops SIM = { NULL, s_enable, s_ready, s_cs, s_xfer, s_now, s_stall };

static void sim_reset(uint32_t fault, uint32_t faults, uint32_t mult)
{
    memset(&M, 0, sizeof M);
    M.fault = fault;
    M.faults_left = faults;
    M.mult = mult;
    M.reply_us = 1000;
    M.boot_us = 20000;
}

/* one power-on and discovery, as D0 entry does it; *took is the discovery's virtual time */
static wsh_err sim_bring_up(const wsh_disc_result **res, const char **step, uint64_t *took)
{
    static wsh_disc d;
    wshdrv_link l;
    wsh_err e;
    uint64_t t0;

    CHECK(wshdrv_link_init(&l, &SIM, W, true) == WSH_OK);
    CHECK(wshdrv_reset_pulse(&l) == WSH_OK);
    t0 = M.now;
    e = wshdrv_discover(&l, &d, &wsh_disc_script_m1, res, step);
    *took = M.now - t0;
    return e;
}

#define GOOD_RESULT(r) do { CHECK(wshdrv_find_keyboard(r) == 1 && wshdrv_find_pointer(r) == 2); \
    CHECK((r)->iface[1].desc_len == 13 && (r)->iface[2].desc_len == 13 && (r)->n_lost == 0); } while (0)

static void test_disc_bad_crc_and_slow(void)
{
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    for (uint32_t mult = 1; mult <= 10; mult += 9)
        for (uint32_t bad = 0; bad <= 1; bad++) {       /* each alone, both, neither */
            sim_reset(F_PKT_CRC, bad, mult);
            CHECK(sim_bring_up(&res, &step, &took) == WSH_OK);
            GOOD_RESULT(res);
            CHECK(res->resent == bad && res->bad_crc == bad && M.boots == 2 /* the pulse has two rising edges */);
            CHECK(M.requests == 6 + bad && took < 700000u);
        }
}

/* every kind of damage, once and twice in a row; three times is a failed row */
static void test_disc_damaged_replies(void)
{
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    for (uint32_t fault = F_PKT_CRC; fault <= F_SILENT; fault++) {
        for (uint32_t n = 1; n <= WSH_DISC_RESENDS; n++) {
            sim_reset(fault, n, 10);
            CHECK(sim_bring_up(&res, &step, &took) == WSH_OK);
            GOOD_RESULT(res);
            CHECK(res->resent == n && M.requests == 6 + n);
        }
        sim_reset(fault, WSH_DISC_RESENDS + 1u, 1);
        CHECK(sim_bring_up(&res, &step, &took) != WSH_OK && strcmp(step, "device-info") == 0);
        CHECK(M.requests == WSH_DISC_RESENDS + 1u && took < 1600000u);
    }
}

/* a device slower than a copy's wait: replies to earlier copies arrive late, then again */
static void test_disc_late_and_duplicate(void)
{
    static const uint32_t delays[] = { 240000u, 260000u, 400000u, 600000u, 900000u };
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    for (uint32_t i = 0; i < sizeof delays / sizeof delays[0]; i++) {
        sim_reset(F_NONE, 0, 1);
        M.reply_us = delays[i];
        CHECK(sim_bring_up(&res, &step, &took) == WSH_OK);
        CHECK(wshdrv_find_keyboard(res) == 1 && res->iface[1].desc_len == 13);
        CHECK(took < 8000000u);
        if (delays[i] <= 600000u)
            GOOD_RESULT(res);
    }
}

static void test_disc_dead_time_bound(void)
{
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    sim_reset(F_NONE, 0, 1);                                    /* nothing at all: one row, nothing sent */
    M.no_boot = true;
    M.mute_after = 1;
    CHECK(sim_bring_up(&res, &step, &took) == WSH_E_TIMEOUT && strcmp(step, "device-info") == 0);
    CHECK(M.requests == 3 && took > 2400000u && took < 2600000u);
    sim_reset(F_NONE, 0, 1);                                    /* mute after the boot packet */
    M.mute_after = 1;
    CHECK(sim_bring_up(&res, &step, &took) == WSH_E_TIMEOUT && M.requests == 3 && took < 1600000u);
    sim_reset(F_NONE, 0, 1);                                    /* mute after the device count */
    M.mute_after = 2;
    CHECK(sim_bring_up(&res, &step, &took) == WSH_E_TIMEOUT && strcmp(step, "report-desc") == 0);
    CHECK(M.requests == 1 + 3 * 3 + 3 && took < 4000000u);
}

static void test_disc_boot_faults(void)
{
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    for (uint32_t mult = 1; mult <= 10; mult += 9)
        for (int lost = 0; lost <= 1; lost++)                   /* damaged, or never sent */
            for (uint32_t bad = 0; bad <= 2; bad++) {           /* and damaged replies on top */
                sim_reset(F_PKT_CRC, bad, mult);
                M.bad_boot = !lost;
                M.no_boot = lost;
                CHECK(sim_bring_up(&res, &step, &took) == WSH_OK);
                GOOD_RESULT(res);
                CHECK(res->no_boot == 1 && res->resent == bad && M.requests == 6 + bad);
                /* a damaged packet is acted on at once; a missing one costs its wait */
                CHECK(lost ? took >= 1000000u : took < 800000u);
                CHECK(took < 1800000u);
            }
    sim_reset(F_NONE, 0, 1);                                    /* a good boot packet is not reported */
    CHECK(sim_bring_up(&res, &step, &took) == WSH_OK && res->no_boot == 0);
}

/* the boot packet arrives after the first request went out: it is dropped, wherever it lands */
static void test_disc_late_boot(void)
{
    static const uint32_t at[] = { 1060000u, 1100000u, 1300000u };   /* just after the boot row gave up, and later */
    const wsh_disc_result *res;
    const char *step;
    uint64_t took;

    for (uint32_t i = 0; i < sizeof at / sizeof at[0]; i++)
        for (uint32_t slow = 0; slow <= 1; slow++) {
            sim_reset(F_NONE, 0, 1);
            M.boot_us = at[i];
            M.reply_us = slow ? 200000u : 1000u;                /* before the reply, between fragments, or after */
            CHECK(sim_bring_up(&res, &step, &took) == WSH_OK);
            GOOD_RESULT(res);
            CHECK(res->no_boot == 1 && res->resent == 0 && M.requests == 6);
        }
}

int main(void)
{
    test_disc_boot_faults();
    test_disc_late_boot();
    test_disc_bad_crc_and_slow();
    test_disc_damaged_replies();
    test_disc_late_and_duplicate();
    test_disc_dead_time_bound();
    test_find_pointer();
    test_routing();
    test_interleaved_fragments();
    test_no_pointer();
    test_pointer_long_reports();
    test_pointer_submit_fails();
    test_releases_per_sink();
    test_pointer_foreign_ids();
    test_flood();
    test_lost_key_up();
    test_lost_key_down();
    test_failed_submit();
    test_long_failure();
    test_release_first_after_failure();
    test_no_wrap();
    test_idle_after_errors();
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
