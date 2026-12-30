/* SPDX-License-Identifier: MIT */
/*
 * Host model of the controller the engine assumes: two byte FIFOs, a loopback device,
 * virtual time, a write log. Offsets and bits below are arbitrary test values, NOT
 * hardware facts [hypothesis: the behaviour is H-1/H-11 of DESIGN-STATUS.md].
 */
#ifndef WSH_FIFO_MODEL_H
#define WSH_FIFO_MODEL_H

#include <assert.h>
#include <string.h>

#include "wsh_ctrl.h"

#define FM_LOG_MAX   8192
#define FM_BYTES_MAX 2048
#define FM_DEPTH_MAX 32
#define FM_XOR       0xa5u  /* the device answers each byte xor this */

/* Model registers: deliberately unusual offsets, so a literal in the library shows up. */
enum {
    FM_CTRL = 0x104, FM_CFG = 0x118, FM_PIN = 0x12c, FM_TX = 0x140, FM_RX = 0x154,
    FM_CLKDIV = 0x168, FM_RXCNT = 0x17c, FM_TXCNT = 0x190, FM_STAT = 0x1a4,
    FM_XIE = 0x1b8, FM_XIF = 0x1cc, FM_FIE = 0x1e0, FM_FIF = 0x1f4,
    FM_SHIFT = 0x208, FM_PINCFG = 0x21c, FM_DPRE = 0x230, FM_DPOST = 0x244,
    FM_WINDOW = 0x400,
};
#define FM_RUN      0x00000010u
#define FM_RST_TX   0x00000200u
#define FM_RST_RX   0x00000400u
#define FM_MODE     0x00000060u
#define FM_CFG_VAL  0x00000021u  /* mode field (FM_MODE) = 0x20, one other bit */
#define FM_PIN_CS   0x00000008u
#define FM_IF_UNDER 0x00000002u  /* fifo_if: RX underrun */
#define FM_IF_OVER  0x00000004u  /* fifo_if: TX overflow */
#define FM_XDONE_RX 0x00000010u  /* xfer_if: RXCNT words received */
#define FM_XDONE_TX 0x00000020u  /* xfer_if: TXCNT words sent */
#define FM_SH_CLR   0x00f00000u
#define FM_SH_SET   0x00300000u
#define FM_PC_CLR   0x00000100u
#define FM_PC_SET   0x00000002u

static inline wsh_regmap fm_table(void)
{
    wsh_regmap r = {
        .name = "model", .usable = true, .window_len = FM_WINDOW,
        .ctrl = FM_CTRL, .cfg = FM_CFG, .pin = FM_PIN, .tx = FM_TX, .rx = FM_RX,
        .clkdiv = FM_CLKDIV, .rx_cnt = FM_RXCNT, .tx_cnt = FM_TXCNT, .fifo_stat = FM_STAT,
        .xfer_ie = FM_XIE, .xfer_if = FM_XIF, .fifo_ie = FM_FIE, .fifo_if = FM_FIF,
        .shift_cfg = FM_SHIFT, .pin_cfg = FM_PINCFG, .dly_pre = FM_DPRE, .dly_post = FM_DPOST,
        .ctrl_run = FM_RUN, .ctrl_rst_tx = FM_RST_TX, .ctrl_rst_rx = FM_RST_RX,
        .cfg_value = FM_CFG_VAL, .cfg_mode_mask = FM_MODE,
        .shift_clear = FM_SH_CLR, .shift_set = FM_SH_SET,
        .pincfg_clear = FM_PC_CLR, .pincfg_set = FM_PC_SET,
        .pin_cs = FM_PIN_CS, .cs_active_low = true,
        .stat_tx_shift = 0, .stat_tx_mask = 0xff, .stat_rx_shift = 8, .stat_rx_mask = 0xff,
        .if_rx_underrun = FM_IF_UNDER, .if_tx_overflow = FM_IF_OVER,
        .if_xfer_done = FM_XDONE_RX | FM_XDONE_TX,
        .fifo_depth = 16, .clkdiv_min = 1, .clkdiv_max = 0x7ff, .tx_idle = 0x5a,
        .pop_regs = { FM_RX, WSH_REG_UNKNOWN },
    };
    return r;
}

typedef struct fm {
    uint32_t reg[FM_WINDOW / 4];
    uint8_t  txf[FM_DEPTH_MAX], rxf[FM_DEPTH_MAX];
    uint32_t depth, ntx, nrx;
    uint64_t now;

    struct { uint32_t off, v; } log[FM_LOG_MAX];
    uint32_t nlog, nreads, rx_reads, violations;
    uint8_t  mosi[FM_BYTES_MAX];
    uint32_t nmosi;

    /* options */
    uint32_t rate;            /* bytes shifted per status read */
    bool     stuck;           /* nothing is ever shifted */
    bool     stuck_clock;     /* now_us never moves */
    bool     mode_bits_stuck; /* cfg mode bits cannot be cleared */
    uint32_t fault_after;     /* once this many bytes were shifted ... */
    uint32_t fault_flags;     /* ... raise these fifo_if bits */
    int      force_rx_level;  /* < 0: real level */
    int      force_tx_level;
    bool     shifter;         /* one byte can sit between the two FIFOs */
    bool     holding;
    uint8_t  held;
    bool     bursty;          /* status reads alternate: 1 byte shifted, then many */
    uint32_t polls;
    uint32_t shifted;         /* words since the last FIFO reset */
    bool     done_flagged;    /* completion was raised since the last FIFO reset */
    bool     no_done;         /* completion is never raised */
    uint32_t done_delay;      /* status reads between the last word and completion */
    uint32_t done_wait;
    uint32_t clock_step;      /* virtual time that passes at each status read */
    uint32_t jump_every, jump_us, now_calls;  /* the caller is suspended: every n-th clock read finds jump_us gone by */
} fm;

static inline void fm_reset(fm *m)
{
    memset(m, 0, sizeof *m);
    m->depth = 16;
    m->rate = 3;
    m->force_rx_level = -1;
    m->force_tx_level = -1;
    m->reg[FM_CFG / 4] = FM_MODE | 0x1000u;   /* as found: other mode plus a foreign bit */
    m->reg[FM_SHIFT / 4] = 0x00c00005u;       /* junk, some of it in the cleared field */
    m->reg[FM_PINCFG / 4] = 0x00000101u;
    m->reg[FM_DPRE / 4] = m->reg[FM_DPOST / 4] = 0x55u;
    m->reg[FM_PIN / 4] = 0x80u;               /* foreign bit; CS low = asserted */
    m->reg[FM_XIE / 4] = 0xffu;
    m->reg[FM_FIE / 4] = 0xffu;
}

static inline void fm_shift(fm *m)
{
    if (m->stuck || !(m->reg[FM_CTRL / 4] & FM_RUN))
        return;
    uint32_t rate = m->rate;
    if (m->bursty)
        rate = (m->polls++ & 1) ? 2 * FM_DEPTH_MAX : 1;
    for (uint32_t i = 0; i < rate && (m->ntx || m->holding); i++) {
        if (m->shifted >= m->reg[FM_TXCNT / 4] || m->shifted >= m->reg[FM_RXCNT / 4])
            break;
        if (!m->shifter && m->ntx) {
            m->held = m->txf[0];
            memmove(m->txf, m->txf + 1, --m->ntx);
            m->holding = true;
        }
        if (m->holding) {
            assert(m->nmosi < FM_BYTES_MAX);
            m->mosi[m->nmosi++] = m->held;
            m->shifted++;
            if (m->nrx < m->depth)     /* a full RX FIFO loses the byte, silently */
                m->rxf[m->nrx++] = (uint8_t)(m->held ^ FM_XOR);
            m->holding = false;
        }
        if (m->shifter && m->ntx) {
            m->held = m->txf[0];
            memmove(m->txf, m->txf + 1, --m->ntx);
            m->holding = true;
        }
    }
    if (!m->no_done && !m->done_flagged && m->shifted && m->shifted >= m->reg[FM_TXCNT / 4] &&
        m->shifted >= m->reg[FM_RXCNT / 4] && m->done_wait++ >= m->done_delay) {
        m->reg[FM_XIF / 4] |= FM_XDONE_RX | FM_XDONE_TX;
        m->done_flagged = true;
    }
    if (m->fault_flags && m->nmosi >= m->fault_after) {
        m->reg[FM_FIF / 4] |= m->fault_flags;
        m->fault_flags = 0;
    }
}

static inline uint32_t fm_rd32(void *ctx, uint64_t off)
{
    fm *m = ctx;
    assert(off < FM_WINDOW && (off & 3) == 0);
    m->nreads++;
    if (off == FM_RX) {
        m->rx_reads++;
        if (!m->nrx) {
            m->violations++;
            m->reg[FM_FIF / 4] |= FM_IF_UNDER;
            return 0;
        }
        uint8_t b = m->rxf[0];
        memmove(m->rxf, m->rxf + 1, --m->nrx);
        return b;
    }
    if (off == FM_STAT) {
        if (!m->stuck_clock)
            m->now += m->clock_step;
        fm_shift(m);
        uint32_t t = m->force_tx_level >= 0 ? (uint32_t)m->force_tx_level : m->ntx;
        uint32_t r = m->force_rx_level >= 0 ? (uint32_t)m->force_rx_level : m->nrx;
        return t | (r << 8);
    }
    return m->reg[off / 4];
}

static inline void fm_wr32(void *ctx, uint64_t off, uint32_t v)
{
    fm *m = ctx;
    assert(off < FM_WINDOW && (off & 3) == 0);
    assert(m->nlog < FM_LOG_MAX);
    m->log[m->nlog].off = (uint32_t)off;
    m->log[m->nlog].v = v;
    m->nlog++;
    switch (off) {
    case FM_TX:
        if (m->ntx == m->depth) {
            m->violations++;
            m->reg[FM_FIF / 4] |= FM_IF_OVER;
        } else
            m->txf[m->ntx++] = (uint8_t)v;
        return;
    case FM_CTRL:
        if (v & FM_RST_TX) {
            m->ntx = 0;
            m->holding = false;
        }
        if (v & FM_RST_RX)
            m->nrx = 0;
        if (v & (FM_RST_TX | FM_RST_RX)) {
            m->shifted = m->done_wait = 0;
            m->done_flagged = false;
        }
        v &= ~(FM_RST_TX | FM_RST_RX);
        break;
    case FM_CFG:
        if (m->mode_bits_stuck)
            v |= 0x40u;
        break;
    case FM_FIF:
    case FM_XIF:
        m->reg[off / 4] &= ~v;
        return;
    default:
        break;
    }
    m->reg[off / 4] = v;
}

static inline uint64_t fm_now(void *ctx)
{
    fm *m = ctx;

    if (m->jump_every && ++m->now_calls % m->jump_every == 0)
        m->now += m->jump_us;
    return m->now;
}

static inline void fm_stall(void *ctx, uint32_t us)
{
    fm *m = ctx;
    if (!m->stuck_clock)
        m->now += us;
}

static inline wsh_io fm_io(fm *m)
{
    wsh_io io = { m, fm_rd32, fm_wr32, fm_now, fm_stall };
    return io;
}

static inline uint32_t fm_writes_to(const fm *m, uint32_t off)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < m->nlog; i++)
        n += m->log[i].off == off;
    return n;
}

#endif
