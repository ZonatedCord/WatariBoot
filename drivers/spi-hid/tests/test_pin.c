/* SPDX-License-Identifier: MIT */
/* Host tests of spihid-pin against a fake register file in virtual time. */
#include <stdio.h>
#include <string.h>

#include <assert.h>
#include "wsh_pin.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define NREGS 1024u   /* 4 KB: pin registers and the status words at 0x800 */
#define EN_PIN 195u   /* a number from the design notes; the value is irrelevant here */
#define RDY_PIN 13u

struct fake {
    uint32_t reg[NREGS];
    uint32_t stuck;        /* bits that ignore writes */
    bool stat_w1c;         /* offsets from 0x800 are write-1-to-clear */
    uint32_t reassert;     /* status bits that pend again right after an ack */
    uint32_t n_rd, n_wr, n_stall, stall_total;
    uint32_t wr_stall_seen;/* stalls seen at the time of the last write */
    uint64_t last_rd, last_wr;
    uint32_t last_wval;
    bool oob;
    bool dead;             /* every read returns all ones */
    bool die_on_wr;        /* the block goes dead at the first write */
};

static uint32_t f_rd(void *ctx, uint64_t off)
{
    struct fake *f = ctx;
    f->n_rd++;
    f->last_rd = off;
    if (f->dead) return 0xffffffffu;
    if (off % 4 || off / 4 >= NREGS) { f->oob = true; return 0xffffffffu; }
    return f->reg[off / 4];
}

static void f_wr(void *ctx, uint64_t off, uint32_t v)
{
    struct fake *f = ctx;
    f->n_wr++;
    f->dead = f->dead || f->die_on_wr;
    f->last_wr = off;
    f->last_wval = v;
    f->wr_stall_seen = f->n_stall;
    if (off % 4 || off / 4 >= NREGS) { f->oob = true; return; }
    uint32_t old = f->reg[off / 4];
    if (f->stat_w1c && off >= 0x800)
        f->reg[off / 4] = (old & ~v) | f->reassert;
    else
        f->reg[off / 4] = (v & ~f->stuck) | (old & f->stuck);
}

static uint64_t f_now(void *ctx) { return ((struct fake *)ctx)->stall_total; }
static void f_stall(void *ctx, uint32_t us)
{
    struct fake *f = ctx;
    f->n_stall++;
    f->stall_total += us;
}

static struct fake fk;
static wsh_io io;
static const uint32_t en_pins[1] = { EN_PIN };
static const uint32_t rdy_pins[1] = { RDY_PIN };

static wsh_pinmap map(void)
{
    memset(&fk, 0, sizeof fk);
    io = (wsh_io){ &fk, f_rd, f_wr, f_now, f_stall };
    wsh_pinmap pm = {
        .allowed_pins = en_pins, .n_allowed = 1, .mode = WSH_MODE_IRQ, .usable = true, .irq_usable = true,
        .win_len = NREGS * 4, .base_off = 0, .stride = 4, .out_bit = 1, .in_bit = 2,
        .irq_mode_shift = 8, .irq_mode_mask = 0x7, .irq_off_code = 0,
        .irq_cfg_mask = 0x00073000, .irq_cfg_val = 0x1000,
        .trig_code = { 1, 2, 3, 4 }, .irq_stat_base = 0x800, .irq_group_stride = 0x40,
        .irq_group_shift = 16, .irq_group_mask = 0x7, .settle_us = 5,
    };
    return pm;
}

/* The same fake window, mapped for the ready pin. */
static wsh_pinmap rmap(void)
{
    wsh_pinmap pm = map();
    pm.allowed_pins = rdy_pins;
    return pm;
}

static bool untouched(void) { return fk.n_rd == 0 && fk.n_wr == 0; }

/* All five entry points on one pin; every one must return `want` without access. */
static void all_refuse(const wsh_pinmap *pm, uint32_t pin, wsh_err want)
{
    bool lvl = true;
    CHECK(wsh_pin_out(&io, pm, pin, true) == want);
    CHECK(wsh_pin_in(&io, pm, pin, &lvl) == want);
    CHECK(wsh_pin_irq_enable(&io, pm, pin, WSH_TRIG_LEVEL_LOW) == want);
    CHECK(wsh_pin_irq_mask(&io, pm, pin) == want);
    CHECK(wsh_pin_irq_ack(&io, pm, pin) == want);
    CHECK(lvl);
    CHECK(untouched());
}

static void test_foreign_pin(void)
{
    wsh_pinmap pm = map();
    all_refuse(&pm, RDY_PIN, WSH_E_PARAM); /* the other keyboard pin, other window */
    all_refuse(&pm, 14, WSH_E_PARAM);
    all_refuse(&pm, 0, WSH_E_PARAM);
    all_refuse(&pm, 0xffffffffu, WSH_E_PARAM);
    pm = rmap();
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
    pm = map();
    pm.n_allowed = 0;
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
    static const uint32_t both[2] = { EN_PIN, RDY_PIN };
    pm.allowed_pins = both;                /* two pins on one window */
    pm.n_allowed = 2;
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
    all_refuse(&pm, RDY_PIN, WSH_E_PARAM);
    pm = map();
    pm.allowed_pins = NULL;
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
    pm = map();
    pm.mode = (enum wsh_mode)(WSH_MODE_IRQ + 1);
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
    pm.mode = (enum wsh_mode)-1;
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);
}

static void test_null(void)
{
    wsh_pinmap pm = map();
    bool lvl;
    all_refuse(NULL, EN_PIN, WSH_E_PARAM);
    CHECK(wsh_pin_out(NULL, &pm, EN_PIN, true) == WSH_E_PARAM);
    CHECK(wsh_pin_in(&io, &pm, EN_PIN, NULL) == WSH_E_PARAM);
    wsh_io bad = io;
    bad.rd32 = NULL;
    CHECK(wsh_pin_in(&bad, &pm, EN_PIN, &lvl) == WSH_E_PARAM);
    CHECK(wsh_pin_out(&bad, &pm, EN_PIN, true) == WSH_E_PARAM);
    bad = io;
    bad.wr32 = NULL;
    CHECK(wsh_pin_out(&bad, &pm, EN_PIN, true) == WSH_E_PARAM);
    bad = io;
    bad.stall_us = NULL;
    CHECK(wsh_pin_out(&bad, &pm, EN_PIN, true) == WSH_E_PARAM);
    CHECK(untouched());
}

static void test_mode(void)
{
    for (int m = WSH_MODE_OFF; m <= WSH_MODE_IRQ; m++) {
        wsh_pinmap pm = map(), rm = rmap();
        bool lvl;
        pm.mode = rm.mode = (enum wsh_mode)m;
        if (m < WSH_MODE_PROBE) {
            CHECK(wsh_pin_in(&io, &rm, RDY_PIN, &lvl) == WSH_E_NOTREADY);
            CHECK(untouched());
        }
        if (m < WSH_MODE_POLL) {
            CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_NOTREADY);
            CHECK(untouched());
        }
        if (m < WSH_MODE_IRQ) {
            CHECK(wsh_pin_irq_enable(&io, &rm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_NOTREADY);
            CHECK(wsh_pin_irq_mask(&io, &rm, RDY_PIN) == WSH_E_NOTREADY);
            CHECK(wsh_pin_irq_ack(&io, &rm, RDY_PIN) == WSH_E_NOTREADY);
            CHECK(untouched());
        }
        if (m >= WSH_MODE_PROBE)
            CHECK(wsh_pin_in(&io, &rm, RDY_PIN, &lvl) == WSH_OK);
        if (m >= WSH_MODE_POLL)
            CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_OK);
    }
}

static void test_usable(void)
{
    wsh_pinmap pm = map(), rm = rmap();
    bool lvl;
    pm.usable = rm.usable = false;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_enable(&io, &rm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_mask(&io, &rm, RDY_PIN) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_ack(&io, &rm, RDY_PIN) == WSH_E_REGMAP);
    CHECK(untouched());
    CHECK(wsh_pin_in(&io, &rm, RDY_PIN, &lvl) == WSH_OK);  /* G1b reads are how rows get measured */
    CHECK(fk.n_rd == 1 && fk.n_wr == 0);
}

/* The interrupt rows have their own guard: measured level/output rows do not open them. */
static void test_irq_usable(void)
{
    wsh_pinmap rm = rmap();
    rm.irq_usable = false;
    CHECK(wsh_pin_irq_enable(&io, &rm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_mask(&io, &rm, RDY_PIN) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_ack(&io, &rm, RDY_PIN) == WSH_E_REGMAP);
    CHECK(untouched());
    CHECK(wsh_pin_out(&io, &rm, RDY_PIN, true) == WSH_OK);
}

static void test_out_rmw(void)
{
    wsh_pinmap pm = map();
    pm.base_off = 0x20;
    uint32_t idx = (0x20 + 4 * EN_PIN) / 4;
    pm.win_len = NREGS * 4;
    for (uint32_t i = 0; i < NREGS; i++)
        fk.reg[i] = 0xa5000000u + i;
    uint32_t before[NREGS];
    memcpy(before, fk.reg, sizeof before);

    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_OK);
    CHECK(fk.reg[idx] == (before[idx] | (1u << 1)));
    CHECK(fk.n_wr == 1 && fk.n_rd == 2);
    CHECK(fk.last_wr == 4u * idx && fk.last_rd == 4u * idx);
    CHECK(fk.n_stall == 1 && fk.stall_total == 5 && fk.wr_stall_seen == 0);
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, false) == WSH_OK);
    CHECK(fk.reg[idx] == (before[idx] & ~(1u << 1)));
    for (uint32_t i = 0; i < NREGS; i++)
        if (i != idx)
            CHECK(fk.reg[i] == before[i]);
    CHECK(!fk.oob);
}

static void test_out_cfg(void)
{
    wsh_pinmap pm = map();
    pm.out_cfg_mask = 0x30;
    pm.out_cfg_val = 0x10;
    fk.reg[EN_PIN] = 0x20;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_OK);
    CHECK(fk.reg[EN_PIN] == (0x10u | 2u));
    fk.stuck = 0x10;                       /* direction does not take */
    fk.reg[EN_PIN] = 0;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_TIMEOUT);
}

static void test_readback(void)
{
    wsh_pinmap pm = map();
    fk.stuck = 1u << 1;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_TIMEOUT);
    CHECK(fk.n_wr == 1 && fk.n_rd == 2 && fk.n_stall == 1);   /* one wait, no retry */
    pm = rmap();
    fk.stuck = 0x700;
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_HIGH) == WSH_E_TIMEOUT);
    CHECK(fk.n_wr == 1 && fk.n_stall == 1);
    pm = rmap();
    fk.stuck = 0x1000;                     /* a forced bit does not take */
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_HIGH) == WSH_E_TIMEOUT);
    pm = rmap();
    fk.reg[RDY_PIN] = 0x300;
    fk.stuck = 0x700;
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_TIMEOUT);
}

static void test_in(void)
{
    wsh_pinmap pm = rmap();
    bool lvl = false;
    fk.reg[RDY_PIN] = 1u << 2;
    CHECK(wsh_pin_in(&io, &pm, RDY_PIN, &lvl) == WSH_OK && lvl);
    fk.reg[RDY_PIN] = ~(1u << 2);
    CHECK(wsh_pin_in(&io, &pm, RDY_PIN, &lvl) == WSH_OK && !lvl);
    CHECK(fk.n_wr == 0 && fk.n_stall == 0 && fk.last_rd == 4u * RDY_PIN);
}

static void test_irq(void)
{
    wsh_pinmap pm = rmap();
    for (int t = 0; t < WSH_TRIG_COUNT; t++) {
        fk.reg[RDY_PIN] = 0xf0052706u;
        CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, (enum wsh_trig)t) == WSH_OK);
        CHECK(fk.reg[RDY_PIN] == (0xf0001006u | (pm.trig_code[t] << 8)));
    }
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_OK);
    CHECK(fk.reg[RDY_PIN] == 0xf0001006u);
    fk.reg[RDY_PIN] = 0x00052406u;
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_OK);
    CHECK(fk.reg[RDY_PIN] == 0x00052006u);

    pm = rmap();
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_COUNT) == WSH_E_PARAM);
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, (enum wsh_trig)-1) == WSH_E_PARAM);
    pm.trig_code[WSH_TRIG_EDGE_RISING] = pm.irq_off_code;   /* no code for this trigger */
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_EDGE_RISING) == WSH_E_REGMAP);
    CHECK(untouched());
}

static void test_ack(void)
{
    wsh_pinmap pm = rmap();
    for (uint32_t g = 0; g < 8; g++) {
        memset(fk.reg, 0, sizeof fk.reg);
        fk.stat_w1c = true;
        uint32_t pinreg = 0x5a000203u | (g << 16);
        uint32_t stat = (0x800u + 0x40u * g + 4u * (RDY_PIN / 32u)) / 4u;
        fk.reg[RDY_PIN] = pinreg;
        fk.reg[stat] = 0xffffffffu;
        uint32_t rd = fk.n_rd, wr = fk.n_wr, st = fk.n_stall;
        CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_OK);
        CHECK(fk.n_rd == rd + 2 && fk.n_wr == wr + 1 && fk.n_stall == st + 1);
        CHECK(fk.wr_stall_seen == st);
        CHECK(fk.last_wr == 4u * stat && fk.last_wval == 1u << (RDY_PIN % 32u));
        CHECK(fk.reg[stat] == ~(1u << (RDY_PIN % 32u)));  /* other pins still pending */
        CHECK(fk.reg[RDY_PIN] == pinreg);                 /* pin register not written */
    }
    fk.reassert = 1u << (RDY_PIN % 32u);   /* level still asserted */
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_OK);

    pm = map();                            /* pin 195: word 6, bit 3 */
    fk.reg[EN_PIN] = 2u << 16;
    CHECK(wsh_pin_irq_ack(&io, &pm, EN_PIN) == WSH_OK);
    CHECK(fk.last_wr == 0x800u + 0x80u + 24u && fk.last_wval == 1u << 3);
    CHECK(!fk.oob);
}

static void test_ack_bounds(void)
{
    wsh_pinmap pm = rmap();
    pm.win_len = 0x800 + 0x40 * 7 + 4 - 1; /* the last group's word does not fit */
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_stat_base = 0;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_stat_base = 0x802;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_stat_base = 4 * 512 - 4;        /* the last pin register */
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.base_off = 4;                       /* the pin range moves up over the status base */
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_group_stride = 0;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_group_stride = 6;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_group_shift = 32;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_group_mask = 0xffffffffu;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = map();
    pm.irq_group_stride = 24;              /* pin 195 would spill into the next group */
    CHECK(wsh_pin_irq_ack(&io, &pm, EN_PIN) == WSH_E_REGMAP);
    CHECK(untouched());

    pm = rmap();
    pm.win_len = 0x800 + 0x40 * 7 + 4;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_OK);
}

static void test_bad_rows(void)
{
    wsh_pinmap pm = rmap();
    pm.irq_mode_mask = 0;                  /* unknown field: no irq writes */
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_mode_shift = 32;
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_mode_shift = 30;                /* field runs past bit 31 */
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_off_code = 8;                   /* does not fit the field */
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    pm = rmap();
    pm.trig_code[WSH_TRIG_LEVEL_LOW] = 8;
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_cfg_val = 0x4000;               /* value outside its mask */
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    pm = rmap();
    pm.irq_cfg_mask = 0x100;               /* inside the mode field */
    pm.irq_cfg_val = 0;
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_REGMAP);
    pm = map();
    pm.out_bit = 32;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_REGMAP);
    pm = rmap();
    pm.in_bit = 32;
    bool lvl;
    CHECK(wsh_pin_in(&io, &pm, RDY_PIN, &lvl) == WSH_E_REGMAP);
    pm = map();
    pm.out_cfg_val = 0x10;                 /* value outside its mask */
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_REGMAP);
    pm = map();
    pm.out_cfg_mask = 1u << 1;             /* would override the level bit */
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_REGMAP);
    pm = map();
    pm.settle_us = WSH_PIN_SETTLE_MAX_US + 1;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_REGMAP);
    CHECK(untouched());
}

static void test_offset(void)
{
    static const uint32_t big[1] = { 0x40000001u };
    static const uint32_t max[1] = { 0xffffffffu };
    wsh_pinmap pm = map();
    pm.allowed_pins = big;                 /* 4 * pin wraps to 4 in 32 bits */
    pm.n_allowed = 1;
    all_refuse(&pm, big[0], WSH_E_REGMAP);
    pm.allowed_pins = max;
    pm.stride = 0xfffffffcu;
    pm.base_off = 0xfffffffcu;
    pm.win_len = 0xffffffffu;
    all_refuse(&pm, max[0], WSH_E_REGMAP);
    pm = rmap();
    pm.base_off = 0xfffffff0u;             /* base + 4 * 13 wraps in 32 bits */
    all_refuse(&pm, RDY_PIN, WSH_E_REGMAP);
    pm = map();
    pm.win_len = 4 * EN_PIN + 3;           /* last byte of the register is outside */
    all_refuse(&pm, EN_PIN, WSH_E_REGMAP);
    pm.win_len = 4 * EN_PIN + 4;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_OK);
    pm = map();
    pm.win_len = 0;
    all_refuse(&pm, EN_PIN, WSH_E_REGMAP);
    pm = map();
    pm.stride = 0;                         /* every pin would share one register */
    all_refuse(&pm, EN_PIN, WSH_E_REGMAP);
    pm = rmap();
    pm.stride = 6;                         /* 6 * 13 is inside the window: only alignment refuses */
    CHECK(6u * RDY_PIN + 4u <= pm.win_len);
    all_refuse(&pm, RDY_PIN, WSH_E_REGMAP);
    pm = map();
    pm.base_off = 2;
    all_refuse(&pm, EN_PIN, WSH_E_REGMAP);
}

static void test_dead_block(void)
{
    wsh_pinmap pm = map();
    fk.dead = true;                        /* unpowered: level=true would look written */
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_TIMEOUT);
    CHECK(fk.n_rd == 1 && fk.n_wr == 0);
    pm = rmap();
    fk.dead = true;
    bool lvl = false;
    CHECK(wsh_pin_in(&io, &pm, RDY_PIN, &lvl) == WSH_E_TIMEOUT && !lvl);
    CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, WSH_TRIG_LEVEL_LOW) == WSH_E_TIMEOUT);
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_TIMEOUT);
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_TIMEOUT);
    CHECK(fk.n_wr == 0 && fk.n_stall == 0);

    pm = map();                            /* dies after the write */
    fk.die_on_wr = true;
    CHECK(wsh_pin_out(&io, &pm, EN_PIN, true) == WSH_E_TIMEOUT);
    CHECK(fk.n_wr == 1);
    pm = rmap();
    fk.die_on_wr = true;
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_E_TIMEOUT);
    CHECK(fk.n_wr == 1);
}

static void test_v1_table(void)
{
    (void)map();
    wsh_pinmap pm = wsh_pinmap_v1;
    all_refuse(&pm, EN_PIN, WSH_E_PARAM);  /* template names no pin */
    CHECK(wsh_pinmap_v1.usable && !wsh_pinmap_v1.irq_usable);
    CHECK(wsh_pinmap_v1.mode == WSH_MODE_OFF);

    /* As a caller would use it: a copy with usable cleared reads and refuses writes; the interrupt rows are refused anyway. */
    pm.allowed_pins = rdy_pins;
    pm.n_allowed = 1;
    pm.win_len = NREGS * 4;
    pm.mode = WSH_MODE_IRQ;
    bool lvl;
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP && untouched());
    pm.usable = false;
    CHECK(wsh_pin_out(&io, &pm, RDY_PIN, true) == WSH_E_REGMAP);
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_E_REGMAP);
    CHECK(untouched());
    CHECK(wsh_pin_in(&io, &pm, RDY_PIN, &lvl) == WSH_OK);
}

/* The v1 rows as register values. `irq_usable` is forced here, on the fake only. */
static void test_v1_layout(void)
{
    (void)map();
    wsh_pinmap pm = wsh_pinmap_v1;
    pm.allowed_pins = rdy_pins;
    pm.n_allowed = 1;
    pm.win_len = NREGS * 4;
    pm.mode = WSH_MODE_IRQ;
    pm.irq_usable = true;
    const uint32_t other = 0x00a58f80u;    /* pull, input enable, drive, group 5, lock */
    fk.reg[RDY_PIN] = other | 0x6e;        /* mode 7, peripheral 3 */
    CHECK(wsh_pin_out(&io, &pm, RDY_PIN, true) == WSH_OK);
    CHECK(fk.reg[RDY_PIN] == (other | 0x03));
    CHECK(wsh_pin_out(&io, &pm, RDY_PIN, false) == WSH_OK);
    CHECK(fk.reg[RDY_PIN] == (other | 0x02));

    static const uint32_t code[WSH_TRIG_COUNT] = { 2, 3, 4, 5 };
    for (int tr = 0; tr < WSH_TRIG_COUNT; tr++) {
        fk.reg[RDY_PIN] = (other & ~0x200u) | 0x61;  /* group 5, mux 3, input off */
        CHECK(wsh_pin_irq_enable(&io, &pm, RDY_PIN, (enum wsh_trig)tr) == WSH_OK);
        CHECK(fk.reg[RDY_PIN] == ((other & ~0x70000u) | 0x201 | (code[tr] << 1)));
    }
    CHECK(wsh_pin_irq_mask(&io, &pm, RDY_PIN) == WSH_OK);
    CHECK(fk.reg[RDY_PIN] == ((other & ~0x70000u) | 0x201 | (7u << 1)));
    CHECK(wsh_pin_irq_ack(&io, &pm, RDY_PIN) == WSH_OK);
    CHECK(fk.last_wr == 0x800u && fk.last_wval == 1u << 13);   /* group 0 after enable */
}

static uint32_t func_rd(void *ctx, uint64_t off)
{
    return ((uint32_t *)ctx)[off / 4];
}

/* The pin function words: read only, judged by the table. */
static void test_func_read(void)
{
    static uint32_t reg[64];
    wsh_pinmap pm = wsh_pinmap_v1;
    uint32_t raw = 0;
    bool ok = true;

    assert(pm.n_func == 4 && pm.func_pins[0] == 46 && pm.func_pins[3] == 49 && pm.func_val == 1);
    memset(reg, 0, sizeof reg);
    reg[46] = 0x20; reg[47] = 0x76a23; reg[48] = 0x40; reg[49] = 0xffffffffu;
    wsh_io io = { reg, func_rd, NULL, NULL, NULL };       /* no write callback exists: nothing can be written */
    pm.win_len = sizeof reg;
    assert(wsh_pin_func_read(&io, &pm, 0, &raw, &ok) == WSH_E_NOTREADY && !ok);
    pm.mode = WSH_MODE_PROBE;
    assert(wsh_pin_func_read(&io, &pm, 0, &raw, &ok) == WSH_OK && ok && raw == 0x20);
    assert(wsh_pin_func_read(&io, &pm, 1, &raw, &ok) == WSH_OK && ok);
    assert(wsh_pin_func_read(&io, &pm, 2, &raw, &ok) == WSH_OK && !ok);       /* function 2 */
    assert(wsh_pin_func_read(&io, &pm, 3, &raw, &ok) == WSH_E_TIMEOUT && !ok && raw == 0xffffffffu);
    assert(wsh_pin_func_read(&io, &pm, 4, &raw, &ok) == WSH_E_REGMAP);
    pm.win_len = 46 * 4 + 3;
    assert(wsh_pin_func_read(&io, &pm, 0, &raw, &ok) == WSH_E_REGMAP);
}

int main(void)
{
    test_func_read();
    test_foreign_pin();
    test_null();
    test_mode();
    test_usable();
    test_irq_usable();
    test_out_rmw();
    test_out_cfg();
    test_readback();
    test_in();
    test_irq();
    test_ack();
    test_ack_bounds();
    test_bad_rows();
    test_offset();
    test_dead_block();
    test_v1_table();
    test_v1_layout();
    if (failures) {
        printf("test_pin: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_pin: ok\n");
    return 0;
}
