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
        wsh_regmap t = fm_table();
        t.usable = false;
        CHECK(init(&c, &t, REF, BUS, (enum wsh_mode)mode) == WSH_E_REGMAP);
        CHECK(m.nlog == 0 && m.nreads == 0);

        CHECK(wsh_ctrl_cs(&c, true) == WSH_E_NOTREADY);
        CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 4, 100) == WSH_E_NOTREADY);
        CHECK(m.nlog == 0 && m.nreads == 0);
    }
}

/* v1 as transcribed from spi-apple.c, usable since it ran on the machine (G2, 2026-12-27). */
static void test_v1_rows(void)
{
    const wsh_regmap *r = &wsh_regmap_v1;
    CHECK(r->usable);
    CHECK(strcmp(r->name, "v1") == 0);
    CHECK(r->ctrl == 0x000 && r->cfg == 0x004 && r->pin == 0x00c);
    CHECK(r->tx == 0x010 && r->rx == 0x020 && r->clkdiv == 0x030);
    CHECK(r->rx_cnt == 0x034 && r->tx_cnt == 0x04c && r->fifo_stat == 0x10c);
    CHECK(r->xfer_ie == 0x130 && r->xfer_if == 0x134 && r->fifo_ie == 0x138);
    CHECK(r->fifo_if == 0x13c && r->shift_cfg == 0x150 && r->pin_cfg == 0x154);
    CHECK(r->dly_pre == 0x160 && r->dly_post == 0x168);
    CHECK(r->ctrl_run == 0x1 && r->ctrl_rst_tx == 0x4 && r->ctrl_rst_rx == 0x8);
    CHECK(r->cfg_value == 0x20 && r->cfg_mode_mask == 0x60);
    CHECK(r->pin_cs == 0x2 && r->cs_active_low);
    CHECK(r->stat_tx_shift == 8 && r->stat_tx_mask == 0xff);
    CHECK(r->stat_rx_shift == 24 && r->stat_rx_mask == 0xff);
    CHECK(r->if_rx_underrun == 0x10000 && r->if_tx_overflow == 0x20000);
    CHECK(r->if_xfer_done == 0x3);
    CHECK(r->shift_clear == 0x013f0000 && r->shift_set == 0x00080000);
    CHECK(r->pincfg_clear == 0x200 && r->pincfg_set == 0x2);
    CHECK(r->fifo_depth == 16 && r->clkdiv_min == 1 && r->clkdiv_max == 0x7ff);
    CHECK(r->pop_regs[0] == r->rx && r->pop_regs[1] == WSH_REG_UNKNOWN);

    /* complete enough to drive the engine */
    wsh_regmap t = *r;
    wsh_ctrl c;
    fm_reset(&m);
    wsh_io io = fm_io(&m);
    io.wr32 = NULL;
    CHECK(wsh_ctrl_init(&c, &io, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_PARAM);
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
    BAD(pin_cs, 0);
    BAD(stat_rx_mask, 0);
    BAD(stat_tx_shift, 32);
    BAD(if_rx_underrun, 0);
    BAD(if_tx_overflow, 0);
    BAD(if_xfer_done, 0);
    BAD(shift_cfg, WSH_REG_UNKNOWN);
    BAD(pin_cfg, WSH_REG_UNKNOWN);
    BAD(dly_pre, WSH_REG_UNKNOWN);
    BAD(dly_post, WSH_REG_UNKNOWN);
    BAD(xfer_if, WSH_REG_UNKNOWN);
    BAD(stat_tx_mask, 0x0f);     /* cannot report a full FIFO */
    BAD(stat_rx_mask, 0x0f);
    BAD(fifo_depth, 0);
    BAD(clkdiv_min, 0);
    BAD(clkdiv_max, 0);
#undef BAD

    /* depth limit, with level masks wide enough not to be the reason */
    fm_reset(&m);
    t = fm_table();
    t.stat_tx_mask = t.stat_rx_mask = 0x1ff;
    t.fifo_depth = 256;
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_OK);
    fm_reset(&m);
    t.fifo_depth = 257;
    CHECK(init(&c, &t, REF, BUS, WSH_MODE_POLL) == WSH_E_REGMAP);
    CHECK(m.nlog == 0);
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
    CHECK(m.reg[FM_CFG / 4] == FM_CFG_VAL);              /* written whole */
    CHECK(m.reg[FM_SHIFT / 4] == ((0x00c00005u & ~FM_SH_CLR) | FM_SH_SET));
    CHECK(m.reg[FM_PINCFG / 4] == FM_PC_SET + 1u);
    CHECK(m.reg[FM_DPRE / 4] == 0 && m.reg[FM_DPOST / 4] == 0);
    CHECK(m.log[0].off == FM_PIN);                       /* CS released first */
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
    CHECK(m.reg[FM_PIN / 4] == (0x80u | FM_PIN_CS));   /* released all the same */
    CHECK(fm_writes_to(&m, FM_CLKDIV) == 0);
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
    CHECK(m.done_flagged);
    CHECK(m.reg[FM_CTRL / 4] == 0);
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
    CHECK(m.reg[FM_CTRL / 4] == 0);
    CHECK(m.reg[FM_FIF / 4] == 0 && m.reg[FM_XIF / 4] == 0);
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
    wsh_ctrl c = ready();                      /* a flag with every byte delivered: counted, cleared, not fatal */
    m.fault_after = 10;
    m.fault_flags = FM_IF_OVER;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 64, 1000) == WSH_OK);
    CHECK(c.n_fifo_err == 1 && c.fifo_flags == FM_IF_OVER && !(m.reg[FM_FIF / 4] & FM_IF_OVER));

    c = ready();
    m.fault_after = 10;
    m.fault_flags = FM_IF_UNDER;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 64, 1000) == WSH_OK);
    CHECK(c.n_fifo_err == 1 && c.fifo_flags == FM_IF_UNDER);

    c = ready();                               /* a flag raised with the very last byte */
    m.fault_after = 64;
    m.fault_flags = FM_IF_OVER;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 64, 1000) == WSH_OK && c.n_fifo_err == 1);
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 8, 1000) == WSH_OK && c.n_fifo_err == 1 && c.n_xfer == 2);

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

    /* a listed word that is also a FIFO port stays unread */
    t = fm_table();
    t.pop_regs[0] = FM_PIN;
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    t = fm_table();
    t.pop_regs[1] = FM_CFG;
    CHECK(wsh_ctrl_peek(&io, &t, FM_CFG, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    t = fm_table();
    t.rx = FM_CLKDIV;
    CHECK(wsh_ctrl_peek(&io, &t, FM_CLKDIV, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    t = fm_table();
    CHECK(wsh_ctrl_peek(&io, &t, FM_RXCNT, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_TXCNT, WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, (enum wsh_mode)4, &v) == WSH_E_PARAM);
    CHECK(wsh_ctrl_peek(&io, &t, FM_PIN, (enum wsh_mode)-1, &v) == WSH_E_PARAM);
    CHECK(m.nreads == 1 && m.nlog == 0);

    /* the probe words of DESIGN-IN-THE-SMALL 5, on the real v1 offsets */
    static const uint32_t words[] = { 0x000, 0x004, 0x00c, 0x030, 0x10c, 0x130, 0x134,
                                      0x138, 0x13c, 0x150, 0x154, 0x160, 0x168 };
    static const uint32_t never[] = { 0x008, 0x010, 0x020, 0x034, 0x038, 0x04c };
    for (unsigned i = 0; i < sizeof words / sizeof words[0]; i++)
        CHECK(wsh_ctrl_peek(&io, &wsh_regmap_v1, words[i], WSH_MODE_PROBE, &v) == WSH_OK);
    for (unsigned i = 0; i < sizeof never / sizeof never[0]; i++)
        CHECK(wsh_ctrl_peek(&io, &wsh_regmap_v1, never[i], WSH_MODE_PROBE, &v) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_peek(&io, &wsh_regmap_v1, 0x000, WSH_MODE_POLL, &v) == WSH_OK);
    CHECK(m.nlog == 0);

    t = fm_table();
    CHECK(wsh_ctrl_peek(&io, &t, FM_CFG, WSH_MODE_POLL, &v) == WSH_OK);
}

/* Bytes keep moving but the time is up: the clock alone must end the transfer (a pass counts for at most 1/16 of the timeout). */
static void test_timeout_while_moving(void)
{
    wsh_ctrl c = ready();
    m.rate = 1;
    m.clock_step = 100;
    failed_xfer(&c, WSH_E_TIMEOUT, 500);
    CHECK(m.nmosi < 40);                       /* of 64: 16 passes, and at most one FIFO in flight */
}

/* The caller is suspended for longer than the timeout in the middle of a transfer (F-61): the packet is not lost. */
static void test_suspended_caller(void)
{
    for (uint32_t every = 8; every <= 60; every++) {
        uint8_t tx[256], rx[256];
        wsh_ctrl c = ready();
        for (unsigned i = 0; i < sizeof tx; i++)
            tx[i] = (uint8_t)(i * 7u);
        m.jump_every = every;
        m.jump_us = 500000;
        CHECK(wsh_ctrl_xfer(&c, tx, rx, sizeof rx, 20000) == WSH_OK);
        for (unsigned i = 0; i < sizeof rx; i++)
            CHECK(rx[i] == (uint8_t)(tx[i] ^ FM_XOR));
    }
    wsh_ctrl c = ready();                      /* suspensions do not keep a dead controller alive */
    m.stuck = true;
    m.jump_every = 3;
    m.jump_us = 500000;
    failed_xfer(&c, WSH_E_TIMEOUT, 20000);
}

/* Leftovers of an earlier user of the block are flushed before a transfer. */
static void test_stale_state(void)
{
    uint8_t tx[8] = { 1, 2, 3, 4, 5, 6, 7, 8 }, rx[8];
    wsh_ctrl c = ready();
    m.nrx = 3;
    m.ntx = 2;
    m.reg[FM_FIF / 4] = FM_IF_UNDER;
    m.reg[FM_XIF / 4] = FM_XDONE_RX | FM_XDONE_TX;
    m.done_delay = 5;                          /* a stale flag would end it too early */
    CHECK(wsh_ctrl_xfer(&c, tx, rx, sizeof rx, 1000) == WSH_OK);
    CHECK(c.n_fifo_err == 0);                  /* the stale error flag was flushed before the transfer */
    for (unsigned i = 0; i < sizeof rx; i++)
        CHECK(rx[i] == (uint8_t)(tx[i] ^ FM_XOR));
}

static void test_completion(void)
{
    wsh_ctrl c = ready();
    m.done_delay = 20;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 32, 1000) == WSH_OK);
    CHECK(m.reg[FM_CTRL / 4] == 0);

    c = ready();                               /* the flags never latch: the byte counts end it, and it is counted */
    m.no_done = true;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 256, 2000) == WSH_OK);
    CHECK(c.n_xfer == 1 && c.n_no_done == 1 && m.reg[FM_CTRL / 4] == 0 && m.nmosi == 256);

    c = ready();                               /* one of the two bits missing: the same */
    table.if_xfer_done |= 0x40u;
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 8, 300) == WSH_OK && c.n_no_done == 1);

    c = ready();                               /* bytes that never arrive still time out, flags or not */
    m.rate = 0;
    m.reg[FM_XIF / 4] = 0;
    failed_xfer(&c, WSH_E_TIMEOUT, 300);
}

static void test_usable_cleared_after_init(void)
{
    wsh_ctrl c = ready();
    table.usable = false;
    CHECK(wsh_ctrl_cs(&c, true) == WSH_E_REGMAP);
    CHECK(wsh_ctrl_xfer(&c, NULL, NULL, 4, 100) == WSH_E_REGMAP);
    CHECK(m.nlog == 0 && m.nreads == 0);
}

int main(void)
{
    test_not_usable_writes_nothing();
    test_v1_rows();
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
    test_timeout_while_moving();
    test_suspended_caller();
    test_stale_state();
    test_completion();
    test_usable_cleared_after_init();
    test_fifo_errors();
    test_peek();
    if (failures) {
        printf("test_ctrl: %d failures\n", failures);
        return 1;
    }
    printf("test_ctrl: ok\n");
    return 0;
}
