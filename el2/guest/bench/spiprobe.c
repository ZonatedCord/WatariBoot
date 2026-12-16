// SPDX-License-Identifier: MIT
//
// spiprobe.c: the SPI keyboard probe of the M1-like bench, part 4 (TASKS K-9, TEST-STRATEGY S4-S8): a bare EL2 program, no layer and none
// of the project's SPI keyboard libraries or EDK2 drivers. It talks to the QEMU model of patch 0012 (machine option wm1-spi=on) the way
// a minimal driver does and prints one line per fact on the S5L UART:
//   SPIPROBE: OBS <name>=<value>     an observation (judged per variant by tools/m1bench/run-spi-kbd.sh, cases self-*)
//   SPIPROBE: CHECK <name> ok|FAIL   a check against the ASSUMED behaviour of the ledger (HF-64 to HF-78 defaults)
// It is written from the public facts of the ledger rows (Asahi Linux spi-apple.c, pinctrl-apple-gpio.c, spi-hid-apple-core.c, the DTS)
// and never reads the project's SPI keyboard code. It never runs on the real machine: it needs the model's addresses and behaviour.

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define UART        0x235200000UL
#define AIC         0x23b100000UL
#define WDT         0x23d2b0000UL
#define SPI         0x23510c000UL
#define PIN_AP      0x23c100000UL
#define PIN_NUB     0x23d1f0000UL

#define R_CTRL      0x000
#define R_CFG       0x004
#define R_PIN       0x00c
#define R_TXDATA    0x010
#define R_RXDATA    0x020
#define R_CLKDIV    0x030
#define R_RXCNT     0x034
#define R_TXCNT     0x04c
#define R_FIFOSTAT  0x10c
#define R_IE_XFER   0x130
#define R_IF_XFER   0x134
#define R_IE_FIFO   0x138
#define R_IF_FIFO   0x13c
#define R_SHIFTCFG  0x150

static inline u32 rd(u64 a) { return *(volatile u32 *)a; }
static inline void wr(u64 a, u32 v) { *(volatile u32 *)a = v; }

void *memset(void *p, int c, unsigned long n)
{
    volatile u8 *q = p;
    while (n--) {
        *q++ = (u8)c;
    }
    return p;
}

void *memcpy(void *d, const void *s, unsigned long n)
{
    volatile u8 *q = d;
    const u8 *r = s;
    while (n--) {
        *q++ = *r++;
    }
    return d;
}

static void putc_(char c)
{
    while (!(rd(UART + 0x10) & 2)) {
    }
    *(volatile u8 *)(UART + 0x20) = (u8)c;
}

static void puts_(const char *s)
{
    while (*s) {
        putc_(*s++);
    }
}

static void puthex(u64 v, int digits)
{
    for (int i = (digits - 1) * 4; i >= 0; i -= 4) {
        putc_("0123456789abcdef"[(v >> i) & 0xf]);
    }
}

static void obs_hex(const char *k, u64 v, int digits)
{
    puts_("SPIPROBE: OBS ");
    puts_(k);
    putc_('=');
    puthex(v, digits);
    putc_('\n');
}

static void obs_str(const char *k, const char *v)
{
    puts_("SPIPROBE: OBS ");
    puts_(k);
    putc_('=');
    puts_(v);
    putc_('\n');
}

static int n_fail, n_ok;

static void check(const char *name, int ok)
{
    puts_("SPIPROBE: CHECK ");
    puts_(name);
    puts_(ok ? " ok\n" : " FAIL\n");
    if (ok) {
        n_ok++;
    } else {
        n_fail++;
    }
}

static void finish(void)
{
    puts_("SPIPROBE: done ok=");
    puthex(n_ok, 2);
    puts_(" fail=");
    puthex(n_fail, 2);
    putc_('\n');
    wr(WDT + 0x14, 0);
    wr(WDT + 0x1c, 4);
    for (;;) {
        __asm__ volatile("wfe");
    }
}

void sync_abort(u64 esr, u64 elr)
{
    puts_("SPIPROBE: ABORT esr=");
    puthex(esr, 16);
    puts_(" elr=");
    puthex(elr, 16);
    putc_('\n');
    finish();
}

static inline u64 cnt(void)
{
    u64 v;

    __asm__ volatile("isb\n mrs %0, cntvct_el0" : "=r"(v));
    return v;
}

static void delay_us(u64 us)
{
    u64 t = cnt() + us * 24;                       /* CNTFRQ 24 MHz (HF-10) */

    while (cnt() < t) {
    }
}

static u16 crc16(const u8 *p, u32 n)               /* the Linux crc16: poly 0xa001 reflected, init 0 (HF-75 assumed) */
{
    u16 crc = 0;

    while (n--) {
        crc ^= *p++;
        for (int b = 0; b < 8; b++) {
            crc = (crc & 1) ? (crc >> 1) ^ 0xa001 : crc >> 1;
        }
    }
    return crc;
}

static int aic_level(unsigned irq)
{
    return (rd(AIC + 0x4200 + 4 * (irq / 32)) >> (irq % 32)) & 1;
}

// ---- the pins (HF-70, HF-72, HF-73)
static void enable_pin(int level) { wr(PIN_AP + 4 * 195, level ? 3 : 2); }          /* MODE = output, DATA */
static int ready_level(void) { return rd(PIN_NUB + 4 * 13) & 1; }

// ---- the controller (HF-64 to HF-69)
static u32 rx_words[2];

/* One transfer: ntx words out, nrx words in, within the CS assertion the caller manages. 0 = ok, -1 = timeout (200 ms of virtual time). */
static int xfer(const u8 *tx, u8 *rx, u32 ntx, u32 nrx)
{
    u32 txi = 0, rxi = 0, need = (ntx ? 2 : 0) | (nrx ? 1 : 0);
    u64 deadline;

    wr(SPI + R_CTRL, 0xc);                         /* TX and RX FIFO reset */
    wr(SPI + R_IF_XFER, ~0u);
    wr(SPI + R_IF_FIFO, ~0u);
    wr(SPI + R_TXCNT, ntx);
    wr(SPI + R_RXCNT, nrx);
    while (txi < ntx && ((rd(SPI + R_FIFOSTAT) >> 8) & 0xff) < 16) {
        wr(SPI + R_TXDATA, tx[txi++]);
    }
    wr(SPI + R_CTRL, 1);
    deadline = cnt() + 200000ULL * 24;
    for (;;) {
        u32 fs = rd(SPI + R_FIFOSTAT);

        while (txi < ntx && ((fs >> 8) & 0xff) < 16) {
            wr(SPI + R_TXDATA, tx[txi++]);
            fs = rd(SPI + R_FIFOSTAT);
        }
        for (u32 lvl = fs >> 24; lvl && rxi < nrx; lvl--) {
            u32 w = rd(SPI + R_RXDATA);

            if (rxi < 2) {
                rx_words[rxi] = w;
            }
            rx[rxi++] = (u8)w;
        }
        if (txi == ntx && rxi == nrx && (rd(SPI + R_IF_XFER) & need) == need) {
            break;
        }
        if (cnt() > deadline) {
            wr(SPI + R_CTRL, 0);
            return -1;
        }
    }
    wr(SPI + R_CTRL, 0);
    return 0;
}

static void cs(int asserted) { wr(SPI + R_PIN, asserted ? 0 : 2); }

/* Read one 256-byte packet obeying the DTS times (setup 65 us, hold 65 us, inactive 250 us). */
static int read_packet(u8 *pkt)
{
    int r;

    delay_us(300);
    cs(1);
    delay_us(70);
    r = xfer(0, pkt, 0, 256);
    delay_us(70);
    cs(0);
    return r;
}

static u8 txp[256], rxp[256], rep[256];

/* One write packet with the status read in the same CS assertion (the Linux message layout); returns the 4 status bytes in st. */
static int write_msg(u8 u0, u8 u1, u8 u2, u8 id, u8 *st)
{
    u8 m[10];
    u16 c;
    int r;

    for (int i = 0; i < 256; i++) {
        txp[i] = 0;
    }
    m[0] = u0; m[1] = u1; m[2] = u2; m[3] = id; m[4] = 0; m[5] = 0; m[6] = 0; m[7] = 0;     /* rsplen 0, length 0 */
    c = crc16(m, 8);
    m[8] = (u8)c;
    m[9] = (u8)(c >> 8);
    txp[0] = 0x40;
    txp[1] = 0xd0;
    txp[6] = 10;
    for (int i = 0; i < 10; i++) {
        txp[8 + i] = m[i];
    }
    c = crc16(txp, 254);
    txp[254] = (u8)c;
    txp[255] = (u8)(c >> 8);
    delay_us(300);
    cs(1);
    delay_us(70);
    r = xfer(txp, 0, 256, 0);
    delay_us(210);                                 /* 200 us between the write packet and the status read */
    if (!r) {
        r = xfer(0, st, 0, 4);
    }
    delay_us(70);
    cs(0);
    return r;
}

static int wait_ready(int want_asserted_low, u64 timeout_us)
{
    u64 deadline = cnt() + timeout_us * 24;

    for (;;) {
        int lvl = ready_level();

        if ((want_asserted_low && lvl == 0) || (!want_asserted_low && lvl == 1)) {
            return 1;
        }
        if (cnt() > deadline) {
            return 0;
        }
    }
}

static int pkt_crc_ok(const u8 *p)
{
    return crc16(p, 254) == (u16)(p[254] | (p[255] << 8));
}

void probe_main(void)
{
    u8 st[4] = { 0, 0, 0, 0 };
    int idle, got;

    puts_("SPIPROBE: start\n");
    // ---- controller basics without a device
    wr(SPI + R_CLKDIV, 15);
    wr(SPI + R_SHIFTCFG, 8u << 16);
    wr(SPI + R_PIN, 2);
    wr(SPI + R_CTRL, 0xc);
    obs_hex("fifostat-reset", rd(SPI + R_FIFOSTAT), 8);
    check("fifostat-reset-rxempty", (rd(SPI + R_FIFOSTAT) & (1u << 20)) != 0);
    {   // FIFO depth and TX overflow (CTRL not running: the words stay in the FIFO)
        int depth = 0;

        while (!(rd(SPI + R_FIFOSTAT) & (1u << 4)) && depth < 64) {
            wr(SPI + R_TXDATA, 0x55);
            depth++;
        }
        obs_hex("depth", depth, 2);
        check("depth-16", depth == 16);
        wr(SPI + R_TXDATA, 0xaa);
        obs_hex("overflow", (rd(SPI + R_IF_FIFO) >> 17) & 1, 1);
        check("overflow-sticky", ((rd(SPI + R_IF_FIFO) >> 17) & 1) == 1);
        wr(SPI + R_IF_FIFO, 1u << 17);
        check("overflow-w1c", ((rd(SPI + R_IF_FIFO) >> 17) & 1) == 0);
        wr(SPI + R_CTRL, 0xc);
    }
    {   // read of an empty RX FIFO
        (void)rd(SPI + R_RXDATA);
        obs_hex("rxunderrun", (rd(SPI + R_IF_FIFO) >> 16) & 1, 1);
        check("rxunderrun-sticky", ((rd(SPI + R_IF_FIFO) >> 16) & 1) == 1);
        wr(SPI + R_IF_FIFO, 1u << 16);
        check("rxunderrun-w1c", ((rd(SPI + R_IF_FIFO) >> 16) & 1) == 0);
    }
    // ---- pins before the device is powered
    idle = ready_level();
    obs_hex("ready-idle", idle, 1);
    check("ready-idle-high", idle == 1);
    obs_hex("enable-idle", rd(PIN_AP + 4 * 195) & 1, 1);
    // ---- the power-on sequence of the Linux driver (high 5 ms, low 5 ms, high 50 ms) and the boot packet
    enable_pin(1);
    delay_us(5000);
    enable_pin(0);
    delay_us(5000);
    enable_pin(1);
    wr(PIN_NUB + 4 * 13, (3u << 1));               /* pin 13: input, interrupt on low level, group 0 */
    delay_us(50000);
    got = wait_ready(1, 300000);
    obs_hex("boot-ready", got, 1);
    check("boot-ready", got);
    obs_hex("ready-level-boot", ready_level(), 1);
    obs_hex("pin-irq-status", rd(PIN_NUB + 0x800) & 0xffff, 4);
    obs_hex("aic330", aic_level(330), 1);          /* pinctrl_nub group 0 line while the ready pin is low */
    check("pin-group-line", got ? (aic_level(330) == 1 && (rd(PIN_NUB + 0x800) & (1u << 13))) : 1);
    if (got) {
        int r = read_packet(rxp);

        check("boot-xfer", r == 0);
        obs_hex("rxpop", rx_words[0] != rx_words[1], 1);
        check("rxpop", rx_words[0] != rx_words[1]);
        obs_str("boot-crc", pkt_crc_ok(rxp) ? "ok" : "bad");
        check("boot-crc", pkt_crc_ok(rxp));
        obs_hex("boot-len", rxp[6] | (rxp[7] << 8), 4);
        obs_hex("boot-payload", ((u32)rxp[8] << 24) | (rxp[9] << 16) | (rxp[10] << 8) | rxp[11], 8);
        check("boot-payload", rxp[6] == 4 && rxp[8] == 0xa0 && rxp[9] == 0x80 && rxp[10] == 0 && rxp[11] == 0);
        obs_hex("ready-after-read", ready_level(), 1);
        check("ready-drops", ready_level() == 1);
        obs_hex("aic330-after", aic_level(330), 1);
    }
    wr(PIN_NUB + 4 * 13, 0);                       /* mode 0 again */
    // ---- a request: device info, with the status word
    {
        int r = write_msg(0x20, 0x01, 0xd0, 0, st);

        check("write-xfer", r == 0);
        obs_hex("status", ((u32)st[0] << 24) | (st[1] << 16) | (st[2] << 8) | st[3], 8);
        check("status-word", st[0] == 0xac && st[1] == 0x27 && st[2] == 0x68 && st[3] == 0xd5);
        got = wait_ready(1, 100000);
        obs_hex("reply-ready", got, 1);
        check("reply-ready", got);
        if (got) {
            read_packet(rep);
            check("reply-crc", pkt_crc_ok(rep));
            obs_hex("reply-type", ((u32)rep[0] << 24) | (rep[1] << 16) | (rep[8] << 8) | rep[9], 8);
            check("reply-type", rep[0] == 0x40 && rep[1] == 0xd0 && rep[8] == 0x20 && rep[9] == 0x01 && rep[10] == 0xd0);
            obs_hex("reply-numdev", rep[8 + 8 + 4] | (rep[8 + 8 + 5] << 8), 2);
            check("reply-msg-crc", crc16(rep + 8, 8 + (rep[8 + 6] | (rep[8 + 7] << 8))) ==
                  (u16)(rep[8 + 8 + (rep[8 + 6] | (rep[8 + 7] << 8))] | (rep[8 + 9 + (rep[8 + 6] | (rep[8 + 7] << 8))] << 8)));
        }
    }
    // ---- the SPI3 line at the AIC (HF-64): an interrupt-enabled transfer
    {
        u8 b[4];

        delay_us(300);
        cs(1);
        delay_us(70);
        wr(SPI + R_IE_XFER, 3);
        xfer(0, b, 0, 4);
        obs_hex("aic617-on", aic_level(617), 1);
        check("aic617-on", aic_level(617) == 1);
        wr(SPI + R_IE_XFER, 0);
        obs_hex("aic617-off", aic_level(617), 1);
        check("aic617-off", aic_level(617) == 0);
        delay_us(70);
        cs(0);
    }
    // ---- typing: the rest of discovery, then the phrase
    for (u8 i = 1; i <= 2; i++) {
        if (write_msg(0x20, 0x10, i, i, st) == 0 && wait_ready(1, 100000)) {
            read_packet(rep);
            if (i == 1) {
                obs_hex("kbd-desc-len", (rep[8 + 6] | (rep[8 + 7] << 8)), 4);
            }
        }
    }
    {
        char text[40];
        int n = 0;

        while (n < 36 && wait_ready(1, 150000)) {
            u32 plen;

            read_packet(rep);
            plen = rep[8 + 6] | (rep[8 + 7] << 8);
            if (rep[0] == 0x20 && rep[1] == 1 && plen >= 8 && pkt_crc_ok(rep)) {
                u8 usage = rep[8 + 8 + plen - 6];      /* the first of the six key bytes, the last bytes of the report */

                if (usage >= 4 && usage <= 0x1d) {
                    text[n++] = 'a' + (usage - 4);
                } else if (usage == 0x2c) {
                    text[n++] = ' ';
                } else if (usage == 0x29) {
                    break;
                }
            }
        }
        text[n] = 0;
        puts_("SPIPROBE: OBS typed=");
        puts_(text);
        putc_('\n');
        check("typed", n == 11 && text[0] == 'w' && text[10] == 't');
    }
    // ---- chip select violations: a read that sets up and releases too quickly (HF-69)
    {
        u8 b[8];

        cs(1);
        xfer(0, b, 0, 8);                          /* no setup delay at all */
        cs(0);
        cs(1);                                     /* CS inactive for no time */
        cs(0);
        obs_hex("viol-byte0", b[0], 2);
    }
    puts_("SPIPROBE: probe end\n");
    finish();
}
