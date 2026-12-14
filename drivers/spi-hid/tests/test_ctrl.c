/* SPDX-License-Identifier: MIT */
/* Host tests of spihid-ctrl (TEST-STRATEGY 4.2) against tests/fifo_model.h. */
#include <stdio.h>

#include "fifo_model.h"

#define CHECK(x) do { if (!(x)) { \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); failures++; } } while (0)

static int failures;
static fm m;

#define REF 120000000u
#define BUS 8000000u

static wsh_err init(wsh_ctrl *c, const wsh_regmap *rm, uint32_t ref, uint32_t bus,
                    enum wsh_mode mode)
{
    wsh_io io = fm_io(&m);
    return wsh_ctrl_init(c, &io, rm, ref, bus, mode);
}

/* A working controller: model table, mode poll, logs cleared after init. */
static wsh_regmap table;
static wsh_ctrl ready(void)
{
    wsh_ctrl c;
    fm_reset(&m);
    table = fm_table();
    CHECK(init(&c, &table, REF, BUS, WSH_MODE_POLL) == WSH_OK);
    m.nlog = m.nreads = m.rx_reads = 0;
    return c;
}

static void test_not_usable_writes_nothing(void)
{
    wsh_ctrl c;
    for (int mode = WSH_MODE_OFF; mode <= WSH_MODE_IRQ; mode++) {
        fm_reset(&m);
        CHECK(init(&c, &wsh_regmap_v1, REF, BUS, (enum wsh_mode)mode) == WSH_E_REGMAP);
        CHECK(m.nlog == 0 && m.nreads == 0);

        wsh_regmap t = fm_table();
        t.usable = false;
        CHECK(init(&c, &t, REF, BUS, (enum wsh_mode)mode) == WSH_E_REGMAP);
        CHECK(m.nlog == 0 && m.nreads == 0);

        CHECK(wsh_ctrl_cs(&c, true) == WSH_E_NOTREADY);
        CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 4, 100) == WSH_E_NOTREADY);
        CHECK(m.nlog == 0 && m.nreads == 0);
    }
}

static void test_v1_is_all_placeholders(void)
{
    const wsh_regmap *r = &wsh_regmap_v1;
    const uint32_t off[] = { r->ctrl, r->cfg, r->pin, r->tx, r->rx, r->clkdiv, r->rx_cnt,
        r->tx_cnt, r->fifo_stat, r->xfer_ie, r->xfer_if, r->fifo_ie, r->fifo_if,
        r->shift_cfg, r->pin_cfg, r->dly_pre, r->dly_post, r->pop_regs[0], r->pop_regs[1] };
    CHECK(!r->usable);
    CHECK(strcmp(r->name, "v1") == 0);
    for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++)
        CHECK(off[i] == WSH_REG_UNKNOWN);

    /* even a copy forced to usable cannot reach the bus */
    wsh_regmap t = *r;
    t.usable = true;
    wsh_ctrl c;
    fm_reset(&m);
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_REGMAP);
    CHECK(m.nlog == 0 && m.nreads == 0);
}

static void test_mode_too_low(void)
{
    wsh_ctrl c;
    wsh_regmap t = fm_table();
    for (int mode = WSH_MODE_OFF; mode < WSH_MODE_POLL; mode++) {
        fm_reset(&m);
        CHECK(init(&c, &t, REF, BUS, (enum wsh_mode)mode) == WSH_E_NOTREADY);
        CHECK(m.nlog == 0 && m.nreads == 0);
    }
    fm_reset(&m);
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_IRQ) == WSH_OK);
}

static void test_params(void)
{
    wsh_ctrl c;
    wsh_regmap t = fm_table();
    wsh_io io = fm_io(&m);
    fm_reset(&m);
    CHECK(wsh_ctrl_init(NULL, &io, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_init(&c, NULL, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_init(&c, &io, NULL, REF, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_init(&c, &io, &t, 0, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_init(&c, &io, &t, REF, 0, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_init(&c, &io, &t, REF, BUS, (enum wsh_mode)7) == WSH_E_PARAM);
    wsh_io bad = io;
    bad.stall_us = NULL;
    CHECK(wsh_ctrl_init(&c, &bad, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
    CHECK(m.nlog == 0);
    CHECK(wsh_ctrl_cs(NULL, true) == WSH_E_PARAM);
    CHECK(wsh_ctrl_xfer(NULL, NULL, NULL, 1, 1) == WSH_E_PARAM);

    c = ready();
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 0, 100) == WSH_E_PARAM);
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 4, 0) == WSH_E_PARAM);
    CHECK(m.nlog == 0 && m.nreads == 0);
}

static void test_bad_table(void)
{
    wsh_ctrl c;
    wsh_regmap t;
#define BAD(field, value) do { \
        fm_reset(&m); t = fm_table(); t.field = (value); \
        CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_REGMAP); \
        CHECK(m.nlog == 0 && m.nreads == 0); } while (0)
    BAD(ctrl, WSH_REG_UNKNOWN);
    BAD(rx, FM_RX + 2);          /* misaligned */
    BAD(fifo_if, FM_WINDOW);     /* outside the window */
    BAD(window_len, 0);
    BAD(ctrl_run, 0);
    BAD(ctrl_rst_rx, 0);
    BAD(cfg_mode_mask, 0);
    BAD(cfg_set, FM_MODE);       /* would undo PIO */
    BAD(pin_cs, 0);
    BAD(stat_rx_mask, 0);
    BAD(stat_tx_shift, 32);
    BAD(if_rx_overflow, 0);
    BAD(if_tx_underrun, 0);
    BAD(fifo_depth, 0);
    BAD(clkdiv_min, 0);
    BAD(clkdiv_max, 0);
#undef BAD
}

static void test_divider(void)
{
    static const struct { uint32_t ref, bus, min, max, div; wsh_err err; } v[] = {
        { 120000000, 8000000, 1, 0x7ff, 15, WSH_OK },
        { 120000000, 7000000, 1, 0x7ff, 18, WSH_OK },   /* 17.14 rounds up */
        { 24000000, 8000000, 1, 0x7ff, 3, WSH_OK },
        { 24000000, 24000000, 1, 0x7ff, 1, WSH_OK },
        { 24000000, 100000000, 1, 0x7ff, 1, WSH_OK },
        { 24000000, 100000000, 2, 0x7ff, 0, WSH_E_REGMAP },  /* below min */
        { 120000000, 1000, 1, 0x7ff, 0, WSH_E_REGMAP },      /* above max */
        { 0xffffffffu, 2, 1, 0xffffffffu, 0x80000000u, WSH_OK }, /* no 32-bit wrap */
    };
    for (unsigned i = 0; i < sizeof v / sizeof v[0]; i++) {
        wsh_ctrl c;
        wsh_regmap t = fm_table();
        t.clkdiv_min = v[i].min;
        t.clkdiv_max = v[i].max;
        fm_reset(&m);
        CHECK(init(&c, &t, v[i].ref, v[i].bus, WSH_MODE_POLL) == v[i].err);
        if (v[i].err == WSH_OK) {
            CHECK(m.reg[FM_CLKDIV / 4] == v[i].div);
            CHECK(v[i].ref / m.reg[FM_CLKDIV / 4] <= v[i].bus);
        } else {
            CHECK(m.nlog == 0);
        }
    }
}

static void test_init_state(void)
{
    wsh_ctrl c;
    wsh_regmap t = fm_table();
    fm_reset(&m);
    m.ntx = 3;
    m.nrx = 5;
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_OK);
    CHECK((m.reg[FM_CFG / 4] & FM_MODE) == 0);
    CHECK(m.reg[FM_CFG / 4] == (0x1000u | FM_CFG_SET));
    CHECK(m.reg[FM_XIE / 4] == 0 && m.reg[FM_FIE / 4] == 0);
    CHECK(m.ntx == 0 && m.nrx == 0);
    CHECK(m.reg[FM_PIN / 4] == (0x80u | FM_PIN_CS));   /* released (active low) */
    CHECK(m.rx_reads == 0);

    fm_reset(&m);
    m.reg[FM_PIN / 4] = 0x80u | FM_PIN_CS;
    t.cs_active_low = false;
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_OK);
    CHECK(m.reg[FM_PIN / 4] == 0x80u);                 /* released (active high) */
}

static void test_init_mode_readback(void)
{
    wsh_ctrl c;
    wsh_regmap t = fm_table();
    fm_reset(&m);
    m.mode_bits_stuck = true;
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_REGMAP);
    CHECK(fm_writes_to(&m, FM_PIN) == 0);
    CHECK(wsh_ctrl_cs(&c, true) == WSH_E_NOTREADY);

    /* a failed re-init also invalidates a controller that was ready */
    c = ready();
    m.mode_bits_stuck = true;
    CHECK(init(&c, &table, REF, BUS, WSH_MODE_POLL) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 4, 100) == WSH_E_NOTREADY);
}

static void test_cs(void)
{
    wsh_ctrl c = ready();
    CHECK(wsh_ctrl_cs(&c, true) == WSH_OK);
    CHECK(m.reg[FM_PIN / 4] == 0x80u);
    CHECK(wsh_ctrl_cs(&c, false) == WSH_OK);
    CHECK(m.reg[FM_PIN / 4] == (0x80u | FM_PIN_CS));
    CHECK(m.nlog == 2 && fm_writes_to(&m, FM_PIN) == 2);
    CHECK(m.rx_reads == 0);

    table.cs_active_low = false;
    CHECK(wsh_ctrl_cs(&c, true) == WSH_OK);
    CHECK(m.reg[FM_PIN / 4] == (0x80u | FM_PIN_CS));
    CHECK(wsh_ctrl_cs(&c, false) == WSH_OK);
    CHECK(m.reg[FM_PIN / 4] == 0x80u);
}

static void one_xfer(uint32_t depth, uint32_t rate, uint32_t len, bool with_tx, bool with_rx,
                     bool shifter)
{
    static uint8_t tx[1024], rx[1025];
    wsh_ctrl c = ready();
    table.fifo_depth = depth;
    m.depth = depth;
    m.rate = rate;
    m.shifter = shifter;
    m.nmosi = 0;
    for (uint32_t i = 0; i < len; i++)
        tx[i] = (uint8_t)(i * 7 + 1);
    memset(rx, 0xee, sizeof rx);
    CHECK(wsh_ctrl_cs(&c, true) == WSH_OK);
    uint32_t pin_writes = fm_writes_to(&m, FM_PIN);
    CHECK(wsh_ctrl_xfer(&c, with_tx ? tx : NULL, with_rx ? rx : NULL, len, 100000) == WSH_OK);
    CHECK(fm_writes_to(&m, FM_PIN) == pin_writes);
    CHECK(m.violations == 0);
    CHECK(m.nmosi == len);
    CHECK(m.rx_reads == len);
    CHECK(m.ntx == 0 && m.nrx == 0);
    CHECK(m.reg[FM_FIF / 4] == 0);
    CHECK(!(m.reg[FM_CTRL / 4] & FM_RUN));
    CHECK(m.reg[FM_RXCNT / 4] == len && m.reg[FM_TXCNT / 4] == len);
    for (uint32_t i = 0; i < len; i++) {
        uint8_t sent = with_tx ? tx[i] : table.tx_idle;
        CHECK(m.mosi[i] == sent);
        if (with_rx)
            CHECK(rx[i] == (uint8_t)(sent ^ FM_XOR));
    }
    CHECK(rx[with_rx ? len : 0] == 0xee);
}

static void test_xfer_lengths(void)
{
    static const uint32_t len[] = { 1, 4, 5, 15, 16, 17, 256, 1000 };
    static const uint32_t depth[] = { 1, 4, 16 };
    static const uint32_t rate[] = { 1, 3, 32 };
    for (unsigned s = 0; s < 2; s++)
    for (unsigned d = 0; d < 3; d++)
        for (unsigned r = 0; r < 3; r++)
            for (unsigned i = 0; i < sizeof len / sizeof len[0]; i++)
                one_xfer(depth[d], rate[r], len[i], true, true, s);
}

/* A byte in the shift register is in neither FIFO: the engine must not rely on levels only. */
static void test_xfer_bursty_shifter(void)
{
    static uint8_t rx[256];
    wsh_ctrl c = ready();
    m.shifter = m.bursty = true;
    m.nmosi = 0;
    CHECK(wsh_ctrl_xfer(&c, NULL, rx, sizeof rx, 100000) == WSH_OK);
    CHECK(m.nmosi == sizeof rx && m.rx_reads == sizeof rx && m.violations == 0);
}

static void test_xfer_null_buffers(void)
{
    one_xfer(16, 3, 40, false, true, false);
    one_xfer(16, 3, 40, true, false, false);
    one_xfer(16, 3, 40, false, false, false);
}

/* An error: the code, chip select untouched, FIFOs flushed, engine stopped. */
static void failed_xfer(wsh_ctrl *c, wsh_err want, uint32_t timeout_us)
{
    uint8_t rx[64];
    CHECK(wsh_ctrl_cs(c, true) == WSH_OK);
    uint32_t pin_writes = fm_writes_to(&m, FM_PIN);
    CHECK(wsh_ctrl_xfer(c, NULL, rx, sizeof rx, timeout_us) == want);
    CHECK(fm_writes_to(&m, FM_PIN) == pin_writes);
    CHECK(m.reg[FM_PIN / 4] == 0x80u);
    CHECK(m.ntx == 0 && m.nrx == 0);
    CHECK(!(m.reg[FM_CTRL / 4] & FM_RUN));
    CHECK(m.reg[FM_FIF / 4] == 0);
    CHECK(m.violations == 0);
}

static void test_timeout(void)
{
    wsh_ctrl c = ready();
    m.stuck = true;
    uint64_t t0 = m.now = 5000;
    failed_xfer(&c, WSH_E_TIMEOUT, 200);
    CHECK(m.now - t0 >= 200 && m.now - t0 <= 201);

    /* the controller works again afterwards */
    m.stuck = false;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 32, 1000) == WSH_OK);

    /* a clock that does not move must not make the wait endless */
    c = ready();
    m.stuck = m.stuck_clock = true;
    failed_xfer(&c, WSH_E_TIMEOUT, 200);
    CHECK(m.nreads < 1000);
}

static void test_fifo_errors(void)
{
    wsh_ctrl c = ready();
    m.fault_after = 10;
    m.fault_flags = FM_IF_OVER;
    failed_xfer(&c, WSH_E_FIFO, 1000);

    c = ready();
    m.fault_after = 10;
    m.fault_flags = FM_IF_UNDER;
    failed_xfer(&c, WSH_E_FIFO, 1000);

    /* a flag raised with the very last byte */
    c = ready();
    m.fault_after = 64;
    m.fault_flags = FM_IF_OVER;
    failed_xfer(&c, WSH_E_FIFO, 1000);

    c = ready();
    m.force_rx_level = 17;           /* above the depth */
    failed_xfer(&c, WSH_E_FIFO, 1000);

    c = ready();
    m.force_tx_level = 200;
    failed_xfer(&c, WSH_E_FIFO, 1000);

    c = ready();
    m.stuck = true;
    m.force_rx_level = 16;           /* plausible depth, but 16 in flight ... */
    table.fifo_depth = 16;
    m.depth = 16;
    uint8_t one;
    CHECK(wsh_ctrl_xfer(&c, NULL, &one, 1, 1000) == WSH_E_FIFO);  /* ... not 1 */
    CHECK(m.rx_reads == 0);

    m.stuck = false;
    m.force_rx_level = -1;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 32, 1000) == WSH_OK);
}

static void test_peek(void)
{
    wsh_regmap t = fm_table();
    wsh_io io = fm_io(&m);
    uint32_t v = 0;
    fm_reset(&m);
    t.usable = false;

    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_PROBE, &v) == WSH_OK && v == 0x80u);
    CHECK(m.nreads == 1);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_OFF, &v) == WSH_E_NOTREADY);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_POLL, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_IRQ, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_RX, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_TX, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, 0x3f0, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_PROBE, NULL) == WSH_E_PARAM);
    CHECK(wsh_ctrl_peek(&io, &wsh_regmap_v1, WSH_REG_UNKNOWN, WSH_MODE_PROBE, &v)
          == WSH_E_REGMAP);
    /* a table that does not say where a FIFO port is allows no read at all */
    t.pop_regs[0] = WSH_REG_UNKNOWN;
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(m.nreads == 1 && m.nlog == 0);

    t = fm_table();
    CHECK(wsh_ctrl_peek(&io, &t, FM_CFG, WSH_MODE_POLL, &v) == WSH_OK);
}

int main(void)
{
    test_not_usable_writes_nothing();
    test_v1_is_all_placeholders();
    test_mode_too_low();
    test_params();
    test_bad_table();
    test_divider();
    test_init_state();
    test_init_mode_readback();
    test_cs();
    test_xfer_lengths();
    test_xfer_bursty_shifter();
    test_xfer_null_buffers();
    test_timeout();
    test_fifo_errors();
    test_peek();
    if (failures) {
        printf("test_ctrl: %d failures\n", failures);
        return 1;
    }
    printf("test_ctrl: ok\n");
    return 0;
}
