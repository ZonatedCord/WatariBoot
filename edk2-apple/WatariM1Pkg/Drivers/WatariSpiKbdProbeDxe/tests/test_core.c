/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: the core of WatariSpiKbdProbeDxe. The fake device below is written from the public wire facts of the design (256-byte
 * packet: flags, device, offset, remaining, length, 246 data bytes, CRC-16/ARC little-endian at 254; 8-byte message header + payload +
 * message CRC; boot word A0 80 00 00; request/reply type bytes) and has its OWN encoder; it shares no code with drivers/spi-hid.
 * The report descriptors are the examples of the USB-IF HID 1.11 specification (Appendix E). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariSpiKbdProbeCore.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---- independent encoder ---- */
static uint16_t crc_arc(const uint8_t *p, unsigned n)
{
    uint16_t c = 0;

    for (unsigned i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (uint16_t)((c >> 1) ^ 0xA001) : (uint16_t)(c >> 1);
    }
    return c;
}

static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void mk_packet(uint8_t out[256], uint8_t flags, uint8_t dev, const uint8_t *data, unsigned len)
{
    memset(out, 0, 256);
    out[0] = flags;
    out[1] = dev;
    put16(out + 6, len);
    memcpy(out + 8, data, len);
    put16(out + 254, crc_arc(out, 254));
}

static unsigned mk_msg(uint8_t *m, uint8_t t0, uint8_t t1, uint8_t t2, const uint8_t *pl, unsigned n)
{
    m[0] = t0; m[1] = t1; m[2] = t2; m[3] = 0;
    put16(m + 4, 0);
    put16(m + 6, n);
    memcpy(m + 8, pl, n);
    put16(m + 8 + n, crc_arc(m, 8 + n));
    return 10 + n;
}

static const uint8_t KBD_DESC[] = {
    0x05,0x01,0x09,0x06,0xA1,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0x95,0x01,0x75,0x08,
    0x81,0x01,0x95,0x05,0x75,0x01,0x05,0x08,0x19,0x01,0x29,0x05,0x91,0x02,0x95,0x01,0x75,0x03,0x91,0x01,0x95,0x06,0x75,0x08,0x15,0x00,
    0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,0x81,0x00,0xC0 };
/* the same keyboard with Report ID 1: a 9-byte report, the layout comes from the descriptor */
static const uint8_t KBD_DESC_ID[] = {
    0x05,0x01,0x09,0x06,0xA1,0x01,0x85,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0x95,0x01,0x75,0x08,
    0x81,0x01,0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,0x81,0x00,0xC0 };
/* Report ID 1 plus an 8-bit vendor field after the keys (Apple-style extra bits such as Fn): 10 bytes */
static const uint8_t KBD_DESC_ID_FN[] = {
    0x05,0x01,0x09,0x06,0xA1,0x01,0x85,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0x95,0x01,0x75,0x08,
    0x81,0x01,0x95,0x06,0x75,0x08,0x15,0x00,0x25,0x65,0x05,0x07,0x19,0x00,0x29,0x65,0x81,0x00,0x06,0x00,0xFF,0x09,0x03,0x75,0x01,0x95,0x08,0x81,0x02,0xC0 };
/* a keyboard collection that has modifiers but no key array: no layout */
static const uint8_t KBD_DESC_NOARR[] = {
    0x05,0x01,0x09,0x06,0xA1,0x01,0x05,0x07,0x19,0xE0,0x29,0xE7,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,0xC0 };
static const uint8_t PTR_DESC[] = {
    0x05,0x01,0x09,0x02,0xA1,0x01,0x09,0x01,0xA1,0x00,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,0x95,0x03,0x75,0x01,0x81,0x02,
    0x95,0x01,0x75,0x05,0x81,0x03,0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7F,0x75,0x08,0x95,0x02,0x81,0x06,0xC0,0xC0 };

/* ---- fake device + fake bus ---- */
#define QMAX 64
enum { MUTE_DEVINFO = 1, MUTE_IFACE_INFO = 2, MUTE_KBD_DESC = 4, MUTE_PTR_DESC = 8 };
typedef struct fake {
    uint64_t now;
    bool enable_level, was_low;
    unsigned enable_events;
    uint8_t q[QMAX][256];
    unsigned qn;
    bool cs;
    unsigned cs_off_calls, cs_on_calls;
    uint8_t last_tx[256];
    bool tx_seen;
    uint8_t status[4];
    /* options */
    bool no_ready, all_ones, bad_crc_boot, stuck_clock, always_ready_junk;
    const uint8_t *kdesc; unsigned kdesc_len;
    unsigned xfers;
    unsigned mute, blank_burst, pkts_sent;
    bool stray_before_boot;
    unsigned fail_xfer_at;               /* the Nth transfer fails in the controller */
    bool ready_error;
    /* chip-select timing, checked with the fake's own clock [verified: Asahi t8103-j293.dts spi3: setup 65 us, hold 65 us, inactive 250 us;
     * the 200 us write-to-status delay is the wire profile's] */
    uint64_t cs_on_at, last_off_at, last_xfer_end, last_write_end;
    bool had_off, xfer_in_cs;
    unsigned kid, kextra, noise;          /* key reports: Report ID (0 none), trailing bytes, other-ID report before each */
    unsigned fast_pct;                    /* the host clock runs this many percent fast against the device's */
    uint64_t enable_at; bool enable_seen; unsigned viol_enable;
    unsigned viol_setup, viol_hold, viol_inactive, viol_status_delay, viol_no_cs;
    /* the waits the host asks for (stall_us arguments), each against its literal minimum + 10 % margin: setup 65 -> 72, hold 65 -> 72,
     * write-to-status 200 -> 220, enable levels 5000/5000/50000 -> 5500/5500/55000 */
    uint32_t last_stall, en_wait[4];
    int en_pending;                       /* index of the enable event whose wait is not seen yet, -1 none */
    bool setup_pending;
    unsigned n_setup, bad_setup, n_hold, bad_hold, n_status, bad_status;
} fake;

static void q_push(fake *f, const uint8_t *p) { if (f->qn < QMAX) memcpy(f->q[f->qn++], p, 256); }

static void boot(fake *f)
{
    static const uint8_t w[4] = { 0xA0, 0x80, 0x00, 0x00 };
    uint8_t p[256];

    mk_packet(p, 0x20, 0x00, w, 4);
    if (f->bad_crc_boot)
        p[10] ^= 0x01;                   /* data bit flipped after the CRC was set */
    if (f->stray_before_boot) {          /* all zeros, all ones, a bad CRC, another packet: all before the boot packet */
        uint8_t s[256];
        static const uint8_t other[5] = { 0xA0, 0x80, 0, 0, 1 };

        memset(s, 0, 256);
        q_push(f, s);
        memset(s, 0xff, 256);
        q_push(f, s);
        memcpy(s, p, 256);
        s[9] ^= 0x10;
        q_push(f, s);
        mk_packet(s, 0x20, 0x00, other, 5);
        for (int i = 0; i < 30; i++)
            q_push(f, s);
    }
    q_push(f, p);
}

static wsh_err fb_enable(void *c, bool level)
{
    fake *f = c;

    if (f->enable_events < 4)
        f->en_pending = (int)f->enable_events;
    f->enable_events++;
    if (f->enable_seen && !f->stuck_clock && f->now - f->enable_at < 5000)   /* every enable level before the last holds at least 5 ms */
        f->viol_enable++;
    f->enable_seen = true;
    f->enable_at = f->now;
    if (!level)
        f->was_low = true;
    if (level && f->was_low) {            /* rising edge after a low pulse: the device restarts and sends its boot packet */
        f->was_low = false;
        f->qn = 0;
        boot(f);
    }
    f->enable_level = level;
    return WSH_OK;
}

static wsh_err fb_ready(void *c, bool *a)
{
    fake *f = c;

    if (f->ready_error)
        return WSH_E_TIMEOUT;
    *a = f->all_ones || f->always_ready_junk || f->blank_burst || (!f->no_ready && f->qn > 0);
    return WSH_OK;
}

static wsh_err fb_cs(void *c, bool on)
{
    fake *f = c;

    if (on) {
        if (!f->stuck_clock && f->had_off && f->now - f->last_off_at < 250)
            f->viol_inactive++;
        f->cs_on_at = f->now;
        f->setup_pending = true;
        f->xfer_in_cs = false;
        f->cs_on_calls++;
    } else {
        if (!f->stuck_clock && f->cs && f->xfer_in_cs && f->now - f->last_xfer_end < 65)
            f->viol_hold++;
        if (f->cs && f->xfer_in_cs) {
            f->n_hold++;
            f->bad_hold += f->last_stall != 72;
        }
        f->last_off_at = f->now;
        f->had_off = true;
        f->cs_off_calls++;
    }
    f->cs = on;
    return WSH_OK;
}

/* host -> device: a request message of device 0xD0 gets its reply queued */
static void device_rx(fake *f, const uint8_t *pkt)
{
    uint8_t reply[256], m[600], pl[520];
    unsigned n = 0;
    const uint8_t *msg = pkt + 8;
    uint8_t t0 = msg[0], t1 = msg[1], t2 = msg[2];

    if (pkt[1] != 0xD0 || t0 != 0x20)
        return;
    memset(pl, 0, sizeof pl);
    if ((t1 == 0x01 && (f->mute & MUTE_DEVINFO)) || (t1 == 0x02 && (f->mute & MUTE_IFACE_INFO)) ||
        (t1 == 0x10 && (f->mute & (t2 == 1 ? MUTE_KBD_DESC : MUTE_PTR_DESC))))
        return;
    if (t1 == 0x01) {                    /* device info: LE16 device count at payload offset 4 */
        pl[4] = 3;
        n = 24;
    } else if (t1 == 0x02) {             /* interface info */
        n = 8;
    } else if (t1 == 0x10) {             /* report descriptor of interface t2 */
        if (t2 == 1) { memcpy(pl, f->kdesc, f->kdesc_len); n = f->kdesc_len; }
        else { memcpy(pl, PTR_DESC, sizeof PTR_DESC); n = sizeof PTR_DESC; }
    } else {
        return;
    }
    unsigned total = mk_msg(m, t0, t1, t2, pl, n);
    for (unsigned off = 0; off < total; off += 246) {         /* fragments: offset = position, remaining = bytes after */
        unsigned len = total - off > 246 ? 246 : total - off;

        mk_packet(reply, 0x40, 0xD0, m + off, len);
        put16(reply + 2, off);
        put16(reply + 4, total - off - len);
        put16(reply + 254, crc_arc(reply, 254));
        q_push(f, reply);
    }
}

static wsh_err fb_xfer(void *c, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t to)
{
    fake *f = c;

    (void)to;
    f->xfers++;
    if (f->fail_xfer_at && f->xfers >= f->fail_xfer_at)
        return WSH_E_TIMEOUT;
    if (tx && len == 256)
        f->pkts_sent++;
    if (!f->cs) {
        f->viol_no_cs++;
        return WSH_E_PROTO;
    }
    if (!f->stuck_clock && f->now - f->cs_on_at < 65) {                       /* clocked before the setup time: the transfer fails */
        f->viol_setup++;
        return WSH_E_TIMEOUT;
    }
    if (!f->stuck_clock && rx && !tx && len == 4 && f->now - f->last_write_end < 200) {   /* status read earlier than the 200 us delay */
        f->viol_status_delay++;
        return WSH_E_TIMEOUT;
    }
    if (rx && !tx && len == 4) {
        f->n_status++;
        f->bad_status += f->last_stall != 220;
    }
    f->xfer_in_cs = true;
    f->last_xfer_end = f->now;
    if (tx && len == 256)
        f->last_write_end = f->now;
    if (tx && len == 256) {
        memcpy(f->last_tx, tx, 256);
        f->tx_seen = true;
        device_rx(f, tx);
    }
    if (rx && len == 4) {                /* status word after a write */
        static const uint8_t ok[4] = { 0xAC, 0x27, 0x68, 0xD5 };
        memcpy(rx, ok, 4);
    } else if (rx && len == 256) {
        if (f->all_ones)
            memset(rx, 0xFF, 256);
        else if (f->blank_burst) {
            f->blank_burst--;
            memset(rx, 0, 256);
        } else if (f->qn) {
            memcpy(rx, f->q[0], 256);
            memmove(f->q[0], f->q[1], (QMAX - 1) * 256);
            f->qn--;
        } else
            memset(rx, 0, 256);
    }
    return WSH_OK;
}

static uint64_t fb_now(void *c) { fake *f = c; return f->now * (100 + f->fast_pct) / 100; }
static void fb_stall(void *c, uint32_t us)
{
    fake *f = c;

    f->last_stall = us;
    if (f->en_pending >= 0) {
        f->en_wait[f->en_pending] = us;
        f->en_pending = -1;
    }
    if (f->setup_pending) {
        f->setup_pending = false;
        f->n_setup++;
        f->bad_setup += us != 72;
    }
    if (!f->stuck_clock)         f->now += (uint64_t)us * 100 / (100 + f->fast_pct);
}

static spk_bus fake_bus(fake *f)
{
    spk_bus b = { f, fb_enable, fb_ready, fb_cs, fb_xfer, fb_now, fb_stall };
    return b;
}

static void fake_init(fake *f)
{
    memset(f, 0, sizeof *f);
    f->en_pending = -1;
    f->kdesc = KBD_DESC;
    f->kdesc_len = sizeof KBD_DESC;
}

static void key_report(fake *f, uint8_t mod, uint8_t k0)
{
    uint8_t rep[16] = { 0 }, m[64], p[256];
    unsigned n, o = 0;

    if (f->noise) {                                    /* a report of another ID: must be shown raw and never decoded */
        uint8_t other[3] = { 2, 0x00, 0x04 };

        n = mk_msg(m, 0x10, 0, 0, other, 3);
        mk_packet(p, 0x20, 0x01, m, n);
        q_push(f, p);
    }
    if (f->kid)
        rep[o++] = (uint8_t)f->kid;
    rep[o] = mod;
    rep[o + 2] = k0;
    o += 8 + f->kextra;
    n = mk_msg(m, 0x10, 0, 0, rep, o);
    mk_packet(p, 0x20, 0x01, m, n);
    q_push(f, p);
}

/* ---- capture ---- */
typedef struct { char l[200][SPK_LINE_SIZE]; unsigned n; } cap;
static void (*on_line)(const char *line);
static void sink(void *c, const char *line) { cap *k = c; if (on_line) on_line(line); if (k->n < 200) { strncpy(k->l[k->n], line, SPK_LINE_SIZE - 1); k->l[k->n][SPK_LINE_SIZE - 1] = 0; k->n++; } }
static bool has(const cap *k, const char *sub) { for (unsigned i = 0; i < k->n; i++) if (strstr(k->l[i], sub)) return true; return false; }
static int idx(const cap *k, const char *sub) { for (unsigned i = 0; i < k->n; i++) if (strstr(k->l[i], sub)) return (int)i; return -1; }
static void dump(const cap *k) { for (unsigned i = 0; i < k->n; i++) printf("      %s\n", k->l[i]); }

static spk_run RUN;     /* big: static */

/* ---- register-file windows for the probe tests ---- */
typedef struct { uint32_t reg[0x4000 / 4]; unsigned reads, writes, rx_reads; uint64_t now; } rf;
static uint32_t rf_rd(void *c, uint64_t off) { rf *r = c; r->reads++; if (off == 0x20) r->rx_reads++; return r->reg[off / 4]; }
static void rf_wr(void *c, uint64_t off, uint32_t v) { rf *r = c; r->writes++; r->reg[off / 4] = v; }
static uint64_t rf_now(void *c) { return ((rf *)c)->now; }
static void rf_stall(void *c, uint32_t us) { ((rf *)c)->now += us; }
static wsh_io rf_io(rf *r) { wsh_io io = { r, rf_rd, rf_wr, rf_now, rf_stall }; return io; }

static void hw_for(spk_hw *h, wsh_io *spi, wsh_io *en, wsh_io *rd)
{
    memset(h, 0, sizeof *h);
    h->spi.io = spi; h->spi.len = 0x4000; h->spi.name = "spi3"; h->spi.rw = true;          /* poll mode of the layer: spi3 and pinctrl_ap rw, nub ro */
    h->en.io = en;   h->en.len = 0x4000;  h->en.name = "pinctrl_ap"; h->en.rw = true;
    h->rd.io = rd;   h->rd.len = 0x4000;  h->rd.name = "pinctrl_nub"; h->rd.rw = false;
    h->enable_pin = 195; h->ready_pin = 13;
    for (unsigned i = 46; i <= 49; i++)                  /* the boot chain gave the SPI3 pins to the controller */
        ((rf *)en->ctx)->reg[i] = 0x20;
    h->ref_clk_hz = 120000000; h->bus_hz = 8000000;      /* test values, not hardware facts */
}

/* ---- tests ---- */
static void t_probe_pins_only(void)
{
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };
    wsh_err e;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    b.reg[195] = 0x1;                    /* enable pin register (4 bytes per pin): level 1 */
    c.reg[13] = 0x0;                     /* ready pin level 0 */
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    e = spk_probe(&RUN, &h, false);
    CHECK(e == WSH_OK);
    CHECK(has(&k, "probe pin enable 195 pinctrl_ap level=1"));
    CHECK(has(&k, "probe pin ready 13 pinctrl_nub level=0"));
    CHECK(has(&k, "probe pinreg enable 0x30c=0x00000001"));
    CHECK(has(&k, "probe words none"));
    CHECK(has(&k, "SPIKBD: probe pinfunc 46 0x0b8=0x00000020 ok"));
    CHECK(has(&k, "SPIKBD: probe pinfunc 49 0x0c4=0x00000020 ok"));
    CHECK(has(&k, "SPIKBD: probe pinfunc ok"));
    CHECK(has(&k, "probe done writes=0"));
    CHECK(RUN.probe_writes == 0 && RUN.probe_refused == 0);
    CHECK(a.reads == 0 && a.writes == 0 && b.writes == 0 && c.writes == 0);   /* spi3 never touched in a pins-only run */
    CHECK(!has(&k, "REFUSED"));
}

static void t_probe_words(void)
{
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };
    unsigned words = 0;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    a.reg[0x00c / 4] = 0x80;
    a.reg[0x10c / 4] = 0x1234;
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_probe(&RUN, &h, true) == WSH_OK);
    for (unsigned i = 0; i < k.n; i++)
        words += strstr(k.l[i], "SPIKBD: probe 0x") == k.l[i] && strchr(k.l[i], '=') != NULL;
    CHECK(words == SPK_PROBE_WORDS);
    CHECK(k.n <= SPK_LINES && has(&k, "probe pinfunc ok"));      /* the whole run fits on the screen block */
    CHECK(has(&k, "probe 0x00c=0x00000080"));
    CHECK(has(&k, "probe 0x10c=0x00001234"));
    CHECK(a.rx_reads == 0);                         /* the data port is never read (H-11) */
    CHECK(a.writes == 0 && b.writes == 0 && c.writes == 0);
    CHECK(RUN.probe_writes == 0 && RUN.probe_refused == 0);
    CHECK(has(&k, "probe done writes=0"));
}

static void t_probe_all_ones_and_absent(void)
{
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };

    memset(a.reg, 0xFF, sizeof a.reg); memset(b.reg, 0xFF, sizeof b.reg); memset(c.reg, 0xFF, sizeof c.reg);
    a.reads = a.writes = b.writes = c.writes = a.rx_reads = 0;
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_probe(&RUN, &h, true) == WSH_E_TIMEOUT);          /* an all-ones pin register is a failure, reported */
    CHECK(has(&k, "probe pin enable 195 pinctrl_ap FAIL timeout"));
    CHECK(has(&k, "probe 0x000=0xffffffff"));                    /* the words are printed as measured */
    CHECK(a.writes == 0 && b.writes == 0 && c.writes == 0 && RUN.probe_writes == 0);

    /* absent windows: no crash, a line each, nothing read */
    memset(&h, 0, sizeof h);
    h.enable_pin = 195; h.ready_pin = 13;
    spk_run_init(&RUN, sink, &k);
    k.n = 0;
    CHECK(spk_probe(&RUN, &h, true) == WSH_E_NOTREADY);
    CHECK(has(&k, "absent"));
}

static void t_guard_refuses(void)
{
    static rf a;
    wsh_io ia = rf_io(&a);
    spk_guard g;

    memset(&a, 0, sizeof a);
    spk_guard_init(&g, &ia, false);
    g.io.wr32(g.io.ctx, 0x10, 0xdeadbeef);
    g.io.wr32(g.io.ctx, 0x14, 1);
    CHECK(g.refused == 2 && g.writes == 0 && a.writes == 0 && a.reg[4] == 0);
    spk_guard_init(&g, &ia, true);
    g.io.wr32(g.io.ctx, 0x10, 0x55);
    CHECK(g.refused == 0 && g.writes == 1 && a.writes == 1 && a.reg[4] == 0x55);
    a.reg[5] = 7;
    CHECK(g.io.rd32(g.io.ctx, 0x14) == 7);
}

static void t_poll_without_g2_touches_nothing(void)
{
    static rf a, b, c;
    static spk_real real;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, false, 1000000) == WSH_E_NOTREADY);
    CHECK(has(&k, "poll refused: register rows unmeasured"));
    CHECK(a.reads + a.writes + b.reads + b.writes + c.reads + c.writes == 0);
    CHECK(a.now == 0 && b.now == 0);
}

/* The library tables are usable since G2; the interrupt rows are not. The probe firmware keeps its own guard. */
static void t_shipped_tables_and_firmware_guard(void)
{
    CHECK(wsh_regmap_v1.usable && wsh_pinmap_v1.usable && !wsh_pinmap_v1.irq_usable);
    /* a real-library open without the G2 switch is refused by the library itself */
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    static spk_real real;
    wsh_ctrl ctrl;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    hw_for(&h, &ia, &ib, &ic);
    CHECK(spk_real_open(&real, &h, false) == WSH_OK);
    CHECK(wsh_ctrl_init(&ctrl, &ia, &real.rm, 120000000, 8000000, WSH_MODE_POLL) == WSH_E_REGMAP);
    CHECK(wsh_pin_out(&ib, &real.pm_en, 195, false) == WSH_E_REGMAP);
    CHECK(a.writes == 0 && b.writes == 0);
}

static void t_poll_real_libs_no_ready(void)
{
    /* G2 over the real libraries on a plain register file: init and the reset pulse go through (memory), and the ready pin reads high
     * (deasserted, active low): discovery must time out at the boot step in bounded virtual time, with the exact panel string. */
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    static spk_real real;
    cap k = { .n = 0 };
    wsh_err e;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    c.reg[13] = 1;
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    e = spk_poll(&RUN, &real, &h, true, 1000000);
    if (e != WSH_E_TIMEOUT) dump(&k);
    CHECK(e == WSH_E_TIMEOUT);
    CHECK(has(&k, "SPIKBD: ctrl-init ok"));
    CHECK(has(&k, "SPIKBD: reset ok"));
    CHECK(has(&k, "SPIKBD: timeout boot"));
    CHECK(has(&k, "SPIKBD: pinfunc ok") && idx(&k, "pinfunc ok") < idx(&k, "ctrl-init ok"));
    CHECK(has(&k, "SPIKBD: xfers="));
    /* the register file answers no transfer: the fallback read fails in the controller and ends */
    CHECK(a.now < 3000000);                                   /* reset 60 ms + boot wait 1 s + one 200 ms transfer: bounded */
    CHECK(has(&k, "idle ok"));
    CHECK(b.reg[195] & 1);                                    /* the enable pin was left high (device running) */
}

static void run_session(fake *f, cap *k, uint32_t echo_us, wsh_err *e)
{
    spk_bus b = fake_bus(f);

    spk_run_init(&RUN, sink, k);
    *e = spk_session(&RUN, &b, echo_us);
}

static void t_full_discovery_and_typing(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;
    spk_bus b;

    fake_init(&f);
        b = fake_bus(&f);
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 0);
    CHECK(e == WSH_OK);
    CHECK(has(&k, "SPIKBD: reset ok"));
    CHECK(has(&k, "SPIKBD: disc boot ok"));
    CHECK(has(&k, "SPIKBD: disc device-info ok"));
    CHECK(has(&k, "SPIKBD: desc kbd 0x3f ok"));
    CHECK(has(&k, "SPIKBD: desc ptr 0x"));
    CHECK(RUN.kbd_layout);
    CHECK(!has(&k, "SPIKBD: tx boot") && has(&k, "SPIKBD: tx device-info"));
    CHECK(has(&k, "SPIKBD: rx boot"));
    CHECK(idx(&k, "reset ok") < idx(&k, "disc boot ok") && idx(&k, "disc boot ok") < idx(&k, "desc kbd"));
    CHECK(f.cs == false && RUN.idle);
    CHECK(f.viol_setup + f.viol_hold + f.viol_inactive + f.viol_status_delay + f.viol_no_cs + f.viol_enable == 0);
    CHECK(f.cs_on_calls >= 8);                         /* boot read + requests: many back-to-back transactions */
}

/* A device that, once discovery is over, plays a typing script; implemented as a bus wrapper that queues the script when the host
 * sends the last request (report-desc of interface 2). */
typedef struct { fake f; unsigned script; bool queued; bool stick_after_disc; const uint8_t (*keys)[2]; unsigned nkeys; } typing;
static typing TY;

static wsh_err ty_xfer(void *c, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t to)
{
    typing *t = c;
    wsh_err e = fb_xfer(&t->f, tx, rx, len, to);

    if (tx && len == 256 && tx[8] == 0x20 && tx[9] == 0x10 && tx[10] == 2 && !t->queued) {   /* the last request of discovery */
        t->queued = true;
        if (t->stick_after_disc)
            t->f.always_ready_junk = true;
        for (unsigned i = 0; i < t->nkeys; i++) {
            key_report(&t->f, t->keys[i][0], t->keys[i][1]);
            key_report(&t->f, 0, 0);
        }
    }
    return e;
}

/* wrapper contexts: the xfer wrapper needs the typing struct, the others the fake: use a bus whose ctx is the typing struct and
 * thunks that forward to .f */
static wsh_err T_enable(void *c, bool l) { return fb_enable(&((typing *)c)->f, l); }
static wsh_err T_ready(void *c, bool *a) { return fb_ready(&((typing *)c)->f, a); }
static wsh_err T_cs(void *c, bool o) { return fb_cs(&((typing *)c)->f, o); }
static uint64_t T_now(void *c) { return fb_now(&((typing *)c)->f); }
static void T_stall(void *c, uint32_t us) { fb_stall(&((typing *)c)->f, us); }

static void typing_setup(typing *t, const uint8_t (*keys)[2], unsigned n)
{
    memset(t, 0, sizeof *t);
    fake_init(&t->f);
    t->keys = keys;
    t->nkeys = n;
}

static spk_bus T_bus(typing *t)
{
    spk_bus b = { t, T_enable, T_ready, T_cs, ty_xfer, T_now, T_stall };

    return b;
}

static void t_typed_text(void)
{
    static const uint8_t keys[][2] = { { 0x02, 0x0b }, { 0, 0x0c }, { 0, 0x2c }, { 0, 0x1e }, { 0x02, 0x1e }, { 0, 0x29 }, { 0, 0x04 } };
    cap k = { .n = 0 };
    spk_bus b;
    wsh_err e;

    typing_setup(&TY, keys, 7);
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 5000000);
    if (e != WSH_OK) dump(&k);
    CHECK(e == WSH_OK);
    CHECK(RUN.kbd_layout);
    CHECK(!strcmp(RUN.typed, "Hi 1!"));                       /* H, i, space, 1, shift+1 = '!' ; Esc ends it, the later 'a' is not read */
    CHECK(has(&k, "SPIKBD: key 0x0b H"));
    CHECK(has(&k, "SPIKBD: key 0x29"));
    CHECK(!has(&k, "key 0x04"));
    CHECK(RUN.nkeys == 6);
    CHECK(TY.f.viol_setup + TY.f.viol_hold + TY.f.viol_inactive + TY.f.viol_status_delay + TY.f.viol_no_cs == 0);
    CHECK(has(&k, "SPIKBD: echo done reports="));
    CHECK(RUN.idle && TY.f.cs == false);
    CHECK(TY.f.viol_setup + TY.f.viol_hold + TY.f.viol_inactive + TY.f.viol_status_delay + TY.f.viol_no_cs == 0);
    CHECK(TY.f.cs_on_calls > 12);
    CHECK(TY.f.cs_off_calls >= 1);
    CHECK(RUN.rep[0] != 0);
}

/* The margin: a host clock 2 % fast (stalls and now_us both measured by it) must leave every minimum intact, enable pulses included. */
static void t_fast_clock_no_violation(void)
{
    static const uint8_t keys[][2] = { { 0, 0x04 }, { 0, 0x05 }, { 0, 0x29 } };
    cap k = { .n = 0 };
    spk_bus b;
    wsh_err e;

    CHECK(wsh_wait_min_us(5000) >= 5500 && wsh_wait_min_us(65) >= 72 && wsh_wait_min_us(0) == 0 && wsh_wait_min_us(3) == 4);
    CHECK(wsh_wait_min_us(0xFFFFFFFFu) == 0xFFFFFFFFu);
    typing_setup(&TY, keys, 3);
    TY.f.fast_pct = 2;
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 2000000);
    CHECK(e == WSH_OK && RUN.kbd_layout && RUN.nkeys == 3);
    CHECK(TY.f.cs_on_calls > 12);
    CHECK(TY.f.viol_setup + TY.f.viol_hold + TY.f.viol_inactive + TY.f.viol_status_delay + TY.f.viol_no_cs + TY.f.viol_enable == 0);
}

/* Report ID keyboards: the layout comes from the descriptor, the keys are decoded, other reports stay raw. */
static void run_id_keyboard(const uint8_t *desc, unsigned dlen, unsigned extra, bool noise, cap *k)
{
    static const uint8_t keys[][2] = { { 0x02, 0x04 }, { 0, 0x05 }, { 0, 0x2c }, { 0, 0x29 }, { 0, 0x06 } };
    spk_bus b;

    typing_setup(&TY, keys, 5);
    TY.f.kdesc = desc;
    TY.f.kdesc_len = dlen;
    TY.f.kid = 1;
    TY.f.kextra = extra;
    TY.f.noise = noise;
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, k);
    CHECK(spk_session(&RUN, &b, 5000000) == WSH_OK);
}

static void t_report_id_descriptor_decodes(void)
{
    cap k = { .n = 0 };

    run_id_keyboard(KBD_DESC_ID, sizeof KBD_DESC_ID, 0, false, &k);
    CHECK(RUN.kbd_layout && RUN.kl.report_id == 1 && RUN.kl.report_len == 9 && RUN.kl.key_off == 24);
    CHECK(has(&k, "SPIKBD: key echo: layout from the descriptor: report id 1, length 9"));
    CHECK(!has(&k, "raw bytes only"));
    CHECK(!strcmp(RUN.typed, "Ab "));                          /* shift+a, b, space; Esc ends, 'c' is not read */
    CHECK(RUN.nkeys == 4 && has(&k, "SPIKBD: key 0x04 A") && has(&k, "SPIKBD: key 0x29"));
    CHECK(has(&k, "SPIKBD: report 01 02 00 04"));              /* the raw bytes are still printed */
    CHECK(TY.f.viol_setup + TY.f.viol_hold + TY.f.viol_inactive + TY.f.viol_status_delay + TY.f.viol_no_cs + TY.f.viol_enable == 0);
}

static void t_report_id_vendor_bits_and_other_reports(void)
{
    cap k = { .n = 0 };

    run_id_keyboard(KBD_DESC_ID_FN, sizeof KBD_DESC_ID_FN, 1, true, &k);   /* 10-byte reports, an ID 2 report before each */
    CHECK(RUN.kbd_layout && RUN.kl.report_len == 10 && RUN.kl.key_count == 6);
    CHECK(!strcmp(RUN.typed, "Ab ") && RUN.nkeys == 4);
    CHECK(has(&k, "SPIKBD: report 02 00 04"));                 /* the other report is shown raw only: its 0x04 is not a key */
    CHECK(RUN.nreports > 10);

    /* a report of the right ID but a wrong length is ignored too (and stays raw) */
    run_id_keyboard(KBD_DESC_ID_FN, sizeof KBD_DESC_ID_FN, 0, false, &k);   /* the device sends 9-byte reports against a 10-byte layout */
    CHECK(RUN.kbd_layout && RUN.nkeys == 0 && RUN.typed[0] == 0 && RUN.nreports >= 1);
}

static void t_no_layout_is_raw_only(void)
{
    static const uint8_t keys[][2] = { { 0, 0x04 } };
    cap k = { .n = 0 };
    spk_bus b;

    typing_setup(&TY, keys, 1);
    TY.f.kdesc = KBD_DESC_NOARR;
    TY.f.kdesc_len = sizeof KBD_DESC_NOARR;
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_session(&RUN, &b, 200000) == WSH_OK);
    CHECK(!RUN.kbd_layout);
    CHECK(has(&k, "layout not confirmed, raw bytes only"));
    CHECK(RUN.nreports >= 1 && RUN.nkeys == 0 && RUN.typed[0] == 0 && !has(&k, "SPIKBD: key 0x"));
    CHECK(has(&k, "SPIKBD: report "));
}

/* The exact waits: each minimum of the wire profile plus its 10 % margin reaches the bus (mutants: no margin, wrong percent). */
static void t_waits_carry_the_margin(void)
{
    static const uint8_t keys[][2] = { { 0, 0x04 } };
    cap k = { .n = 0 };
    spk_bus b;

    typing_setup(&TY, keys, 1);
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_session(&RUN, &b, 200000) == WSH_OK);
    CHECK(TY.f.en_wait[0] == 5500 && TY.f.en_wait[1] == 5500 && TY.f.en_wait[2] == 55000);
    CHECK(TY.f.n_setup > 12 && TY.f.bad_setup == 0);
    CHECK(TY.f.n_hold > 12 && TY.f.bad_hold == 0);
    CHECK(TY.f.n_status >= 6 && TY.f.bad_status == 0);
}

/* Key codes 0x01..0x03 (rollover, POST fail, undefined error) are errors, not keys, wherever they sit in the array. */
static void t_error_codes_are_not_keys(void)
{
    static const uint8_t keys[][2] = { { 0, 0x01 }, { 0, 0x02 }, { 0, 0x03 }, { 0, 0x04 } };
    cap k = { .n = 0 };
    spk_bus b;

    typing_setup(&TY, keys, 4);
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_session(&RUN, &b, 200000) == WSH_OK);
    CHECK(RUN.nkeys == 1 && !strcmp(RUN.typed, "a"));
    CHECK(!has(&k, "SPIKBD: key 0x01") && !has(&k, "SPIKBD: key 0x02") && !has(&k, "SPIKBD: key 0x03"));
    CHECK(has(&k, "SPIKBD: key 0x04 a"));
}

static void t_split_report(void)
{
    wsh_hid_kbd_layout kl = { .report_id = 1, .mod_off = 8, .mod_count = 8, .key_off = 24, .key_size = 8, .key_count = 6, .report_len = 10 };
    const uint8_t r[10] = { 1, 0x22, 0, 4, 5, 0, 0, 0, 0, 0x80 };
    uint8_t m = 0, ks[6];

    CHECK(spk_split_report(&kl, r, 10, &m, ks) && m == 0x22 && ks[0] == 4 && ks[1] == 5 && ks[5] == 0);
    CHECK(!spk_split_report(&kl, r, 9, &m, ks));
    uint8_t o[10] = { 2, 0x22, 0, 4, 5, 0, 0, 0, 0, 0 };
    CHECK(!spk_split_report(&kl, o, 10, &m, ks));
    kl.key_count = 7;
    CHECK(!spk_split_report(&kl, r, 10, &m, ks));
    CHECK(!spk_split_report(NULL, r, 10, &m, ks) && !spk_split_report(&kl, NULL, 10, &m, ks));

    /* wrong report id, wrong length (shorter and longer), modifier byte at offset 8, key array at offset 24 */
    kl.key_count = 6;
    uint8_t w[10] = { 1, 0x05, 0, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0 };
    memset(ks, 0xEE, sizeof ks);
    CHECK(spk_split_report(&kl, w, 10, &m, ks) && m == 0x05 && ks[0] == 0x0a && ks[5] == 0x0f);
    w[0] = 0;
    CHECK(!spk_split_report(&kl, w, 10, &m, ks));
    w[0] = 3;
    CHECK(!spk_split_report(&kl, w, 10, &m, ks));
    w[0] = 1;
    CHECK(!spk_split_report(&kl, w, 11, &m, ks) && !spk_split_report(&kl, w, 9, &m, ks));
    kl.report_id = 0;                    /* no Report ID: the first byte is data, any value */
    kl.mod_off = 0;
    kl.key_off = 16;
    kl.report_len = 8;
    const uint8_t nb[8] = { 0x81, 0, 4, 5, 6, 7, 8, 9 };
    CHECK(spk_split_report(&kl, nb, 8, &m, ks) && m == 0x81 && ks[0] == 4 && ks[5] == 9);
    kl.key_count = 2;                    /* fewer keys than six: the rest reads as none */
    CHECK(spk_split_report(&kl, nb, 8, &m, ks) && ks[1] == 5 && ks[2] == 0 && ks[5] == 0);
    kl.mod_off = 64;                     /* modifier byte outside the report */
    CHECK(!spk_split_report(&kl, nb, 8, &m, ks));

    /* the error codes pass through the split untouched (the decoder discards them) */
    kl = (wsh_hid_kbd_layout){ .report_id = 1, .mod_off = 8, .mod_count = 8, .key_off = 24, .key_size = 8, .key_count = 6, .report_len = 10 };
    const uint8_t er[10] = { 1, 0, 0, 1, 2, 3, 4, 0, 0, 0 };
    uint8_t ks8[8] = { 0 }, prev[6] = { 0 }, out[6];
    CHECK(spk_split_report(&kl, er, 10, &m, ks8 + 2) && ks8[2] == 1 && ks8[3] == 2 && ks8[4] == 3 && ks8[5] == 4);
    CHECK(spk_new_keys(prev, ks8, 8, out) == 1 && out[0] == 4);
}

static void t_no_ready_times_out_in_bounded_time(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    fake_init(&f);
    f.no_ready = true;
    run_session(&f, &k, 1000000, &e);
    CHECK(e == WSH_E_TIMEOUT);
    CHECK(has(&k, "SPIKBD: timeout boot"));
    CHECK(f.now < 1100000 + 1000000 + 70000);         /* reset 60 ms + the 1 s command timeout + the 1 s fallback */
    CHECK(f.now >= 2000000);
    CHECK(RUN.idle && f.cs == false && f.pkts_sent == 0 && f.xfers > 50);   /* reads only, ready or not */
    CHECK(has(&k, "SPIKBD: fallback ready active=0") && has(&k, "FALLBACK end (discovery FAILED) reads="));
}

static void t_bad_crc(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    fake_init(&f);
    f.bad_crc_boot = true;
    run_session(&f, &k, 1000000, &e);
    CHECK(e == WSH_E_TIMEOUT);                        /* dropped, then nothing else came */
    CHECK(has(&k, "SPIKBD: timeout boot") && has(&k, "bad-crc=1"));
    CHECK(!has(&k, "SPIKBD: disc boot ok"));
    CHECK(RUN.idle);
}

static void t_all_ones_bus(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    fake_init(&f);
    f.all_ones = true;
    run_session(&f, &k, 1000000, &e);
    CHECK(e == WSH_E_TIMEOUT && has(&k, "SPIKBD: timeout boot"));
    CHECK(has(&k, "SPIKBD: ") && !has(&k, "desc kbd"));
    CHECK(f.now < 5000000 && RUN.idle);
}

static void t_echo_bounds(void)
{
    static fake f;
    static typing t;
    cap k = { .n = 0 };
    spk_bus b;
    wsh_err e;
    static const uint8_t none[1][2] = { { 0, 0 } };

    /* idle keyboard: the echo ends at its window, by the clock */
    typing_setup(&t, none, 0);
    b = T_bus(&t);
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 300000);
    CHECK(e == WSH_OK && has(&k, "echo done reports=0 keys=0"));
    CHECK(t.f.now < 1000000 + 300000 + 200000);

    /* a clock that never moves: the iteration cap ends the echo (no endless loop) */
    typing_setup(&t, none, 0);
    b = T_bus(&t);
    spk_run_init(&RUN, sink, &k);
    k.n = 0;
    {
        wsh_err e2 = spk_session(&RUN, &b, 1000);
        /* the stuck-clock option is applied after discovery is possible: here time moves, so just prove the call returns */
        CHECK(e2 == WSH_OK);
    }
    (void)f;
}

static void t_stuck_clock_session_terminates(void)
{
    static typing t;
    static const uint8_t none[1][2] = { { 0, 0 } };
    cap k = { .n = 0 };
    spk_bus b;
    wsh_err e;

    typing_setup(&t, none, 0);
    t.f.stuck_clock = true;               /* now_us never advances, stalls do nothing */
    b = T_bus(&t);
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 1000000);
    /* the boot packet is queued at the reset edge, so discovery completes without time; the echo cannot end by the clock and must end
     * by its pass cap */
    CHECK(e == WSH_OK);
    CHECK(has(&k, "echo done"));
}

static void t_quiesce_idempotent(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;
    unsigned idle_lines = 0, before;

    fake_init(&f);
    f.no_ready = true;
    run_session(&f, &k, 1000, &e);
    before = f.cs_off_calls;
    spk_quiesce(&RUN);
    spk_quiesce(&RUN);
    CHECK(f.cs_off_calls == before);                   /* second and third calls do nothing */
    for (unsigned i = 0; i < k.n; i++)
        idle_lines += strstr(k.l[i], "idle") != NULL;
    CHECK(idle_lines == 1);
    /* never ran: quiesce without a bus is safe */
    spk_run_init(&RUN, sink, &k);
    spk_quiesce(&RUN);
}

static void t_decoder(void)
{
    uint8_t prev[6] = { 0 }, out[6];
    const uint8_t r1[8] = { 0, 0, 4, 5, 0, 0, 0, 0 }, r2[8] = { 0, 0, 4, 5, 6, 0, 0, 0 }, rr[8] = { 0, 0, 1, 1, 1, 1, 1, 1 };

    CHECK(spk_usage_char(0x04, false) == 'a' && spk_usage_char(0x04, true) == 'A' && spk_usage_char(0x1d, false) == 'z');
    CHECK(spk_usage_char(0x1e, false) == '1' && spk_usage_char(0x27, false) == '0' && spk_usage_char(0x1e, true) == '!' && spk_usage_char(0x27, true) == ')');
    CHECK(spk_usage_char(0x2c, false) == ' ' && spk_usage_char(0x28, false) == '\n' && spk_usage_char(0x2a, false) == '\b' && spk_usage_char(0x2b, false) == '\t' &&
          spk_usage_char(0x36, true) == '<' && spk_usage_char(0x36, false) == ',' && spk_usage_char(0x37, true) == '>' && spk_usage_char(0x2d, false) == '-' && spk_usage_char(0x2d, true) == '_');
    CHECK(spk_usage_char(0x38, false) == '/' && spk_usage_char(0x38, true) == '?' && spk_usage_char(0x39, false) == 0 && spk_usage_char(0x03, false) == 0);
    CHECK(spk_new_keys(prev, r1, 8, out) == 2 && out[0] == 4 && out[1] == 5);
    CHECK(spk_new_keys(prev, r1, 8, out) == 0);                      /* held keys are not new */
    CHECK(spk_new_keys(prev, r2, 8, out) == 1 && out[0] == 6);
    CHECK(spk_new_keys(prev, rr, 8, out) == 0);                      /* rollover error ignored */
    for (uint8_t e = 1; e <= 3; e++) {                               /* rollover, POST fail, undefined error */
        const uint8_t er[8] = { 0, 0, e, 0, 0, 0, 0, 0 };
        uint8_t pv[6] = { 0 };

        CHECK(spk_new_keys(pv, er, 8, out) == 0);
    }
    {
        const uint8_t e4[8] = { 0, 0, 1, 2, 3, 4, 0, 0 };
        uint8_t pv[6] = { 0 };

        CHECK(spk_new_keys(pv, e4, 8, out) == 1 && out[0] == 4);
    }
    CHECK(spk_new_keys(prev, r1, 7, out) == 0);                      /* too short: nothing, state reset */
    CHECK(spk_new_keys(prev, NULL, 0, out) == 0);
}

static void t_shift_comma_is_not_backspace(void)
{
    static const uint8_t keys[][2] = { { 0, 0x04 }, { 0x02, 0x36 }, { 0, 0x05 }, { 0, 0x2a }, { 0, 0x29 } };   /* a, shift+comma, b, Backspace, Esc */
    cap k = { .n = 0 };
    spk_bus b;

    typing_setup(&TY, keys, 5);
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_session(&RUN, &b, 5000000) == WSH_OK);
    CHECK(!strcmp(RUN.typed, "a<"));                 /* '<' kept, 'b' erased by Backspace */
}

static void t_poll_refused_on_read_only_windows(void)
{
    static rf a, b, c;
    static spk_real real;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    hw_for(&h, &ia, &ib, &ic);
    h.en.rw = false;                                   /* the enable pin's window read-only (probe mode, or swapped roles) */
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, true, 1000000) == WSH_E_NOTREADY);
    CHECK(has(&k, "poll refused: spi3 or the enable-pin window is not read/write"));
    CHECK(a.reads + a.writes + b.reads + b.writes + c.reads + c.writes == 0);
    hw_for(&h, &ia, &ib, &ic);
    h.spi.rw = false;
    k.n = 0;
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, true, 1000000) == WSH_E_NOTREADY);
    CHECK(a.reads + a.writes + b.reads + b.writes + c.reads + c.writes == 0);
    hw_for(&h, &ia, &ib, &ic);
    h.rd.io = NULL;
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, true, 1000000) == WSH_E_NOTREADY);
    CHECK(a.reads + a.writes + b.reads + b.writes + c.reads + c.writes == 0);
}

static void t_write_guard_by_window_rw(void)
{
    static rf a, b, c;
    static spk_real real;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    uint32_t refused = 9;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    hw_for(&h, &ia, &ib, &ic);
    CHECK(spk_real_open(&real, &h, true) == WSH_OK);
    real.hw->rd.io->wr32(real.hw->rd.io->ctx, 0x34, 1);        /* the read-only nub window */
    CHECK(c.writes == 0 && c.reg[13] == 0);
    CHECK(spk_real_writes(&real, &refused) == 1 && refused == 1);
    real.hw->en.io->wr32(real.hw->en.io->ctx, 0x30c, 1);       /* the rw pin window */
    CHECK(b.writes == 1 && b.reg[195] == 1);
    CHECK(spk_real_writes(&real, &refused) == 2 && refused == 1);
    /* the real bus's own pin write to the ready window cannot get through either */
    c.reg[13] = 0;
    CHECK(wsh_pin_out(real.hw->rd.io, &real.pm_rd, 13, true) != WSH_OK || c.writes == 0);
    CHECK(c.writes == 0);
}

static void t_probe_counts_refused_writes(void)
{
    /* the number of `probe done writes=` is the attempts: a forwarded write and a refused one both count */
    static rf a;
    wsh_io ia = rf_io(&a);
    spk_guard g;
    cap k = { .n = 0 };
    spk_hw h;
    static rf b, c;
    wsh_io ib = rf_io(&b), ic = rf_io(&c);

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    spk_guard_init(&g, &ia, false);
    g.io.wr32(g.io.ctx, 4, 1);
    CHECK(g.refused == 1 && g.writes == 0);
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_probe(&RUN, &h, false) == WSH_OK);
    CHECK(has(&k, "probe done writes=0") && RUN.probe_writes == 0);
}

static void t_ready_stuck_low(void)
{
    static fake f;
    cap k = { .n = 0 };
    spk_bus b;
    wsh_err e;

    /* discovery completes, then the ready line sticks low and every packet is empty (all zero) */
    static const uint8_t none[1][2] = { { 0, 0 } };
    typing_setup(&TY, none, 0);
    b = T_bus(&TY);
    TY.f.always_ready_junk = true;                     /* ready asserted for ever; the queue is empty: the fake sends zero packets */
    TY.f.qn = 0;
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 600000000);
    /* with the line stuck from the start the BOOT read already sees only empty packets: discovery gives up first */
    CHECK(e != WSH_OK);
    (void)f;

    /* stuck only after discovery: the typing wrapper switches the junk on once the last request went out */
    typing_setup(&TY, none, 0);
    TY.stick_after_disc = true;
    b = T_bus(&TY);
    k.n = 0;
    spk_run_init(&RUN, sink, &k);
    e = spk_session(&RUN, &b, 600000000);
    CHECK(e == WSH_E_PROTO);
    CHECK(has(&k, "SPIKBD: ready stuck low: "));
    CHECK(TY.f.now > 2000000 && TY.f.now < 4000000);   /* by time (2 s), long before the 600 s window */
    CHECK(RUN.idle && TY.f.cs == false);
}

static void t_line_table_scrolls(void)
{
    cap k = { .n = 0 };

    spk_run_init(&RUN, sink, &k);
    for (unsigned i = 0; i < SPK_LINES + 5; i++) {
        char t[16];
        snprintf(t, sizeof t, "n%u", i);
        spk_say(&RUN, t);
    }
    CHECK(RUN.nline == SPK_LINES && RUN.total == SPK_LINES + 5 && k.n == SPK_LINES + 5);
    CHECK(!strcmp(RUN.line[SPK_LINES - 1], "SPIKBD: n28") && !strcmp(RUN.line[0], "SPIKBD: n5"));
    {
        char longtext[200];
        memset(longtext, 'x', sizeof longtext - 1);
        longtext[sizeof longtext - 1] = 0;
        spk_say(&RUN, longtext);
        CHECK(strlen(RUN.line[RUN.nline - 1]) == SPK_LINE_SIZE - 1);
    }
}

/* ---- the six bring-up rows (re/m1-spikbd-compare.md) ---- */
static fake *HOOK_F;
static const char *HOOK_AT;
static void (*HOOK_DO)(fake *);
static unsigned HOOK_PKTS;
static void hook(const char *line)
{
    if (HOOK_AT && strstr(line, HOOK_AT)) {
        HOOK_AT = NULL;
        HOOK_PKTS = HOOK_F->pkts_sent;
        HOOK_DO(HOOK_F);
    }
}

static void press_ab(fake *f)                    /* "ab", then Esc */
{
    static const uint8_t u[] = { 0x04, 0x05, 0x29 };

    for (unsigned i = 0; i < 3; i++) {
        key_report(f, 0, u[i]);
        key_report(f, 0, 0);
    }
}

static wsh_err run_hooked(fake *f, cap *k, const char *at, void (*what)(fake *), uint32_t echo_us)
{
    spk_bus b = fake_bus(f);
    wsh_err e;

    HOOK_F = f;
    HOOK_AT = at;
    HOOK_DO = what;
    on_line = hook;
    spk_run_init(&RUN, sink, k);
    e = spk_session(&RUN, &b, echo_us);
    on_line = NULL;
    return e;
}

static void t_stray_packets_before_boot(void)
{
    static fake f;
    cap k = { .n = 0 };

    fake_init(&f);
    f.stray_before_boot = true;                  /* 33 strays, more than the old budget of 16 */
    CHECK(run_hooked(&f, &k, "key echo:", press_ab, 2000000) == WSH_OK);
    CHECK(has(&k, "SPIKBD: disc boot ok") && !strcmp(RUN.typed, "ab"));
    CHECK(has(&k, "SPIKBD: disc dropped packets=33 bad-crc=2"));
}

static void t_boot_never_arrives(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    fake_init(&f);
    f.blank_burst = 1000000;                     /* blank packets for ever, never the boot packet */
    run_session(&f, &k, 0, &e);
    CHECK(e == WSH_E_TIMEOUT && has(&k, "SPIKBD: timeout boot"));
    CHECK(f.now >= 1055000 && f.now < 1200000);  /* reset + one second, not more */
    CHECK(f.pkts_sent == 0);
}

static void t_optional_steps_silent(void)
{
    static const unsigned mute[] = { MUTE_PTR_DESC, MUTE_IFACE_INFO, MUTE_PTR_DESC | MUTE_IFACE_INFO };

    for (unsigned i = 0; i < 3; i++) {
        static fake f;
        cap k = { .n = 0 };

        fake_init(&f);
        f.mute = mute[i];
        CHECK(run_hooked(&f, &k, "key echo:", press_ab, 2000000) == WSH_OK);
        CHECK(!strcmp(RUN.typed, "ab") && !has(&k, "FALLBACK"));
        CHECK(has(&k, "desc kbd"));
        if (mute[i] & MUTE_PTR_DESC)
            CHECK(has(&k, "SPIKBD: disc report-desc 2 skipped: no answer") && !has(&k, "disc report-desc ok") && !has(&k, "desc ptr"));
        if (mute[i] & MUTE_IFACE_INFO)
            CHECK(has(&k, "SPIKBD: disc iface-info 0 skipped: no answer") && has(&k, "disc iface-info 2 skipped") &&
                  !has(&k, "disc iface-info ok"));
    }
}

static void fb_packets(fake *f)
{
    uint8_t rep[16], m[64], p[256];
    unsigned n;

#define PUSH(flags, dev, id, len, key, spoil) do {                              \
        memset(rep, 0, sizeof rep);                                             \
        rep[0] = (id); rep[3] = (key);                                          \
        n = mk_msg(m, 0x10, 0, 0, rep, (len));                                  \
        mk_packet(p, (flags), (dev), m, n);                                     \
        if (spoil) p[200] ^= 1;                                                 \
        q_push(f, p); } while (0)
    PUSH(0x20, 1, 1, 9, 0x1b, 1);                /* 'x' with a bad packet CRC */
    PUSH(0x20, 2, 1, 9, 0x1b, 0);                /* trackpad */
    PUSH(0x40, 1, 1, 9, 0x1b, 0);                /* a reply flag */
    PUSH(0x20, 1, 2, 9, 0x1b, 0);                /* other report id */
    PUSH(0x20, 1, 1, 8, 0x1b, 0);                /* short */
    PUSH(0x20, 1, 1, 11, 0x1b, 0);               /* long */
    memset(rep, 0, sizeof rep);                  /* message CRC wrong inside a good packet */
    rep[0] = 1; rep[3] = 0x1b;
    n = mk_msg(m, 0x10, 0, 0, rep, 9);
    m[n - 1] ^= 1;
    mk_packet(p, 0x20, 1, m, n);
    q_push(f, p);
    mk_packet(p, 0x20, 1, m, n);                 /* a length that runs past the data: header refused */
    put16(p + 6, 0x400);
    put16(p + 254, crc_arc(p, 254));
    q_push(f, p);
    PUSH(0x20, 1, 1, 9, 0x04, 0);                /* 'a', no Fn byte */
    PUSH(0x20, 1, 1, 10, 0x05, 0);               /* 'b', with the Fn byte */
    PUSH(0x20, 1, 1, 10, 0x29, 0);               /* Esc */
    PUSH(0x20, 1, 1, 9, 0x06, 0);                /* after Esc: not read */
#undef PUSH
}

static void t_fallback_reads_keys(void)
{
    static const unsigned mute[] = { MUTE_DEVINFO, MUTE_KBD_DESC };

    for (unsigned i = 0; i < 2; i++) {
        static fake f;
        cap k = { .n = 0 };

        fake_init(&f);
        f.mute = mute[i];
        CHECK(run_hooked(&f, &k, "FALLBACK: discovery FAILED", fb_packets, 5000000) == WSH_E_TIMEOUT);
        CHECK(!strcmp(RUN.typed, "ab") && RUN.nkeys == 3 && RUN.nreports == 3);
        CHECK(HOOK_PKTS == f.pkts_sent && f.pkts_sent >= 1);       /* nothing is sent by the fallback */
        CHECK(has(&k, " crc=bad ") && has(&k, " crc=ok ") && has(&k, "fb active="));
        CHECK(has(&k, "FALLBACK end (discovery FAILED)") && has(&k, "badcrc=1") && has(&k, "FALLBACK reports=3 keys=3"));
        CHECK(!has(&k, "echo done") && RUN.idle && f.cs == false);
    }
    {   /* a descriptor without the keyboard usage is a failed discovery too */
        static fake f;
        cap k = { .n = 0 };

        fake_init(&f);
        f.kdesc = PTR_DESC;
        f.kdesc_len = sizeof PTR_DESC;
        CHECK(run_hooked(&f, &k, "FALLBACK: discovery FAILED", press_ab, 100000) == WSH_E_UNSUPPORTED);
        CHECK(has(&k, "no keyboard interface: discovery FAILED"));
    }
}

static void t_no_fallback_on_controller_failure(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    for (unsigned at = 1; at <= 3; at++) {       /* the boot read, the first request, its status word */
        fake_init(&f);
        f.fail_xfer_at = at;
        k.n = 0;
        run_session(&f, &k, 1000000, &e);
        CHECK(e == WSH_E_TIMEOUT && !has(&k, "FALLBACK") && f.xfers == at && RUN.idle);
    }
    fake_init(&f);
    f.ready_error = true;                        /* the pin register does not read back */
    k.n = 0;
    run_session(&f, &k, 1000000, &e);
    CHECK(e == WSH_E_TIMEOUT && !has(&k, "FALLBACK") && f.xfers == 0);
}

static void t_wrong_pin_function_writes_nothing(void)
{
    static rf a, b, c;
    static spk_real real;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;

    for (unsigned pin = 46; pin <= 49; pin++) {
        static const uint32_t bad[] = { 0, 0x40, 0x60, 0xffffffffu };

        for (unsigned v = 0; v < 4; v++) {
            cap k = { .n = 0 };

            memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
            hw_for(&h, &ia, &ib, &ic);
            b.reg[pin] = bad[v];
            spk_run_init(&RUN, sink, &k);
            CHECK(spk_poll(&RUN, &real, &h, true, 1000000) != WSH_OK);
            CHECK(a.writes + b.writes + c.writes == 0 && a.reads == 0);
            CHECK(has(&k, " WRONG") && has(&k, "poll refused: SPI3 pin function WRONG; nothing written"));
            CHECK(has(&k, "poll done writes=0") && !has(&k, "ctrl-init") && !has(&k, "FALLBACK"));
            spk_quiesce(&RUN);                   /* ExitBootServices: still nothing */
            CHECK(a.writes + b.writes + c.writes == 0);
            k.n = 0;
            CHECK(spk_probe(&RUN, &h, false) != WSH_OK && has(&k, "probe pinfunc WRONG") && has(&k, "probe done writes=0"));
        }
    }
    {   /* no pinctrl_ap window: refused, nothing written */
        cap k = { .n = 0 };

        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
        hw_for(&h, &ia, &ib, &ic);
        h.en.name = "pinctrl_nub";
        spk_run_init(&RUN, sink, &k);
        CHECK(spk_poll(&RUN, &real, &h, true, 1000000) != WSH_OK && a.writes + b.writes + c.writes == 0);
        CHECK(has(&k, "no window of pinctrl_ap"));
    }
}

static void burst_then_keys(fake *f)
{
    f->blank_burst = 500;                        /* far over the old 64, well under 2 s */
    press_ab(f);
}

static void t_long_blank_burst(void)
{
    static fake f;
    cap k = { .n = 0 };

    fake_init(&f);
    CHECK(run_hooked(&f, &k, "key echo:", burst_then_keys, 5000000) == WSH_OK);
    CHECK(!strcmp(RUN.typed, "ab") && !has(&k, "ready stuck low"));
}

static void stick(fake *f) { f->always_ready_junk = true; }

static void t_stuck_line_ends_at_its_limit(void)
{
    static fake f;
    cap k = { .n = 0 };

    fake_init(&f);                               /* the echo window is shorter than the stuck limit: the window ends it */
    CHECK(run_hooked(&f, &k, "key echo:", stick, 500000) == WSH_OK);
    CHECK(f.now < 1000000 && has(&k, "echo done"));
    fake_init(&f);
    k.n = 0;
    CHECK(run_hooked(&f, &k, "key echo:", stick, 60000000) == WSH_E_PROTO);
    CHECK(f.now > 2000000 && f.now < 2500000 && has(&k, "ready stuck low"));
}

static void freeze(fake *f) { f->stuck_clock = true; f->always_ready_junk = true; }

static void t_frozen_clock_still_ends(void)
{
    static fake f;
    cap k = { .n = 0 };

    fake_init(&f);                               /* stuck line in the echo: ends by count */
    CHECK(run_hooked(&f, &k, "key echo:", freeze, 600000000) == WSH_E_PROTO);
    CHECK(has(&k, "ready stuck low: 4096"));
    fake_init(&f);                               /* discovery over blank packets, then the fallback: both end */
    f.stuck_clock = true;
    f.always_ready_junk = true;
    f.blank_burst = 100000000;
    k.n = 0;
    {
        wsh_err e;

        run_session(&f, &k, 100000, &e);
        CHECK(e == WSH_E_TIMEOUT && has(&k, "FALLBACK end") && f.xfers < 4096 + 20);
    }
}

#define RUNT(t) do { int before = t_fail; t (); printf ("%s  %s\n", t_fail == before ? "ok  " : "FAIL", #t); } while (0)

/* ---- the screen: the pinned block stays, the rest scrolls ---- */
static char SCR[SPK_LINES][SPK_LINE_SIZE];
static unsigned NSCR;
static void screen(void)
{
    memset(SCR, 'Z', sizeof SCR);
    NSCR = spk_screen(&RUN, SCR);
    CHECK(NSCR <= SPK_LINES);
    for (unsigned i = 0; i < NSCR; i++)
        CHECK(memchr(SCR[i], 0, SPK_LINE_SIZE) != NULL);
}
/* the line is in the pinned block (the top SPK_PIN_LINES) */
static bool pin(const char *sub)
{
    for (unsigned i = 0; i < NSCR && i < SPK_PIN_LINES; i++)
        if (strstr(SCR[i], sub))
            return true;
    printf("      not pinned: %s\n", sub);
    for (unsigned i = 0; i < NSCR; i++)
        printf("      |%s\n", SCR[i]);
    return false;
}
static bool shown(const char *sub)
{
    for (unsigned i = 0; i < NSCR; i++)
        if (strstr(SCR[i], sub))
            return true;
    return false;
}

static void t_screen_success(void)
{
    static const uint8_t keys[][2] = { { 0, 0x04 }, { 0, 0x05 }, { 0, 0x06 }, { 0, 0x07 }, { 0, 0x08 }, { 0, 0x09 }, { 0, 0x29 } };
    cap k = { .n = 0 };
    spk_bus b;

    typing_setup(&TY, keys, 7);
    TY.f.mute = MUTE_IFACE_INFO;
    b = T_bus(&TY);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_session(&RUN, &b, 30000000) == WSH_OK);
    CHECK(RUN.total > SPK_LINES);                      /* it did scroll */
    screen();
    CHECK(NSCR == SPK_LINES);
    CHECK(pin("G2 writes=0 REFUSED=0") && pin("pinfunc -") && pin("ref=0 bus=0 ctrl-init=-"));
    CHECK(pin("reset=ok boot=ok devinfo=ok kbddesc=ok"));
    CHECK(pin("skipped: iface-info 0 iface-info 1 iface-info 2"));
    CHECK(pin("echo=NORMAL reports=13 keys=7"));
    CHECK(pin("xfers=0 no-xfer-flags=0 fifo-errors=0 flags=0x0") && pin("dropped=0 bad-crc=0"));
    CHECK(pin("RESULT OK"));
    CHECK(shown("SPIKBD: idle ok") && shown("SPIKBD: echo done") && shown("SPIKBD: typed abcdef"));
    CHECK(shown("SPIKBD: rep ") && !shown("SPIKBD: reset ok"));       /* the old lines went, the sink had them */
    CHECK(has(&k, "SPIKBD: reset ok") && has(&k, "SPIKBD: disc boot ok"));
}

static void t_screen_fallback(void)
{
    static fake f;
    cap k = { .n = 0 };
    wsh_err e;

    fake_init(&f);
    f.mute = MUTE_DEVINFO;
    run_session(&f, &k, 1000000, &e);
    CHECK(e == WSH_E_TIMEOUT);
    screen();
    CHECK(pin("reset=ok boot=ok devinfo=timeout kbddesc=-"));
    CHECK(pin("skipped: none"));
    CHECK(pin("echo=FALLBACK reads=") && pin(" data=0 badcrc=0 keys=0"));
    CHECK(pin("RESULT FAIL: timeout device-info"));
    CHECK(shown("FALLBACK end") && shown("idle ok"));
}

static void t_screen_failing(void)
{
    /* over the real libraries: pin words, clocks, ctrl-init, writes and transfer counters; then a wrong pin function */
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    static spk_real real;
    cap k = { .n = 0 };
    char want[40];
    uint32_t refused = 0;

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
    c.reg[13] = 1;
    hw_for(&h, &ia, &ib, &ic);
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, true, 1000000) == WSH_E_TIMEOUT);
    screen();
    snprintf(want, sizeof want, "G2 writes=%u REFUSED=0", (unsigned)spk_real_writes(&real, &refused));
    CHECK(pin(want) && spk_real_writes(&real, &refused) > 0);
    CHECK(pin("pinfunc 46=00000020 ok 47=00000020 ok 48=00000020 ok 49=00000020 ok"));
    CHECK(pin("ref=120000000 bus=8000000 ctrl-init=ok"));
    CHECK(pin("reset=ok boot=timeout devinfo=- kbddesc=-"));
    CHECK(pin("echo=FALLBACK"));
    snprintf(want, sizeof want, "xfers=%u no-xfer-flags=%u ", (unsigned)real.ctrl.n_xfer, (unsigned)real.ctrl.n_no_done);
    CHECK(pin(want) && pin("dropped="));
    CHECK(pin("RESULT FAIL: timeout boot"));

    memset(&a, 0, sizeof a); memset(&b, 0, sizeof b);
    hw_for(&h, &ia, &ib, &ic);
    for (unsigned i = 46; i <= 49; i++)
        b.reg[i] = 0;
    spk_run_init(&RUN, sink, &k);
    CHECK(spk_poll(&RUN, &real, &h, true, 1000000) == WSH_E_UNSUPPORTED);
    screen();
    CHECK(pin("G2 writes=0 REFUSED=0"));
    CHECK(pin("pinfunc 46=00000000 WRONG 47=00000000 WRONG 48=00000000 WRONG 49=00000000 WRONG"));
    CHECK(pin("RESULT FAIL: WRONG pinfunc"));
}

/* G1b: nothing pinned, nothing scrolled, the screen is the lines said */
static void t_screen_probe(void)
{
    static rf a, b, c;
    wsh_io ia = rf_io(&a), ib = rf_io(&b), ic = rf_io(&c);
    spk_hw h;
    cap k = { .n = 0 };

    for (int words = 0; words < 2; words++) {
        memset(&a, 0, sizeof a); memset(&b, 0, sizeof b); memset(&c, 0, sizeof c);
        hw_for(&h, &ia, &ib, &ic);
        spk_run_init(&RUN, sink, &k);
        k.n = 0;
        CHECK(spk_probe(&RUN, &h, words != 0) == WSH_OK);
        CHECK(RUN.total == RUN.nline && RUN.nline == k.n);
        screen();
        CHECK(NSCR == RUN.nline && !memcmp(SCR[0], k.l[0], strlen(k.l[0]) + 1));
        CHECK(shown("probe pinfunc ok") && shown("probe done writes=0") && !shown("RESULT"));
    }
}

int main(void)
{
    RUNT(t_decoder);
    RUNT(t_shift_comma_is_not_backspace);
    RUNT(t_poll_refused_on_read_only_windows);
    RUNT(t_write_guard_by_window_rw);
    RUNT(t_probe_counts_refused_writes);
    RUNT(t_ready_stuck_low);
    RUNT(t_line_table_scrolls);
    RUNT(t_guard_refuses);
    RUNT(t_probe_pins_only);
    RUNT(t_probe_words);
    RUNT(t_probe_all_ones_and_absent);
    RUNT(t_poll_without_g2_touches_nothing);
    RUNT(t_shipped_tables_and_firmware_guard);
    RUNT(t_poll_real_libs_no_ready);
    RUNT(t_full_discovery_and_typing);
    RUNT(t_typed_text);
    RUNT(t_fast_clock_no_violation);
    RUNT(t_report_id_descriptor_decodes);
    RUNT(t_report_id_vendor_bits_and_other_reports);
    RUNT(t_no_layout_is_raw_only);
    RUNT(t_split_report);
    RUNT(t_waits_carry_the_margin);
    RUNT(t_error_codes_are_not_keys);
    RUNT(t_no_ready_times_out_in_bounded_time);
    RUNT(t_bad_crc);
    RUNT(t_all_ones_bus);
    RUNT(t_echo_bounds);
    RUNT(t_stuck_clock_session_terminates);
    RUNT(t_quiesce_idempotent);
    RUNT(t_stray_packets_before_boot);
    RUNT(t_boot_never_arrives);
    RUNT(t_optional_steps_silent);
    RUNT(t_fallback_reads_keys);
    RUNT(t_no_fallback_on_controller_failure);
    RUNT(t_wrong_pin_function_writes_nothing);
    RUNT(t_long_blank_burst);
    RUNT(t_stuck_line_ends_at_its_limit);
    RUNT(t_frozen_clock_still_ends);
    RUNT(t_screen_success);
    RUNT(t_screen_fallback);
    RUNT(t_screen_failing);
    RUNT(t_screen_probe);
    printf("%d checks, %d failed\n", t_checks, t_fail);
    return t_fail ? 1 : 0;
}
