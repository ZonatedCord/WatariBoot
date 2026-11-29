// SPDX-License-Identifier: MIT
//
// usbprobe.c: the USB probe of the M1-like bench, part 3 (TASKS P3-3; checks U4 to U8, B10, B11 of
// docs/design/watari-usb/TEST-STRATEGY.md section 3). A bare EL2 program, no layer, no USB driver of the project: it is
// written only from the ledger rows HF-30 to HF-35 and HF-42 to HF-56 and from the public xHCI register layout, so that it
// can run against the QEMU model of patch 0010 (machine option wm1-usb=on) without reading any consumer code.
//
// It does what a minimal host driver does and prints one line per fact on the S5L UART ("WM1-USB ..."), judged by
// tools/m1bench/checks.py (judge_usb). Two builds (build-usbprobe.sh):
//   bypass     (default)   read the DARTs, decide a verdict, set bypass when allowed, init the DWC3 host, send one xHCI NOOP
//                          command with the buffer in RAM above 4 GiB (RAM starts at 0x8_0000_0000: no RAM below 4 GiB);
//   translate  (-DWM1_PROBE_TRANSLATE)  build 3-level tables in the bench's simplified format (HF-34), switch both DARTs
//                          to translate, send the NOOP with the buffer at an IOVA below 4 GiB, then one NOOP whose ring is
//                          at an unmapped IOVA (a DART fault is expected).
// The probe never runs on the real machine: it needs the model's addresses and its register values.
//
// The program is untested until the bench's window W3 (nothing ran QEMU when it was written); it compiles.

typedef unsigned long u64;
typedef unsigned int u32;
typedef unsigned char u8;

#define UART        0x235200000UL
#define AIC         0x23b100000UL
#define WDT         0x23d2b0000UL
#define DWC3        0x382280000UL
#define DART0       0x382f00000UL
#define DART1       0x382f80000UL
#define RAM         0x800000000UL
#define BUF_PA      (RAM + 0x1000000UL)         /* 16 KB DMA buffer, 16 KB aligned */
#define L2_PA       (RAM + 0x2000000UL)
#define L3_PA       (RAM + 0x2004000UL)
#define BUF_IOVA    0x10000000UL                /* below 4 GiB: L2 index 8, L3 index 0 */
#define UNMAPPED    0x18000000UL                /* L2 index 12: never mapped */

static inline u32 rd(u64 a) { return *(volatile u32 *)a; }
static inline void wr(u64 a, u32 v) { *(volatile u32 *)a = v; }
static inline void wr64(u64 a, u64 v) { wr(a, (u32)v); wr(a + 4, (u32)(v >> 32)); }

void *memset(void *p, int c, unsigned long n)
{
    volatile u8 *q = p;
    while (n--) {
        *q++ = (u8)c;
    }
    return p;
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

static void puthex(u64 v)
{
    puts_("0x");
    for (int i = 60; i >= 0; i -= 4) {
        putc_("0123456789abcdef"[(v >> i) & 0xf]);
    }
}

static void kv(const char *k, u64 v)
{
    putc_(' ');
    puts_(k);
    putc_('=');
    puthex(v);
}

static void line(const char *s)
{
    puts_("WM1-USB ");
    puts_(s);
    putc_('\n');
}

// ---- end of run: watchdog reset (the same hypothesis about the register layout as conform.S), wfe fallback
static void finish(void)
{
    line("END");
    wr(WDT + 0x14, 0);
    wr(WDT + 0x1c, 4);
    for (;;) {
        __asm__ volatile("wfe");
    }
}

void sync_abort(u64 esr, u64 elr)
{
    puts_("WM1-USB ABORT");
    kv("esr", esr);
    kv("elr", elr);
    putc_('\n');
    finish();
}

static int aic_level(unsigned irq)
{
    return (rd(AIC + 0x4200 + 4 * (irq / 32)) >> (irq % 32)) & 1;      // HW_STATE: level of the input line
}

// ---- DART (HF-43)
static u64 dart_base(unsigned inst) { return inst ? DART1 : DART0; }

static const char *dart_verdict(unsigned inst)
{
    u64 b = dart_base(inst);
    u32 err = rd(b + 0x40), cfg = rd(b + 0x60), p2 = rd(b + 0x04), en = rd(b + 0xfc);
    int all = en != 0;

    if (err & 0x80000000u) {
        return "ErrorPending";
    }
    if (!(p2 & 1)) {
        return "NoBypassSupport";
    }
    for (int s = 0; s < 16; s++) {
        if ((en >> s) & 1) {
            if (!(rd(b + 0x100 + 4 * s) & 0x100)) {
                all = 0;
            }
        }
    }
    if (all) {
        return "AlreadyBypass";
    }
    if (cfg & 0x8000) {
        return "LockedTranslating";
    }
    return "CanSetBypass";
}

__attribute__((unused)) static int streq(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static int wait_bit(u64 a, u32 mask, u32 want);

// HF-46: after a change of TCR or TTBR a driver invalidates the stream's TLB and waits for BUSY (bit 2) to clear.
static int dart_invalidate(unsigned inst)
{
    u64 b = dart_base(inst);
    int ok;

    wr(b + 0x20, 1u << 20);                                     // STREAM_COMMAND: INVALIDATE
    puts_("WM1-USB invalidate dart");
    putc_(inst ? '1' : '0');
    ok = wait_bit(b + 0x20, 1u << 2, 0);
    puts_(ok ? " ok\n" : " timeout\n");
    return ok;
}

static void dart_dump(const char *tag, unsigned inst)
{
    u64 b = dart_base(inst);

    puts_("WM1-USB ");
    puts_(tag);
    putc_(inst ? '1' : '0');
    kv("params1", rd(b + 0x00));
    kv("params2", rd(b + 0x04));
    kv("config", rd(b + 0x60));
    kv("streams", rd(b + 0xfc));
    kv("tcr0", rd(b + 0x100));
    kv("tcr1", rd(b + 0x104));
    kv("ttbr0", rd(b + 0x200));
    kv("error", rd(b + 0x40));
    kv("erroraddr", rd(b + 0x50) | ((u64)rd(b + 0x54) << 32));
    putc_('\n');
}

// ---- DWC3 and xHCI (HF-48 to HF-56)
static u64 op, rt, db;

static int wait_bit(u64 a, u32 mask, u32 want)
{
    for (unsigned i = 0; i < 20000; i++) {
        if ((rd(a) & mask) == want) {
            return 1;
        }
    }
    return 0;
}

// Returns NULL on success, else the panel string of the failure (watari-usb U5).
static const char *host_init(void)
{
    u32 id = rd(DWC3 + 0xc120), gctl, caps, hcc;
    u32 usbcmd;

    if ((id >> 16) != 0x5533 && (id >> 16) != 0x3331) {
        return "unsupported";
    }
    gctl = rd(DWC3 + 0xc110);
    wr(DWC3 + 0xc110, gctl | (1u << 11));                       // CORESOFTRESET
    if (!wait_bit(DWC3 + 0xc110, 1u << 11, 0)) {
        return "timeout dwc3-reset";
    }
    gctl = (rd(DWC3 + 0xc110) & ~(3u << 12)) | (1u << 12);      // PRTCAPDIR = host
    wr(DWC3 + 0xc110, gctl);
    caps = rd(DWC3 + 0x00);
    op = DWC3 + (caps & 0xff);
    hcc = rd(DWC3 + 0x10);
    rt = DWC3 + rd(DWC3 + 0x18);
    db = DWC3 + rd(DWC3 + 0x14);
    puts_("WM1-USB xhci");
    kv("caplength", caps & 0xff);
    kv("hciversion", caps >> 16);
    kv("hccparams1", hcc);
    kv("ac64", hcc & 1);
    putc_('\n');
    usbcmd = rd(op);
    wr(op, usbcmd & ~1u);                                       // stop: R/S = 0
    if (!wait_bit(op + 4, 1u, 1u)) {                            // HCH
        return "timeout xhci-halt";
    }
    wr(op, 2u);                                                 // HCRST
    if (!wait_bit(op, 2u, 0) || !wait_bit(op + 4, 1u << 11, 0)) {  // HCRST clear and CNR clear
        return "timeout xhci-ready";
    }
    return 0;
}

// One NOOP command. 'cpu' is where the CPU sees the 16 KB area, 'bus' the address the controller uses for it;
// 'ring_bus' is the bus address of the command ring (normally bus + 0x1000). Returns the completion code, or -1 if no event came.
static int noop(u64 cpu, u64 bus, u64 ring_bus)
{
    volatile u32 *cmd, *erst, *ev;
    u64 ir = rt + 0x20;

    memset((void *)cpu, 0, 0x4000);
    cmd = (volatile u32 *)(cpu + 0x1000);
    cmd[3] = (23u << 10) | 1u;                                  // NOOP command TRB, cycle bit 1
    erst = (volatile u32 *)(cpu + 0x2000);
    erst[0] = (u32)(bus + 0x2800);
    erst[1] = (u32)((bus + 0x2800) >> 32);
    erst[2] = 16;
    ev = (volatile u32 *)(cpu + 0x2800);
    wr(op + 0x38, 1);                                           // CONFIG: one slot
    wr64(op + 0x30, bus);                                       // DCBAAP (the area starts with a zero DCBAA)
    wr64(op + 0x18, ring_bus | 1);                              // CRCR, RCS = 1 (low word first)
    wr(ir + 0x08, 1);                                           // ERSTSZ
    wr64(ir + 0x18, bus + 0x2800);                              // ERDP
    wr64(ir + 0x10, bus + 0x2000);                              // ERSTBA
    wr(ir + 0x00, 3);                                           // IMAN: clear IP, IE
    wr(op, 1u | 4u);                                            // R/S, INTE
    wr(db, 0);                                                  // doorbell 0: a command is ready
    for (unsigned i = 0; i < 20000; i++) {
        if (ev[3] & 1) {
            return (int)(ev[2] >> 24);                          // completion code of the command completion event
        }
    }
    return -1;
}

static void dma_line(const char *mode, u64 bus, int above4g, const char *reason, int cc, int irq777)
{
    int ack777;

    wr(rt + 0x20, 3);                                           // IMAN: IP is write-one-to-clear
    ack777 = aic_level(777);
    puts_("WM1-USB dma mode=");
    puts_(mode);
    kv("bus", bus);
    kv("above4g", above4g);
    puts_(" result=");
    puts_(reason ? "skipped" : (cc == 1 ? "arrived" : "lost"));
    kv("cc", (u64)(long)cc);
    kv("irq777", irq777);
    kv("irq777_ack", ack777);
    kv("irq781", aic_level(781));
    if (reason) {
        puts_(" reason=");
        puts_(reason);
    }
    putc_('\n');
}

static void skipped(const char *mode, const char *reason)
{
    puts_("WM1-USB dma mode=");
    puts_(mode);
    puts_(" result=skipped reason=");
    puts_(reason);
    putc_('\n');
}

void probe_main(void)
{
    const char *v0, *v1, *err;
    u32 gctl;

#ifdef WM1_PROBE_TRANSLATE
    line("BEGIN mode=translate");
#else
    line("BEGIN mode=bypass");
#endif
    dart_dump("dart", 0);
    dart_dump("dart", 1);
    v0 = dart_verdict(0);
    v1 = dart_verdict(1);
    puts_("WM1-USB verdict dart0 ");
    puts_(v0);
    putc_('\n');
    puts_("WM1-USB verdict dart1 ");
    puts_(v1);
    putc_('\n');
    gctl = rd(DWC3 + 0xc110);
    puts_("WM1-USB dwc3");
    kv("gsnpsid", rd(DWC3 + 0xc120));
    kv("gctl", gctl);
    kv("ghwparams0", rd(DWC3 + 0xc140));
    kv("xhci_pre_caplen", rd(DWC3 + 0x00) & 0xff);               // before the host mode is selected (HF-56)
    putc_('\n');

    err = host_init();
    if (err) {
        puts_("WM1-USB init FAIL ");
        puts_(err);
        putc_('\n');
        skipped("bypass", "init-failed");
        finish();
    }
    line("init ok");

#ifndef WM1_PROBE_TRANSLATE
    {
        int ok0 = streq(v0, "AlreadyBypass") || streq(v0, "CanSetBypass");
        int ok1 = streq(v1, "AlreadyBypass") || streq(v1, "CanSetBypass");
        int ac64 = rd(DWC3 + 0x10) & 1;
        int busy_ok = 1;
        u32 aw = (rd(DWC3 + 0xc140) >> 24) & 0x3f;              // HF-52: AXI address width

        if (!ok0 || !ok1) {
            skipped("bypass", ok0 ? v1 : v0);
        } else {
            for (unsigned i = 0; i < 2; i++) {
                const char *vi = i ? v1 : v0;
                u64 b = dart_base(i);

                if (streq(vi, "CanSetBypass")) {
                    u32 en = rd(b + 0xfc);

                    for (int s = 0; s < 16; s++) {
                        if ((en >> s) & 1) {
                            wr(b + 0x100 + 4 * s, 0x1100);      // BYPASS_DART | BYPASS_DAPF
                        }
                    }
                    if (!dart_invalidate(i)) {
                        busy_ok = 0;
                    }
                }
            }
            dart_dump("dart-set", 0);
            dart_dump("dart-set", 1);
            if (!busy_ok) {
                skipped("bypass", "timeout-dart-busy");
            } else if (!ac64) {
                skipped("bypass", "ac64-0-fail-early");
            } else if (aw < 36) {
                skipped("bypass", "axi-32-fail-early");              // RAM sits above 4 GiB: a 32-bit master cannot reach it
            } else {
                int cc = noop(BUF_PA, BUF_PA, BUF_PA + 0x1000);
                dma_line("bypass", BUF_PA, BUF_PA >= 0x100000000UL, 0, cc, aic_level(777));
            }
        }
    }
#else
    {
        int ok = 1;
        u32 err_before = (rd(DART0 + 0x40) | rd(DART1 + 0x40)) & 0x80000000u;

        // the tables below are written for 16 KB pages: a driver adapts to PARAMS1[27:24] (HF-44) or gives up
        if (((rd(DART0) >> 24) & 0xf) != 14 || ((rd(DART1) >> 24) & 0xf) != 14) {
            skipped("translate", "page-shift-mismatch");
            dart_dump("dart-after", 0);
            dart_dump("dart-after", 1);
            finish();
        }
        for (unsigned i = 0; i < 2; i++) {
            u64 b = dart_base(i);

            wr(b + 0x100 + 4 * i, 0x80);                        // translate on, bypass off for the used stream
            wr(b + 0x200 + 16 * i, 0x80000000u | (u32)(L2_PA >> 12));
            if (rd(b + 0x100 + 4 * i) != 0x80 || rd(b + 0x200 + 16 * i) != (0x80000000u | (u32)(L2_PA >> 12))) {
                ok = 0;                                         // locked: the write did not take
            }
        }
        dart_dump("dart-set", 0);
        dart_dump("dart-set", 1);
        if (!ok) {
            // a blocked write that raised the ERROR flag (HF-47) is reported apart from a silent one
            u32 err_now = (rd(DART0 + 0x40) | rd(DART1 + 0x40)) & 0x80000000u;

            skipped("translate", (err_now && !err_before) ? "dart-error-after-write" : "tables-not-programmed");
        } else if (!(dart_invalidate(0) & dart_invalidate(1))) {
            skipped("translate", "timeout-dart-busy");
        } else {
            memset((void *)L2_PA, 0, 0x4000);
            memset((void *)L3_PA, 0, 0x4000);
            ((volatile u64 *)L2_PA)[(BUF_IOVA >> 25) & 0x1f] = L3_PA | 1;
            ((volatile u64 *)L3_PA)[(BUF_IOVA >> 14) & 0x7ff] = BUF_PA | 1;
            {
                int cc = noop(BUF_PA, BUF_IOVA, BUF_IOVA + 0x1000);
                dma_line("translate", BUF_IOVA, 0, 0, cc, aic_level(777));
            }
            // the command ring at an IOVA that no table maps: the controller cannot fetch the command
            {
                int cc;

                if (host_init()) {                              // halt and reset the controller before the next command ring
                    skipped("unmapped", "init-failed");
                } else {
                    cc = noop(BUF_PA, BUF_IOVA, UNMAPPED);
                    dma_line("unmapped", UNMAPPED, 0, 0, cc, aic_level(777));
                }
            }
        }
    }
#endif
    dart_dump("dart-after", 0);
    dart_dump("dart-after", 1);
    finish();
}
