// SPDX-License-Identifier: MIT
// Watari EL2 M0-C .. M1-4: boot skeleton (QEMU virt, TCG).
// Enters at EL2, installs vectors, builds stage 2, drops to a tiny EL1 payload
// and answers its HVCs (PSCI, see psci.c). M1-3: secondary cores are started by
// the guest's PSCI CPU_ON and enter through el2_secondary_main().
// Written from the Arm ARM and PSCI DEN0022; no third-party code copied.

#include <stdint.h>
#include "wel2_vgic.h"
#include "boot.h"
#include "plat.h"
#include "fdt.h"
#include "wel2_aic.h"
#include "wel2_maps.h"
#include "wel2_v2m.h"
#include "wel2_hvc_vendor.h"
#include "wel2_sysreg_catch.h"
#include "wel2_guest_info.h"
#include "wel2_guest_place.h"
#include "wel2_fdt_build.h"
#include "wel2_usb.h"
#include "wel2_spi.h"
#include "wel2_vmpidr.h"

#define HCR_VM   (1ULL << 0)
#define HCR_FMO  (1ULL << 3)
#define HCR_IMO  (1ULL << 4)
#define HCR_AMO  (1ULL << 5)
#define HCR_TID3 (1ULL << 18)   /* trap EL1 reads of the ID group 3 registers (EC 0x18), idreg.c */
#define HCR_TSC  (1ULL << 19)   /* trap EL1 SMC to EL2 (EC 0x17) */
/* catch mode: HCR_EL2.TIDCP (20) / TACR (21), and the MDCR_EL2 bits, are WEL2_HCR_CATCH / WEL2_MDCR_CATCH (wel2_sysreg_catch.h) */
#define HCR_RW   (1ULL << 31)
#define HCR_E2H  (1ULL << 34)   /* VHE: EL2 hosts (Arm ARM D8.13); TGE stays 0, the guest runs at EL1 */
#define HCR_APK  (1ULL << 40)   /* EL1 may use the pointer-authentication keys without a trap */
#define HCR_API  (1ULL << 41)   /* EL1 may execute the pointer-authentication instructions without a trap */

#define SPSR_EL1H_MASKED 0x3c5ULL   /* M=EL1h, DAIF all masked */

#define EC_HVC64 0x16
#define EC_SMC64 0x17

#define EC_DABT_LOWER 0x24
#define EC_IMPDEF     0x3f   /* IMPLEMENTATION DEFINED exception class (Arm ARM D24.2): the M1 routes HACR_EL2[56] accesses here [hypothesis] */
#define EC_SYSREG     0x18   /* trapped MSR/MRS/system instruction (Arm ARM D24.2) */

#ifndef WEL2_CHAIN
extern uint8_t __el1_stack_top[];
#else
extern uint8_t __image_start[];
#endif

struct pcpu g_pcpu[MAX_CPUS];
unsigned g_ncpu;
struct vgic g_vgic;
uint64_t g_hcr;

unsigned this_cpu(void)
{
    uint64_t v;
    __asm__ volatile("mrs %0, tpidr_el2" : "=r"(v));
    return (unsigned)v;
}

/* A layer checkpoint (wel2_chk.h, README "Checkpoints"): the square, the label in the status band and one log line, so a
 * QEMU run (no framebuffer) shows the same progress the panel does. Runs with the MMU on (the two stage-1 squares are
 * painted by stage1.c / el2_main). */
void layer_checkpoint(unsigned n, const char *name)
{
    checkpoint(n);
    wel2_fb_checkpoint_text(&g_fb, name);
    put_kn("Watari EL2: checkpoint ", n, " ");
    puts_(name);
    puts_("\n");
}

/* wel2.hold=1 (T6g PART 3): the hardware procedure reads results from photos, and a reset takes the screen away within
 * seconds. Where the layer would reset at the end of a step (wel2.step=2, the guest's final SYSTEM_RESET) it instead keeps
 * the final state on the panel, says so in the log and in the checkpoint line of the band, and parks this core with the lock
 * released (other cores can still trap and print). wel2.step=1 is not affected: it resets in stage1.c. The fatal paths halt
 * anyway; with the argument they print the same hold message. */
bool g_hold;
#define HOLD_MSG "Watari EL2: HOLD: take the photo, then hold the power button\n"

static void hold_notice(void)
{
    g_fb_mute = false;                  /* T17: the HOLD text must reach the panel */
    puts_(HOLD_MSG);
    wel2_fb_checkpoint_text(&g_fb, "HOLD: TAKE PHOTO");
}

void __attribute__((noreturn)) layer_reset(bool locked)
{
    if (g_hold) {
        __asm__ volatile("msr daifset, #0xf" ::: "memory");
        fbshadow_final();               /* F-44: the guest's last picture, converted in full, stays on the panel */
        fbshadow_report();
        hold_notice();
        if (locked)
            big_unlock();
        if (g_plat->park)
            g_plat->park();
#ifdef WEL2_CANARY_TEST
        /* U-22 bench only: the canary runs on guest exits, and a held layer has none; keep polling so run-canary.sh can show the band. */
        for (;;)
            if (g_canary_on)
                canary_poll();
#endif
        for (;;)
            __asm__ volatile("wfe");
    }
    fbshadow_stat();                    /* the slice statistics also for a run that is not held (UART) */
    g_plat->system_reset();
    fatal_msg("system reset returned");
}

/* ---- Exception handling -------------------------------------------------- */
static const char *const vec_names[16] = {
    "cur_el_sp0 sync", "cur_el_sp0 irq", "cur_el_sp0 fiq", "cur_el_sp0 serror",
    "cur_el_spx sync", "cur_el_spx irq", "cur_el_spx fiq", "cur_el_spx serror",
    "lower_a64 sync", "lower_a64 irq", "lower_a64 fiq", "lower_a64 serror",
    "lower_a32 sync", "lower_a32 irq", "lower_a32 fiq", "lower_a32 serror",
};

void __attribute__((noreturn)) fatal_msg(const char *why)
{
    fbshadow_stop();                    /* F-44: the layer's own report must not be painted over by a converted slice */
    g_fb_mute = false;                  /* T17: a fault inside the muted stats must still reach the panel */
    checkpoint_fail();                  /* red square on the panel, even if the text path is the broken part */
    wel2_fb_set_error(&g_fb, why);      /* T6h: the reason stays in the last-error area after the log has scrolled */
    puts_("Watari EL2: FATAL: ");
    puts_(why);
    puts_("\nWatari EL2: halted\n");
    if (g_hold)
        hold_notice();
    for (;;)
        __asm__ volatile("wfe");
}

/* Never hang silently (lesson F-14): dump state, then halt. */
static const char *s_fatal_why;          /* set by fatal_dump(): the halt has a named reason, not an unexpected exception */

static void __attribute__((noreturn)) fatal(struct frame *f, unsigned idx)
{
    fbshadow_stop();
    g_fb_mute = false;
    checkpoint_fail();
    if (g_fb.err_kind != 2)             /* fatal_dump() has set its reason already */
        wel2_fb_set_error(&g_fb, vec_names[idx & 15]);
    if (s_fatal_why)
        put_kn("Watari EL2: cpu ", this_cpu(), " HALT: \n");
    else
        put_kn("Watari EL2: cpu ", this_cpu(), " UNEXPECTED EXCEPTION: \n");
    puts_(vec_names[idx & 15]);
    puts_("\n");
    /* Vector index bits [1:0]: 0 = synchronous (ESR/FAR describe it), 1 = irq, 2 = fiq, 3 = serror. An IRQ or FIQ writes
     * neither ESR_EL2 nor FAR_EL2, so the frame holds what the last synchronous trap left there; an SError does write
     * ESR_EL2 (its own syndrome) but not FAR_EL2. [verified: Arm ARM D1 exception entry, ESR_EL2 / FAR_EL2 descriptions] */
    const bool stale_esr = (idx & 3) == 1 || (idx & 3) == 2;
    const bool stale_far = (idx & 3) != 0;

    if (stale_far)
        puts_(stale_esr ? "  (irq/fiq vector: ESR_EL2 and FAR_EL2 below are stale, left by the last synchronous trap)\n"
                        : "  (serror vector: FAR_EL2 below is stale)\n");
    put_kv(stale_esr ? "  ESR_EL2 (stale) = " : "  ESR_EL2  = ", f->esr);
    put_kv("  ELR_EL2  = ", f->elr);
    {
        uint64_t afsr1;

        __asm__ volatile("mrs %0, afsr1_el2" : "=r"(afsr1));      /* architectural; an EC 0x3F carries its ISS here [hypothesis] */
        put_kv("  AFSR1_EL2 = ", afsr1);
    }
    put_kv(stale_far ? "  FAR_EL2 (stale) = " : "  FAR_EL2  = ", f->far);
    put_kv("  SPSR_EL2 = ", f->spsr);
    for (unsigned i = 0; i < 31; i++) {            /* guest registers at the fault */
        char nm[12] = "  x";
        unsigned k = 3;
        if (i >= 10)
            nm[k++] = (char)('0' + i / 10);
        nm[k++] = (char)('0' + i % 10);
        nm[k++] = ' ';
        nm[k++] = '=';
        nm[k++] = ' ';
        nm[k] = 0;
        put_kv(nm, f->x[i]);
    }
    puts_("Watari EL2: halted\n");
    if (g_hold)
        hold_notice();
    for (;;)
        __asm__ volatile("wfe");
}

/* A platform module found a condition it cannot survive (e.g. an FIQ storm): say why, then the same dump as an
 * unexpected exception. */
void __attribute__((noreturn)) fatal_dump(struct frame *f, unsigned idx, const char *why)
{
    g_fb_mute = false;
    wel2_fb_set_error(&g_fb, why);
    s_fatal_why = why;
    puts_("Watari EL2: FATAL: ");
    puts_(why);
    puts_(" (");
    puts_(vec_names[idx & 15]);
    puts_(")\n");
    fatal(f, idx);
}

/* ---- Vendor hypercalls (T7, wel2_hvc.h): the test guest's log, checkpoints and counters ------------------------------
 * The logic is vgic/hvc_vendor.c (host-tested); this is its hardware side. handle_hvc holds the big lock, so the UART
 * and the framebuffer need no further locking. */
static bool hvc_range_ok(void *ctx, uint64_t pa, uint64_t len)
{
    (void)ctx;
    if (len == 0 || pa + len < pa)
        return false;
    /* The whole range inside ONE guest RAM range (the endpoints alone could straddle a hole). */
    if (g_plat->m1_memory || g_nguest_ram) {
        if (!wel2_ranges_cover(g_guest_ram, g_nguest_ram, pa, len))
            return false;
    } else if (pa < g_ram_base || pa >= guest_ram_span_end() || len > guest_ram_span_end() - pa) {
        return false;
    }
    uint64_t last = pa + len - 1;

    /* QEMU: guest RAM is one span that includes the layer's carve-out; the layer itself is never readable. The M1 list
     * (g_guest_ram) already excludes it. */
    if (!g_plat->m1_memory && pa < g_carve_base + g_carve_size && last >= g_layer_base)
        return false;
    return true;
}

/* The guest may run with the MMU and caches off (early PrePi) or on (EDK2's identity map): its stores may sit in its caches
 * or in memory, and EL2's cacheable map may hold stale lines. DC CIVAC by PA cleans and invalidates through the point of
 * coherency whichever way the guest mapped the page; that the attributes match well enough on the M1 is [hypothesis]. */
static void hvc_clean_inv(uint64_t pa, uint64_t len)
{
    uint64_t ctr;

    __asm__ volatile("mrs %0, ctr_el0" : "=r"(ctr));
    uint64_t line = 4ULL << ((ctr >> 16) & 0xf), a = pa & ~(line - 1);

    for (; a < pa + len; a += line)
        __asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
}

static void hvc_read_guest(void *ctx, uint64_t pa, void *dst, uint64_t len)
{
    (void)ctx;
    hvc_clean_inv(pa, len);
    memcpy(dst, (const void *)(uintptr_t)pa, len);
}

static void hvc_write_guest(void *ctx, uint64_t pa, const void *src, uint64_t len)
{
    (void)ctx;
    memcpy((void *)(uintptr_t)pa, src, len);
    hvc_clean_inv(pa, len);
}

static void hvc_log_line(void *ctx, const char *line, unsigned n)
{
    static const char pre[] = "Watari EL1: ";
    char buf[WEL2_LOG_MAX + sizeof(pre) + 2];
    unsigned k = 0;

    (void)ctx;
    /* T17: the guest's summary block starts with the mark; reserve its rows on the panel so no scroll cuts it. */
    if (n >= sizeof(WEL2_SUMMARY_MARK) - 1) {
        unsigned m = 0;

        while (m < sizeof(WEL2_SUMMARY_MARK) - 1 && line[m] == WEL2_SUMMARY_MARK[m])
            m++;
        if (m == sizeof(WEL2_SUMMARY_MARK) - 1)
        {
            wel2_fb_reserve(&g_fb, WEL2_SUMMARY_LINES);
            g_summary_on_panel = true;
        }
    }
    for (unsigned i = 0; i < sizeof(pre) - 1; i++)
        buf[k++] = pre[i];
    for (unsigned i = 0; i < n && k < sizeof(buf) - 2; i++)
        buf[k++] = line[i];
    buf[k++] = '\n';
    buf[k] = 0;
    puts_(buf);
}

static void hvc_checkpoint(void *ctx, unsigned n, unsigned state)
{
    (void)ctx;
    checkpoint_state(WEL2_CHK_SQUARE_BASE + n, state);
}

static void hvc_console_write(void *ctx, const uint8_t *bytes, unsigned len)
{
    (void)ctx;
    console_bytes(bytes, len);
}

static struct wel2_hvc_counters g_hvc_cnt;      /* WEL2_CONSOLE_WRITE counts (handle_hvc holds the big lock) */

uint64_t hvc_guest_exc_count(void)
{
    return g_hvc_cnt.guest_exc;
}

static void hvc_stats_fill(void *ctx, struct wel2_stats *out)
{
    (void)ctx;
    cpuif_stats_fill(out);
    catch_stats_fill(out);
}

/* WEL2_REPORT_EXC (the first WEL2_EXC_REPORT_MAX only, hvc_vendor.c): the line to every console sink, the registers on the panel.
 * With the catch area on, the area shows them and LAST ERROR is left alone; without it they go to LAST ERROR as an automatic text
 * (kind 1), which a later fatal() always replaces: a guest exception must never hide the reason of the layer's own death. */
static void hvc_guest_exc(void *ctx, const struct wel2_guest_exc *e, const char *line, unsigned n)
{
    char row[WEL2_EXC_PANEL_MAX];

    (void)ctx;
    (void)n;
    puts_(line);
    puts_("\n");
    wel2_hvc_exc_panel(e, row, sizeof(row));
    wel2_fb_catch_guest_exc(&g_fb, row);
    if (!g_fb.catch_on)
        wel2_fb_set_error_auto(&g_fb, row);
}

static unsigned hvc_core_id(void *ctx)
{
    (void)ctx;
    return this_cpu();
}

static const struct wel2_hvc_ops g_hvc_ops = {
    .ctx = 0,
    .range_ok = hvc_range_ok,
    .read_guest = hvc_read_guest,
    .write_guest = hvc_write_guest,
    .log_line = hvc_log_line,
    .checkpoint = hvc_checkpoint,
    .console_write = hvc_console_write,
    .counters = &g_hvc_cnt,
    .stats_fill = hvc_stats_fill,
    .guest_exc = hvc_guest_exc,
    .core_id = hvc_core_id,
};

static unsigned g_hvc_log_budget = 8;

static void handle_hvc(struct frame *f)
{
    uint32_t imm = f->esr & 0xffff;
    uint32_t fid = (uint32_t)f->x[0];

    /* The guest's own vendor calls would fill the 8-line trace with noise: it shows the other HVCs. */
    if (g_hvc_log_budget && !(imm == 0 && wel2_hvc_is_vendor(f->x[0]))) {
        g_hvc_log_budget--;
        puts_("Watari EL2: HVC from EL1, imm=");
        puthex(imm);
        puts_(" fid=");
        puthex(fid);
        puts_("\n");
    }

    if (imm == 0 && wel2_hvc_vendor(&g_hvc_ops, f->x))   /* f->x[0..3] in/out; false = not a vendor id */
        return;
    if (imm == 0 && psci_handle(f, fid))
        return;
    /* Unknown conduit/immediate: SMCCC NOT_SUPPORTED. ELR already points past
     * the HVC. */
    f->x[0] = (uint64_t)-1LL;
    f->x[1] = f->x[2] = f->x[3] = 0;
}

/* HCR_EL2.TSC=1 (INTERFACES 8, 9): an SMC at EL1 traps here. The FDT handed to EDK2
 * says "hvc", but the ACPI FADT that QEMU builds for Windows says SMC (QEMU virt with
 * virtualization=on uses the SMC conduit: M2, F-23), so Windows calls PSCI with SMC.
 * Both conduits reach the same PSCI handler (PSCI DEN0022F.b 5.2 allows either; the
 * conduit only selects the instruction). Anything that is not PSCI gets SMCCC
 * NOT_SUPPORTED. The preferred return address of a trapped SMC is the SMC itself
 * (Arm ARM D24.2.40, EC 0x17), so ELR must be advanced by hand. */
static unsigned g_smc_log_budget = 8;

static void handle_smc(struct frame *f)
{
    uint32_t fid = (uint32_t)f->x[0];

    f->elr += 4;
    if (g_trace_on) {
        static unsigned n_smc;
        uint64_t x1 = f->x[1], x2 = f->x[2], x3 = f->x[3];
        bool ok = psci_handle(f, fid);

        if (n_smc++ < 80) {
            put_kv("Watari EL2: TR SMC fid ", fid);
            put_kv("Watari EL2: TR    x1 ", x1);
            put_kv("Watari EL2: TR    x2 ", x2);
            put_kv("Watari EL2: TR    x3 ", x3);
            put_kv("Watari EL2: TR    -> x0 ", f->x[0]);
        }
        if (ok)
            return;
    } else if (psci_handle(f, fid)) {
        return;
    }
    if (g_smc_log_budget) {
        g_smc_log_budget--;
        puts_("Watari EL2: non-PSCI SMC from EL1, fid=");
        puthex(fid);
        puts_(" -> NOT_SUPPORTED\n");
    }
    f->x[0] = (uint64_t)-1LL;
    f->x[1] = f->x[2] = f->x[3] = 0;
}

/* ---- Stage-2 translation (identity map, 4 KB or 16 KB granule) ---------------
 * The tables are built by the granule-parametric builder (wel2_pt.h, wel2_maps.h: host-tested in
 * tests/test_pt.c) with the granule stage1.c chose (g_gran, boot argument wel2.gran=4k|16k, #58). Apple cores
 * implement only 16 KB, so 16 KB is the M1 case; the map logic (identity, device attributes, GIC holes) does
 * not depend on the granule.
 *
 * IPA space g_plat->s2_ipa_bits: 40 bits on QEMU (T0SZ=24; M1-4: EDK2 touches the PCIe high ECAM at 0x4010000000 and may use the high MMIO
 * window at 0x8000000000). 4 KB: start level 0 (SL0=2, 2 entries of 512 GB), 1 GB / 2 MB blocks. 16 KB: start
 * level 1 (SL0=2, 16 entries of 64 GB; no level-1 blocks without FEAT_LPA2), 32 MB blocks at level 2, 16 KB
 * pages at level 3 (Arm ARM D8.2.9, Table D8-27/D8-31). The M1 (36 bits, T0SZ=28): 16 KB start level 2 (SL0=1, one
 * table of 2048 32 MB entries), 4 KB start level 1 (SL0=1, 64 entries of 1 GB); wel2_vtcr derives both from the table
 * geometry (tests/test_pt.c). Contents:
 *   everything             : Device-nGnRnE blocks (MMIO, PCIe windows)
 *   RAM (g_ram_base..g_ram_end, from the FDT /memory node, #60; default 0x40000000-0x13fffffff):
 *                            Normal WB blocks, the largest the granule and the alignment allow (the RAM helper
 *                            rounds to 2 MB, so a RAM end that is not 32 MB aligned costs 16 KB pages)
 *   GICD (64 KB) and the first 8 GICR frames (8 x 128 KB): UNMAPPED, so the guest faults to EL2 there; all are
 *                            multiples of 16 KB, so the holes are exact for both granules (the ITS and GICv2m
 *                            frames next to them stay mapped as device).
 * Chain build (M1-4): the layer (image + stacks, from __image_start to the end of the 2 MB carve-out) is also
 * unmapped: a guest access takes a stage-2 translation fault and EL2 dumps it (F-14). The FDT hand-off buffer
 * below __image_start stays mapped. __image_start is 16 KB aligned (text_offset 0x80000).
 * Note: without the chain build EL2's own image sits in the RAM block, i.e. it is visible to the guest.
 * M1-3: all cores share these tables (one VTTBR value, VMID 0).
 */
struct fdt_aic_info g_aic_info;         /* the Watari AIC node (#42), found when g_aic_on */
static uint8_t s2_pool[WEL2_S2_POOL_BYTES] __attribute__((aligned(16384)));
/* watari-usb G1b: wel2.usb=probe (el2/include/wel2_usb.h). Parsed in parse_bootargs(); off (the zeroed default) changes nothing. */
static struct wel2_usb_cfg g_usb;
/* watari-spi-kbd K-5: wel2.spi=probe|poll|irq (el2/include/wel2_spi.h). Parsed in parse_bootargs(); off changes nothing. */
static struct wel2_spi_cfg g_spi;
static struct wel2_pt s2_pt;
/* wel2.vgicipa=m1 (T16b, QEMU bench only): the guest-visible vGIC windows. Default: the platform's own (g_plat->vgic_*);
 * with the option the guest sees the distributor and redistributors at the M1 addresses (the j293 ACPI tables and the
 * layer-built guest FDT then describe a machine whose GIC the guest reaches through stage-2 faults only), while the
 * physical GIC stays where QEMU has it and is hidden from the guest by two stage-2 holes. Set once in main, before
 * vgic_setup() and stage2_init(). */
static uint64_t g_gicd_ipa, g_gicr_ipa;
static bool g_vgicipa_m1, g_vgicipa_moved;
/* T16d: wel2.vmpidr=m1 (QEMU bench only, opt-in). See boot.h and include/wel2_vmpidr.h. */
bool g_vmpidr_m1;
static bool g_vmpidr_arg;
uint32_t g_vaff[MAX_CPUS];

static bool g_v2m_on;                   /* the page is a hole (no guest RAM there) */
static struct v2m g_v2m;                /* #74: the MSI frame at 0xFFFFF000, trapped as one 16 KB page */
static uint64_t g_vtcr;

/* T6c: on the M1 the guest stage 2 is RAM only (wel2_s2_build_ram): the real AIC, the UART, the watchdog and the
 * framebuffer are simply not mapped for the guest, so no hole list is needed there. The holes below serve the QEMU
 * map (Device blanket with holes). */
static void v2m_stray_log(void *ctx, uint32_t page_off, bool write, unsigned size)
{
    (void)ctx;
    puts_(write ? "Watari EL2: MSI page stray write, page offset " : "Watari EL2: MSI page stray read, page offset ");
    puthex(page_off);
    put_kv("  size = ", size);
}

static void v2m_bell_log(void *ctx, uint32_t val)
{
    (void)ctx;
    put_kv("Watari EL2: MSI doorbell write outside the pool, value ", val);
}

/* Capacity of the stage-2 hole list: GICD, GICR, MSI frame, AIC, console UART and the chain carve-out are six; two
 * spare for the M1 devices T6 adds (WDT, ...). */
#define HOLES_MAX 16

static void stage2_init(void)
{
    struct wel2_ram ram = { g_ram_base, g_ram_end };
    struct wel2_range holes[HOLES_MAX] = {
        { g_gicd_ipa, GICD_SIZE },
        { g_gicr_ipa, 8ULL * VGIC_GICR_FRAME_SIZE },
    };
    unsigned nholes = 2;

    /* T16b: the vGIC windows were moved to the M1 addresses: QEMU's physical GIC must not be reachable from the guest. */
    if (g_vgicipa_moved &&
        (wel2_s2_add_hole(holes, &nholes, HOLES_MAX, GICD_PHYS, GICD_SIZE, g_gran) ||
         wel2_s2_add_hole(holes, &nholes, HOLES_MAX, GICR_PHYS, 8ULL * VGIC_GICR_FRAME_SIZE, g_gran)))
        fatal_msg("stage-2 holes: the physical GIC windows do not fit");

    /* #74: the GICv2m frame (4 KB at 0xFFFFF000) lives in the 16 KB page 0xFFFFC000-0xFFFFFFFF, trapped for
     * both granules (v2m_add_hole -> wel2_s2_add_hole). Nothing else is there on the t8103 [verified: ADT,
     * re/m3a-ehw0-measurements.md]; on the QEMU virt machine the range is unused. SPI pool 928..959. */
    if (v2m_init(&g_v2m, V2M_T8103_BASE, 928, 32, &g_vgic))
        fatal_msg("MSI frame: bad geometry");
    g_v2m.log = v2m_bell_log;
    g_v2m.log_stray = v2m_stray_log;
    /* QEMU virt with -m 4G or more has RAM at 0xFFFFC000: then there is no hole and no frame. */
    g_v2m_on = v2m_page_free(&g_v2m, g_ram_base, g_ram_end);
    if (!g_plat->m1_memory && g_v2m_on && v2m_add_hole(&g_v2m, holes, &nholes, HOLES_MAX, g_gran))
        fatal_msg("stage-2 holes: MSI frame page does not fit");
    if (!g_v2m_on)
        puts_("Watari EL2: MSI frame page 0xFFFFC000 is guest RAM here: not emulated\n");

    if (!g_plat->m1_memory && g_aic_on) {   /* #42: the AIC belongs to the layer, the guest faults there */
        if (wel2_s2_add_hole(holes, &nholes, HOLES_MAX, g_aic_info.base, g_aic_info.size, g_gran))
            fatal_msg("stage-2 holes: AIC window does not fit");
    }

    /* The layer's console UART (Apple S5L, from the FDT) is not the guest's: stage 2 maps every address Device by
     * default, so without this hole the guest could read and write the layer's log UART. (QEMU: the PL011 is the
     * guest's too and stays mapped: no S5L node, no hole.) */
    if (!g_plat->m1_memory && g_con_s5l_base && wel2_s2_add_hole(holes, &nholes, HOLES_MAX, g_con_s5l_base, g_con_s5l_size, g_gran))
        fatal_msg("stage-2 holes: console UART window does not fit");

    /* The framebuffer is the layer's too (checkpoints and log text): never given to the guest. The guest's stage 2
     * is RAM plus these holes; unmapping the framebuffer pages makes a guest access fault to EL2 and be reported. */
    if (!g_plat->m1_memory && g_fb.fmt && (g_fb_plan.mode != WEL2_FBM_GUEST || g_fbs.on) &&
        wel2_s2_add_hole(holes, &nholes, HOLES_MAX, g_fb.base, g_fb_plan.mode == WEL2_FBM_BAND && !g_fbs.on ? g_fb_plan.band_bytes : wel2_fb_bytes(&g_fb), g_gran))
        fatal_msg("stage-2 holes: framebuffer does not fit");     /* E9: band mode: only the band; guest mode: none */

    /* wel2.split (QEMU bench): the gaps between the guest's RAM pieces are holes, so a guest access there is reported. */
    for (unsigned i = 0; !g_plat->m1_memory && i + 1 < g_nguest_ram; i++) {
        uint64_t gap_lo = g_guest_ram[i].base + g_guest_ram[i].size;

        if (wel2_s2_add_hole(holes, &nholes, HOLES_MAX, gap_lo, g_guest_ram[i + 1].base - gap_lo, g_gran))
            fatal_msg("stage-2 holes: wel2.split gap does not fit");
    }

    /* T16j: QEMU without wel2.split: the post-mortem ring is a hole too (the M1 and the split cut g_guest_ram[] in stage1.c). If the
     * hole cannot be added the ring is dropped, never the boot: it stops filling and the guest could reach it, so say it. */
    if (g_pmlog_hole && wel2_s2_add_hole(holes, &nholes, HOLES_MAX, g_pmlog_base, g_pmlog_size, g_gran)) {
        g_pmlog_on = false;
        puts_("Watari EL2: WARNING: wel2.pmlog: the stage-2 hole does not fit: the log is stopped here, boot continues\n");
    }

#ifdef WEL2_CHAIN
    uint64_t hide_lo = (uint64_t)(uintptr_t)__image_start & ~((1ULL << g_gran) - 1);

    if (!g_plat->m1_memory && wel2_s2_add_hole(holes, &nholes, HOLES_MAX, hide_lo, g_carve_base + g_carve_size - hide_lo, g_gran))
        fatal_msg("stage-2 holes: layer carve-out does not fit");
#endif
    if (wel2_pt_init(&s2_pt, s2_pool, sizeof(s2_pool), g_gran, g_plat->s2_ipa_bits) ||
        (g_plat->m1_memory ? wel2_s2_build_ram(&s2_pt, g_guest_ram, g_nguest_ram)
                           : wel2_s2_build(&s2_pt, &ram, holes, nholes)))
        fatal_msg("stage-2 tables: bad geometry or the table pool is too small");
    /* E9: wel2.fb=band|guest: the guest's part of the panel (Normal non-cacheable, never executable); in band mode the band
     * stays unmapped (QEMU: a hole above; the M1 maps RAM only) so a guest bug cannot wipe the layer's checkpoints. */
    if (g_fb.fmt && g_fb_plan.mode != WEL2_FBM_LAYER && !g_fbs.on && wel2_s2_map_fb(&s2_pt, g_fb_plan.guest_base, g_fb_plan.guest_bytes))
        fatal_msg("stage-2 tables: the framebuffer does not fit the table pool");
    /* F-44: with the shadow the guest never sees the real panel (above: a hole on QEMU, never mapped on the M1); it gets the shadow, the same way
     * (Normal non-cacheable, read/write, never executable). */
    if (g_fbs.on && wel2_s2_map_fb(&s2_pt, g_fbs.base, g_fbs.size))
        fatal_msg("stage-2 tables: the framebuffer shadow does not fit the table pool");
    /* watari-usb G1b: wel2.usb=probe maps the USB windows of one controller READ-ONLY (Device-nGnRnE, never executable); a guest
     * write is a permission fault and halts in handle_dabt(). G2: wel2.usb=host (gate token required by the parser) maps the DWC3
     * window read/write, the DART windows stay read-only. Off (default): this block does nothing and the tables are as before. */
    if (g_usb.mode != WEL2_USB_OFF) {
        unsigned ub = 0, ua = 0;
        const struct wel2_usb_win *sel[WEL2_USB_NWIN_MAX];
        unsigned nsel = usb_windows_select(&g_usb, sel);
        int urc;

        if (!g_plat->m1_memory)
            fatal_msg("wel2.usb: only the M1 platform has the USB windows (QEMU virt and the m1-like bench are the M1 platform: -M virt,m1-like=on)");
        urc = usb_windows_map(&s2_pt, &g_usb, &ub, &ua);
        if (urc == WEL2_USB_E_POOL) {
            put_kv("Watari EL2: wel2.usb: stage-2 table pool exhausted, tables used = ", s2_pt.used);
            fatal_msg("wel2.usb: the stage-2 table pool is exhausted (grow WEL2_S2_POOL_BYTES in the same change)");
        } else if (urc == WEL2_USB_E_NONE) {
            fatal_msg("wel2.usb: wel2.usb.powered clears every block: nothing to map");
        } else if (urc) {
            fatal_msg("wel2.usb: a window could not be mapped (alignment, inside guest RAM or beyond the IPA range)");
        }
        if (usb_windows_g3_marker()) {          /* test build only: says so on every USB boot */
            puts_("Watari EL2: ");
            puts_(usb_windows_g3_marker());
            puts_("\n");
        }
        if (g_usb.mode == WEL2_USB_DMA)
            puts_("Watari EL2: USB dma mode: bypass, layer RAM reachable by DMA\n");
        puts_("Watari EL2: wel2.usb = ");
        puts_(usb_windows_mode_name(g_usb.mode));
        put_kv(", controller ", g_usb.ctl);
        put_kv("Watari EL2:   powered mask = ", g_usb.powered);
        for (unsigned i = 0; i < nsel; i++) {
            puts_("Watari EL2: USB win ");
            puts_(sel[i]->name);
            puts_(" ");
            puthex(sel[i]->base);
            puts_(" ");
            puthex(sel[i]->size);
            puts_(usb_windows_is_rw(&g_usb, sel[i]) ? " RW\n" : " RO\n");
        }
        for (unsigned i = 0; i < WEL2_USB_NWIN; i++) {
            const struct wel2_usb_win *w = usb_windows_table(g_usb.ctl, i);

            if (w && !(g_usb.powered & (1u << w->block))) {
                puts_("Watari EL2: USB win ");
                puts_(w->name);
                puts_(" NOT MAPPED (its block is not in wel2.usb.powered)\n");
            }
        }
        put_kv("Watari EL2:   stage-2 tables used before = ", ub);
        put_kv("Watari EL2:   stage-2 tables used after  = ", ua);
    }
    /* watari-spi-kbd K-5: wel2.spi=probe|poll|irq maps the SPI3 and pin-controller windows (Device-nGnRnE, never executable),
     * read-only or read/write by role; a write the mode does not allow halts in handle_dabt(). No interrupt is routed (AIC 617
     * stays denied). Off (default): this block does nothing and the tables are as before. */
    if (g_spi.mode != WEL2_SPI_OFF) {
        unsigned ub = 0, ua = 0;
        int src;

        if (!g_plat->m1_memory)
            fatal_msg("wel2.spi: only the M1 platform has the SPI windows (the m1-like bench is the M1 platform: -M virt,m1-like=on)");
        src = spi_windows_map(&s2_pt, &g_spi, &ub, &ua);
        if (src == WEL2_SPI_E_POOL) {
            put_kv("Watari EL2: wel2.spi: stage-2 table pool exhausted, tables used = ", s2_pt.used);
            fatal_msg("wel2.spi: the stage-2 table pool is exhausted (grow WEL2_S2_POOL_BYTES in the same change)");
        } else if (src == WEL2_SPI_E_NONE) {
            fatal_msg("wel2.spi: wel2.spi.powered leaves no window to map");
        } else if (src == WEL2_SPI_E_UNKNOWN) {
            fatal_msg("wel2.spi: this mode needs a window row without an address (base 0), which is never mapped: refused");
        } else if (src) {
            fatal_msg("wel2.spi: a window could not be mapped (alignment, inside guest RAM or beyond the IPA range)");
        }
        puts_("Watari EL2: wel2.spi = ");
        puts_(spi_windows_mode_name(g_spi.mode));
        put_kv(", powered mask = ", g_spi.powered);
        for (unsigned i = 0; i < WEL2_SPI_NWIN; i++) {
            const struct wel2_spi_win *w = spi_windows_table(i);

            puts_("Watari EL2: SPI win ");
            puts_(w->name);
            if (!w->base) {
                puts_(" NOT MAPPED (address unknown before gate G1)\n");
            } else if ((g_spi.powered & w->need) != w->need) {
                puts_(" NOT MAPPED (its blocks are not in wel2.spi.powered)\n");
            } else {
                puts_(" ");
                puthex(w->base);
                puts_(" ");
                puthex(w->size);
                puts_(spi_windows_is_rw(&g_spi, w) ? " RW\n" : " RO\n");
            }
        }
        if (g_spi.mode == WEL2_SPI_IRQ)
            puts_("Watari EL2:   no interrupt route in this build: AIC 617 stays denied, watari,gsiv is empty\n");
        put_kv("Watari EL2:   stage-2 tables used before = ", ub);
        put_kv("Watari EL2:   stage-2 tables used after  = ", ua);
    }
    /* VTCR_EL2.PS = min(ID_AA64MMFR0_EL1.PARange, 0b010 = 40 bit): the M1 may implement fewer physical address
     * bits than the 40-bit IPA space the QEMU guest is given (an output address above PARange is an address size fault);
     * on the M1 the IPA space is 36 bits itself (g_plat->s2_ipa_bits), the PARange measured on the j293. */
    uint64_t mmfr0;

    __asm__ volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(mmfr0));
    g_vtcr = wel2_vtcr(&s2_pt, (mmfr0 & 0xf) < 2 ? (unsigned)(mmfr0 & 0xf) : 2u);
    put_kv("Watari EL2: stage-2 granule shift = ", g_gran);
    put_kv("Watari EL2:   start level = ", s2_pt.start_level);
    put_kv("Watari EL2:   tables used = ", s2_pt.used);
}

/* Per core: VTCR_EL2 (Arm ARM D24.2.223) from the builder: RES1 bit31, PS=min(PARange, 40 bit), TG0 (4 KB: 0,
 * 16 KB: 0b10), SH0=3, ORGN0=IRGN0=1 (WB WA), SL0 per granule and start level, T0SZ = 64 - g_plat->s2_ipa_bits (24 on QEMU, 28 on the M1). */
void stage2_enable(void)
{
    __asm__ volatile("msr vtcr_el2, %0" : : "r"(g_vtcr));
    __asm__ volatile("msr vttbr_el2, %0" : : "r"(wel2_pt_root_addr(&s2_pt)));
    /* The tables were written by this core with the stage-1 MMU on (Normal WB inner-shareable), and the walk
     * attributes of VTCR_EL2 are WB, inner-shareable: coherent with the walker, so DSB ISHST before the TLBI is
     * enough. A walker that is not coherent would need DC CVAC over the pool here [hypothesis for the M1]. */
    __asm__ volatile("dsb ishst; tlbi vmalls12e1is; dsb ish; isb" : : : "memory");
}

/* ---- Virtual GIC wiring --------------------------------------------------- */
static unsigned g_log_budget = 16;

/* M2 diagnostics (boot argument wel2.trace=SKIP): log every trapped GICD/GICR access after the first
 * SKIP ones (EDK2 does ~1000 of them), at most 3000 lines. Off by default. */
bool g_trace_on;
static bool g_lpi = true;       /* wel2.lpi=off: hide LPIs from the guest (GICD_TYPER.LPIS = 0) */
bool g_aic_allowed = true;   /* wel2.aic=off: ignore the AIC node of the QEMU aic=on machine */
static unsigned g_trace_skip, g_trace_left = 3000;

static unsigned idx_cpu(void)
{
    uint64_t i;

    __asm__ volatile("mrs %0, tpidr_el2" : "=r"(i));
    return (unsigned)i;
}

static void vgic_log_cb(void *ctx, enum vgic_log_kind kind, uint64_t addr,
                        unsigned size, bool is_write, uint64_t val)
{
    (void)ctx;
    if (!g_log_budget)
        return;
    g_log_budget--;
    puts_("Watari EL2: vgic log kind=");
    puthex(kind);
    puts_(is_write ? " W addr=" : " R addr=");
    puthex(addr);
    puts_(" size=");
    puthex(size);
    puts_(" val=");
    puthex(val);
    puts_("\n");
}

static unsigned g_eff_log_budget = 12;

static void vgic_effect_cb(void *ctx, enum vgic_effect eff, uint32_t intid, int arg)
{
    (void)ctx;
    if (g_eff_log_budget) {
        g_eff_log_budget--;
        puts_("Watari EL2: vgic effect=");
        puthex(eff);
        puts_(" intid=");
        puthex(intid);
        puts_(" arg=");
        puthex((uint64_t)(int64_t)arg);
        puts_("\n");
    }
    cpuif_vgic_effect(eff, intid, arg);        /* M1-3: apply to the physical GICD */
}

static void lpi_reg_cb(void *ctx, unsigned cpu, unsigned off, uint64_t val)
{
    (void)ctx;
    if (g_trace_on) {
        put_kv("Watari EL2: TR LPI register write, offset ", off);
        put_kv("Watari EL2: TR    cpu ", cpu);
        put_kv("Watari EL2: TR    value ", val);
    }
    g_plat->lpi_reg(cpu, off, val);
}

static void vgic_setup(uint64_t fdt)
{
    uint32_t aff[MAX_CPUS];

    for (unsigned i = 0; i < g_ncpu; i++)
        aff[i] = g_vaff[i];                     /* the guest-visible affinities (== physical unless wel2.vmpidr=m1) */
    struct vgic_config cfg = {
        .gicd_base = g_gicd_ipa,
        .gicr_base = g_gicr_ipa,
        .nr_vcpus = g_ncpu,
        .affinity = aff,
        .hooks = { vgic_log_cb, vgic_effect_cb, 0, lpi_reg_cb },
        .lpis = g_lpi && g_plat->has_lpis(),
        .idbits = g_plat->idbits(),
    };
    g_plat->pirq_init(&g_vgic, g_ncpu, fdt);    /* SPI policy first: vGIC effects reach it */
    guard_install();                            /* P-6: wel2.guard; the guard sits between the policy and the backend */
    if (vgic_init(&g_vgic, &cfg) != 0)
        fatal_msg("vgic_init failed");
}

/* Guest data abort at stage 2 (Arm ARM D24.2.40 ESR_EL2, "ISS encoding for an
 * exception from a Data Abort"): ISV[24] SAS[23:22] SSE[21] SRT[20:16] SF[15]
 * WnR[6] DFSC[5:0]. IPA = HPFAR_EL2.FIPA[43:4] << 8 | FAR_EL2[11:0]. */
static void handle_dabt(struct frame *f, unsigned idx)
{
    uint64_t hpfar;
    __asm__ volatile("mrs %0, hpfar_el2" : "=r"(hpfar));
    uint64_t ipa = (((hpfar >> 4) & 0xfffffffffULL) << 12) | (f->far & 0xfff);
    uint32_t iss = f->esr & 0x1ffffff;
    int isv = (iss >> 24) & 1;
    unsigned size = 1u << ((iss >> 22) & 3);
    int sse = (iss >> 21) & 1;
    unsigned srt = (iss >> 16) & 31;
    int wnr = (iss >> 6) & 1;
    uint32_t dfsc = iss & 0x3f;
    int in_gic = (ipa >= g_gicd_ipa && ipa < g_gicd_ipa + GICD_SIZE) ||
                 (ipa >= g_gicr_ipa && ipa < g_gicr_ipa + 8 * VGIC_GICR_FRAME_SIZE);
    int in_v2m = g_v2m_on && v2m_contains(&g_v2m, ipa);        /* #74: the whole 16 KB page */

    if (!isv || !(in_gic || in_v2m) || (dfsc >> 2) != 1 /* translation fault, any level */) {
        puts_("Watari EL2: unhandled guest data abort\n");
        put_kv("  HPFAR_EL2 = ", hpfar);
        put_kv("  IPA       = ", ipa);
        put_kv("  ISV       = ", (uint64_t)isv);
        fatal(f, idx);
    }

    uint64_t val = 0;
    int rc;
    if (wnr) {
        val = srt == 31 ? 0 : f->x[srt];
        if (size < 8)
            val &= (1ULL << (size * 8)) - 1;
        rc = in_v2m ? v2m_mmio_write(&g_v2m, ipa, size, val) : vgic_mmio_write(&g_vgic, ipa, size, val);
    } else {
        rc = in_v2m ? v2m_mmio_read(&g_v2m, ipa, size, &val) : vgic_mmio_read(&g_vgic, ipa, size, &val);
        if (rc == VGIC_OK) {
            if (sse && size < 8 && ((val >> (size * 8 - 1)) & 1))
                val |= ~0ULL << (size * 8);
            if (!((iss >> 15) & 1))        /* SF=0: 32-bit destination */
                val &= 0xffffffffULL;
            if (srt != 31)
                f->x[srt] = val;
        }
    }
    if (rc != VGIC_OK) {
        puts_("Watari EL2: vgic rejected access (rc=");
        puthex((uint64_t)(int64_t)rc);
        puts_(")\n");
        put_kv("  IPA       = ", ipa);
        fatal(f, idx);
    }
    if (g_trace_on) {
        static unsigned n_seen;

        if ((f->elr >> 48) == 0xffff && ++n_seen > g_trace_skip && g_trace_left) {
            g_trace_left--;
            puts_("Watari EL2: TR cpu=");
            puthex(idx_cpu());
            puts_(wnr ? " W " : " R ");
            puthex(ipa);
            puts_(" sz=");
            puthex(size);
            puts_(" v=");
            puthex(wnr ? val : (srt == 31 ? 0 : f->x[srt]));
            puts_(" pc=");
            puthex(f->elr);
            puts_("\n");
        }
    }
    f->elr += 4;   /* AArch64 guest: ISV=1 implies a 4-byte instruction */
#ifdef WEL2_CHAIN
    /* M1-4: progress evidence for a firmware that does thousands of GIC accesses. */
    {
        static unsigned n_gicd, n_gicr;
        unsigned n = in_v2m ? 0 : ipa < g_gicd_ipa + GICD_SIZE ? ++n_gicd : ++n_gicr;   /* v2m: no progress line */

        for (unsigned p = 1; p <= 1000000; p *= 10) {
            if (n == p) {
                put_kv(ipa < g_gicd_ipa + GICD_SIZE ? "Watari EL2: vGIC GICD traps handled = "
                                                   : "Watari EL2: vGIC GICR traps handled = ", n);
            }
        }
    }
#endif
}

static void el2_exception_body(struct frame *f, unsigned idx)
{
    uint32_t ec = (f->esr >> 26) & 0x3f;

    big_lock();
    if (idx == 8 && ec == EC_HVC64) {
        handle_hvc(f);
    } else if (idx == 8 && ec == EC_SMC64) {
        handle_smc(f);
    } else if (idx == 8 && ec == EC_DABT_LOWER) {
        handle_dabt(f, idx);
    } else if (idx == 8 && ec == EC_SYSREG && (g_catch || g_hacr) && catch_trap(f)) {
        /* catch mode: a PMU / debug / IMPLEMENTATION DEFINED / ACTLR_EL1 access, answered RAZ/WI and logged (catch.c); the
         * encodings it does not own fall through to the paths below, unchanged */
    } else if (idx == 8 && ec == EC_IMPDEF && catch_trap_ec3f(f)) {
        /* HACR_EL2[56]: a PMUv3 access of the guest that the M1 reports as EC 0x3F, answered by the catch path, or reflected to the guest as an EL1 UNDEF when it is not a catch (catch.c); fatal only if neither works */
    } else if (idx == 8 && ec == EC_SYSREG && idreg_trap(f)) {
        /* T6g: a read of the ID group 3 (HCR_EL2.TID3), decoded first: it is cheap and touches no ICH register */
    } else if (idx == 8 && ec == EC_SYSREG && cpuif_sysreg_trap(f)) {
        /* ICC_SGI*R_EL1 write: the SGI is now pending in the model */
    } else if (idx == 10 && g_plat->fiq) {
        g_plat->fiq(f);                      /* T6e: the Apple FIQ (timer, IPI, PMU); QEMU has none: fatal below */
        cpuif_flush();                       /* the FIQ may have raised a vGIC line (timer, IPI): deliver it */
        cpuif_maint_backstop();              /* the maintenance signal may be the FIQ (T6e D-1) */
        cpuif_kick_others();
        diag_tick(false);                    /* photo diagnostics: the IRQ row, at most twice a second, nothing without the catch area */
        big_unlock();
        return;
    } else if (idx == 9) {
        cpuif_irq();                         /* physical IRQ: timer / maintenance / kick / SPI */
        diag_tick(false);
        big_unlock();
        return;
    } else {
        fatal(f, idx);
    }
    /* Any guest-visible state change (vGIC MMIO write, SGI, ...) may have made
     * an interrupt deliverable, here or on another core. */
    cpuif_flush();
    cpuif_kick_others();
    big_unlock();
}

/* Every exit from the guest goes through here (sync traps, IRQ, the Apple FIQ): the body has dropped the big lock on every path that
 * returns, so the framebuffer shadow (F-44) gets its slice with no lock held. The fatal paths never return. */
void el2_exception(struct frame *f, unsigned idx)
{
    el2_exception_body(f, idx);
    fbshadow_poll();
    if (__builtin_expect(g_canary_on, 0))
        canary_poll();                  /* U-22: one bounded CRC slice per second, only with wel2.canary=1 */
    guard_poll();                       /* P-6: re-arm sources whose storm cool-down elapsed (a flag test when the guard is off) */
}

/* Identify this core among the redistributors and publish its index. */
static void bind_this_cpu(void)
{
    uint64_t mpidr;
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    unsigned idx = cpu_from_mpidr(mpidr);

    if (idx == ~0u)
        fatal_msg("MPIDR not found among the redistributors");
    __asm__ volatile("msr tpidr_el2, %0" : : "r"((uint64_t)idx));
}

/* What the guest reads in MIDR_EL1 / MPIDR_EL1 (VPIDR_EL2 / VMPIDR_EL2): the
 * physical values, so a PSCI MPIDR means the same to both sides. */
static void set_virtual_ids(void)
{
    uint64_t midr, mpidr;
    __asm__ volatile("mrs %0, midr_el1" : "=r"(midr));
    __asm__ volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    if (g_vmpidr_m1)                            /* T16d: the M1's MPIDR of this vCPU (bit 31 RES1, U = 0, MT = 0) */
        mpidr = wel2_vm1_mpidr(this_cpu());
    __asm__ volatile("msr vpidr_el2, %0; msr vmpidr_el2, %1; isb" : : "r"(midr), "r"(mpidr));
}

#ifdef WEL2_CHAIN
/* T7: wel2.guest=1|<hex entry>. The first guest is the EL1 test guest (el2/guest), not EDK2: x0 is the guest info block
 * (wel2_guest_info.h) instead of the FDT, and the entry is EDK2_ENTRY (value 1) or the given address. */
static bool g_guest_mode;
static uint64_t g_guest_entry;


/* The block is written at guest-physical address `at` (QEMU: the end of the hand-off buffer, 4 KB below the layer; M1:
 * the first 4 KB boundary above the guest image, wel2_guest_place.h): guest RAM the guest can read, within 64 MB of the
 * guest image (which it checks before it dereferences x0). */
static uint64_t write_guest_info(uint64_t at)
{
    struct wel2_guest_info *gi = (struct wel2_guest_info *)(uintptr_t)at;
    const char *name = g_plat->name;

    /* The guest must be able to read it: inside guest RAM, never a pointer into the layer's carve-out. */
    if (g_plat->m1_memory && (!guest_ram_contains(at) || !guest_ram_contains(at + sizeof(*gi) - 1)))
        fatal_msg("guest info block does not lie in guest RAM");
    memset(gi, 0, sizeof(*gi));
    gi->magic = WEL2_GINFO_MAGIC;
    gi->version = WEL2_GINFO_VERSION_1;
    gi->size = sizeof(*gi);
    for (unsigned i = 0; name[i] && i < sizeof(gi->platform) - 1; i++)
        gi->platform[i] = name[i];
    gi->gicd_base = g_gicd_ipa;
    gi->gicr_base = g_gicr_ipa;
    gi->gicr_stride = 0x20000;
    gi->ncores = g_ncpu < WEL2_GINFO_MAX_CORES ? g_ncpu : WEL2_GINFO_MAX_CORES;
    /* Hardware ladder (DESIGN 9): L3 = G1-G6, L4 = G1-G8, L5 and no step = all (G11, the final reset, always runs). */
    gi->checks = g_step == 3 ? (2u << WEL2_CHK_G6) - 2u : g_step == 4 ? (2u << WEL2_CHK_G8) - 2u : 0;
    gi->cpuif_mode = cpuif_mode();
    /* PAuth only when the layer really lets the guest use the keys; PPI 30 only where the platform raises it. */
    if ((g_hcr & (HCR_API | HCR_APK)) == (HCR_API | HCR_APK))
        gi->flags |= WEL2_GINFO_F_PAUTH;
    if (!g_plat->timer_resync)
        gi->flags |= WEL2_GINFO_F_NO_PTIMER;
    if (g_fb.fmt && g_fb_plan.mode != WEL2_FBM_LAYER) {          /* E9: the guest owns (part of) the panel: version 2 */
        gi->version = WEL2_GINFO_VERSION;
        gi->flags |= WEL2_GINFO_F_FB;
        gi->fb_base = g_fbs.on ? g_fbs.base : g_fb_plan.guest_base;       /* F-44: the shadow, an x8r8g8b8 buffer the layer converts */
        gi->fb_width = g_fb.width;
        gi->fb_height = g_fb_plan.guest_rows;
        gi->fb_stride = g_fb.stride;
        gi->fb_format = g_fb.fmt == WEL2_FB_X2R10G10B10 && !g_fbs.on ? WEL2_GFB_X2R10G10B10 : WEL2_GFB_X8R8G8B8;
        gi->fb_mode = g_fb_plan.mode;
        gi->fb_band_rows = g_fb_plan.band_rows;
    }
    for (unsigned i = 0; i < gi->ncores; i++)
        gi->mpidr[i] = wel2_aff_to_mpidr(g_vaff[i]);
    dcache_clean_range(gi, sizeof(*gi));
    return (uint64_t)(uintptr_t)gi;
}

/* M1-4: hand the machine to EDK2 (ArmVirtQemuKernel) at EL1, the way a boot loader
 * hands over to an arm64 Linux kernel (Linux arm64 booting.rst, entry state):
 *   x0 = physical address of the FDT, x1 = x2 = x3 = 0, MMU off, D-cache off,
 *   PSTATE.DAIF masked, the image 4 KB aligned at its load address.
 * Differences from the plain protocol: EDK2 is entered at EL1 (the layer owns EL2),
 * and the FDT is patched first (fdt.c): /memory loses the layer's carve-out, the PSCI
 * conduit becomes "hvc". The entry is the start of the EDK2 image, whose header
 * (code0 = "adr x1, .") tells the relocatable PrePi where it was loaded. */
/* TODO(T12, EDK2 hand-off on the M1; the test guest's M1 hand-off is m1_enter_guest, T7b): fdt_patch_for_guest(), EDK2_FDT_ADDR (= g_carve_base) and EDK2_ENTRY (= carve end + 0x80000)
 * are QEMU conventions (RAM starts at the carve-out, the FDT is copied to the RAM base, EDK2 sits behind a 2 MB block).
 * They do not describe the M1, where the carve-out is a 32 MB block inside the RAM and the guest sees RAM ranges
 * (g_guest_ram[]); the chain build is not an M1 build until that hand-off is redone. */
/* T7b: the EL1 test guest on the M1. No FDT is patched or copied (the guest needs only the info block; the EDK2 guest FDT is
 * T12). The host loader put the guest image at the start of its own 32 MB block inside guest RAM and passed
 * wel2.guest=0x<entry>; the layer reads the arm64 Image header at the entry, checks the placement (wel2_guest_place.h:
 * image inside ONE guest RAM range, 4 KB aligned entry, room for the info block above the image), writes the info block,
 * and enters the guest at EL1 with x0 = the block. Secondaries are started by the guest's own PSCI CPU_ON through the
 * M1 path. */
static void __attribute__((noreturn)) m1_enter_guest(void)
{
    struct wel2_guest_place gp;

    if (!g_guest_mode || !g_guest_entry)
        fatal_msg("M1: wel2.guest=0x<entry> is required (the EDK2 hand-off is T12)");
    uint64_t entry = g_guest_entry;

    if (!guest_ram_contains(entry) || (entry & 0xfff))
        fatal_msg("wel2.guest: entry is not 4 KB aligned guest RAM");
    hvc_clean_inv(entry, 0x40);                          /* the loader wrote it through the proxy, past our caches */
    if (*(volatile uint32_t *)(uintptr_t)(entry + 0x38) != 0x644d5241)
        fatal_msg("wel2.guest: no arm64 Image header at the guest entry");
    uint64_t image_size = *(volatile uint64_t *)(uintptr_t)(entry + 0x10);
    int rc = wel2_guest_place(g_guest_ram, g_nguest_ram, entry, image_size, sizeof(struct wel2_guest_info), &gp);

    if (rc != WEL2_GP_OK) {
        static const char *const why[] = {
            "ok", "wel2.guest: bad entry", "wel2.guest: bad image_size in the Image header (0 or above 32 MB)",
            "wel2.guest: entry is not in guest RAM", "wel2.guest: the image does not end inside the RAM range it starts in",
            "wel2.guest: no room for the info block above the guest image",
        };
        fatal_msg(why[(unsigned)rc < sizeof(why) / sizeof(why[0]) ? (unsigned)rc : 0]);
    }
    uint64_t info = write_guest_info(gp.info);

    put_kv("Watari EL2: M1 guest image at ", gp.entry);
    put_kv("Watari EL2:   image end = ", gp.image_end);
    put_kv("Watari EL2: guest info block at ", info);
    layer_checkpoint(WEL2_LCHK_ENTER_GUEST, "ENTER_GUEST");
    put_kv("Watari EL2: eret to the EL1 test guest, entry = ", entry);
    fb_handover();
    enter_el1(entry, 0, SPSR_EL1H_MASKED, g_hcr, info);
}

/* T12b/E6: the generalised hand-off (DESIGN watari-edk2-m1 3.3). wel2.abi=fdt: x0 = a guest FDT the layer BUILDS
 * (guest_fdt_build, include/wel2_fdt_build.h) from what it knows (the guest's RAM ranges, the vGIC windows, the cores),
 * not a patched copy of the loader's. The image entry is wel2.guest=0x<entry> (the bench: the EDK2 entry when absent;
 * the M1: required), 4 KB aligned; its arm64 Image header gives image_size, the FDT goes at entry + image_size rounded
 * up to 16 KB, the range that holds the entry is listed first and must hold the image, the FDT and PrePi's 64 MB UEFI
 * region (wel2_gfdt_place, host-tested). Entry state as everywhere: EL1h, MMU and caches off, DAIF masked, x0 = FDT. */
static bool g_abi_fdt;          /* wel2.abi=fdt */
static bool g_gfdt_build;       /* wel2.gfdt=build */
static bool g_test_badfbfmt;    /* wel2.test=badfbfmt (E11 bench): the guest FDT's framebuffer node gets a format nobody knows */
/* T21: wel2.ramdisk=0x<base>,0x<size> (DESIGN watari-winram 3.1): a RAM disk image the loader put into guest RAM. The guest
 * FDT gets /reserved-memory/ramdisk@<base> and /memory loses the range; stage 2 is not touched (it stays guest RAM). */
static uint64_t g_ramdisk_base, g_ramdisk_size;
static bool g_ramdisk_arg, g_ramdisk_bad;    /* given / malformed */

/* 0x<hex> or <hex> at *pp; advances *pp past the digits; false when there is no digit or more than 16. */
static bool parse_hex_arg(const char **pp, uint64_t *out)
{
    const char *q = *pp;
    uint64_t v = 0;
    unsigned nd = 0;

    if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X'))
        q += 2;
    for (; (*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'f') || (*q >= 'A' && *q <= 'F'); q++, nd++)
        v = v * 16 + (uint64_t)(*q <= '9' ? *q - '0' : (*q | 0x20) - 'a' + 10);
    if (nd == 0 || nd > 16)
        return false;
    *pp = q;
    *out = v;
    return true;
}

/* The whole value of "wel2.ramdisk=": <base>,<size> then a space or the end. */
static void parse_ramdisk_arg(const char *v)
{
    g_ramdisk_arg = true;
    if (!parse_hex_arg(&v, &g_ramdisk_base) || *v++ != ',' || !parse_hex_arg(&v, &g_ramdisk_size) || (*v && *v != ' '))
        g_ramdisk_bad = true;
}

static void __attribute__((noreturn)) chain_fdt(void)
{
    static struct wel2_range ranges[WEL2_MAX_GUEST_RANGES];
    static struct wel2_gfdt_place gp;
    struct wel2_gfdt_in gi;
    struct wel2_gfdt_fb gfb;
    uint64_t entry = g_guest_entry, image_size;
    uint32_t size = 0;
    unsigned n;

    if (g_plat->m1_memory ? !g_guest_entry : !g_gfdt_build)
        fatal_msg(g_plat->m1_memory ? "wel2.abi=fdt: wel2.guest=0x<entry> is required on the M1"
                                    : "wel2.abi=fdt on the bench needs wel2.gfdt=build");
    if (!entry)
        entry = EDK2_ENTRY;                                  /* the bench's EDK2 convention: behind the carve-out */
    if (!guest_ram_contains(entry) || (entry & 0xfff))
        fatal_msg("wel2.guest: entry is not 4 KB aligned guest RAM");
    hvc_clean_inv(entry, 0x40);                              /* the loader wrote it past our caches */
    if (*(volatile uint32_t *)(uintptr_t)(entry + 0x38) != 0x644d5241)
        fatal_msg("wel2.guest: no arm64 Image header at the guest entry");
    image_size = *(volatile uint64_t *)(uintptr_t)(entry + 0x10);
    n = guest_ranges(ranges);
    {
        static const char *const why[] = {
            "ok", "wel2.guest: bad entry", "wel2.guest: bad image_size in the Image header (0 or above 32 MB)",
            "wel2.guest: entry is not in guest RAM",
            "wel2.guest: the image and the guest FDT do not end inside the RAM range the image starts in",
            "wel2.guest: the first /memory range is below 128 MB, PrePi cannot work in it",
            "wel2.guest: the image is within 64 MB of the top of its range (PrePi's UEFI region): load it lower",
            "wel2.guest: too many RAM ranges",
        };
        int prc = 0;
        int rc = wel2_gfdt_place_ramdisk(ranges, n, entry, image_size, WEL2_GFDT_MAX, g_ramdisk_arg ? g_ramdisk_base : 0,
                                         g_ramdisk_arg ? g_ramdisk_size : 0, g_gran, &gp, &prc);

        /* T21 (DESIGN watari-winram 3.1, 3.3): a range the guest could not use or one that collides with the image and the FDT
         * is refused; otherwise it is cut out of the /memory pieces and the image is placed in what is left. */
        if (g_ramdisk_arg && g_ramdisk_bad)
            fatal_msg("wel2.ramdisk: expected 0x<base>,0x<size>");
        if (g_ramdisk_arg && !g_ramdisk_size)
            fatal_msg("wel2.ramdisk: zero base, size not above the 4 KB trailer, or the range wraps");
        if (rc == WEL2_RD_PLACE0 || rc == WEL2_RD_PLACE || rc == WEL2_RD_OK) {
            if (rc != WEL2_RD_OK)
                fatal_msg(why[(unsigned)prc < sizeof(why) / sizeof(why[0]) ? (unsigned)prc : 0]);
        } else {
            static const char *const rwhy[] = {
                "ok", "wel2.ramdisk: zero base, size not above the 4 KB trailer, or the range wraps",
                "wel2.ramdisk: base is not aligned to the granule, or size is not a multiple of 4 KB",
                "wel2.ramdisk: the range is not wholly inside one guest RAM range (layer, framebuffer or a hole in it?)",
                "wel2.ramdisk: the range overlaps the guest image or the guest FDT",
                "wel2.ramdisk: cutting the range out of the guest RAM leaves too many pieces",
                "wel2.ramdisk: placement failed",   /* WEL2_RD_PLACE, handled above: keeps the table index = code */
                "wel2.ramdisk: placement failed",   /* WEL2_RD_PLACE0, same */
                "wel2.ramdisk: size is not a multiple of 64 KiB (F-38)",
            };
            fatal_msg(rwhy[(unsigned)rc < sizeof(rwhy) / sizeof(rwhy[0]) ? (unsigned)rc : 0]);
        }
        if (g_ramdisk_arg) {
            put_kv("Watari EL2: ramdisk at ", g_ramdisk_base);
            put_kv("Watari EL2:   size = ", g_ramdisk_size);
        }
    }
    if (!gp.entry_2mb_aligned)
        puts_("Watari EL2: WARNING: wel2.guest is not 2 MB aligned (the arm64 boot protocol asks for it) [hypothesis: PrePi copes]\n");

    memset(&gi, 0, sizeof(gi));
    gi.platform = g_plat->name;
    gi.ranges = gp.ordered;
    gi.nranges = gp.n;
    gi.gicd_base = g_gicd_ipa;
    gi.gicr_base = g_gicr_ipa;
    gi.gicr_stride = 0x20000;
    gi.ncores = g_ncpu < WEL2_GFDT_MAX_CORES ? g_ncpu : WEL2_GFDT_MAX_CORES;
    for (unsigned i = 0; i < gi.ncores; i++)
        gi.mpidr[i] = wel2_aff_to_mpidr(g_vaff[i]);
    gi.msi_frame_base = g_plat->m1_memory && g_v2m_on ? V2M_T8103_BASE : 0;
    if (g_ramdisk_arg) {
        gi.ramdisk_base = g_ramdisk_base;
        gi.ramdisk_size = g_ramdisk_size;
    }
    if (g_pmlog_status == PMLOG_OK) {                        /* T16j: the ring is not memory: /reserved-memory/pmlog@<base>, no-map */
        gi.pmlog_base = g_pmlog_base;
        gi.pmlog_size = g_pmlog_size;
    }
    if (usb_windows_gfdt_fill(&gi.usb, &g_usb))              /* watari-usb G1b: /watari-usb (zero when wel2.usb is off: blob unchanged) */
        fatal_msg("guest FDT: bad wel2.usb state");
    if (spi_windows_gfdt_fill(&gi.spi, &g_spi))              /* watari-spi-kbd K-5: /watari-spi-kbd (zero when wel2.spi is off) */
        fatal_msg("guest FDT: bad wel2.spi state");
    gi.fb_mode = "none";                                     /* wel2.fb=layer: the framebuffer stays the layer's */
    if (g_fb.fmt && g_fb_plan.mode != WEL2_FBM_LAYER) {      /* E9: a simple-framebuffer node for the guest's part */
        gfb.base = g_fbs.on ? g_fbs.base : g_fb_plan.guest_base;           /* F-44: the shadow, format x8r8g8b8, the layer converts it */
        gfb.size = g_fb_plan.guest_bytes;
        gfb.width = g_fb.width;
        gfb.height = g_fb_plan.guest_rows;
        gfb.stride = g_fb.stride;
        gfb.format = g_fb.fmt == WEL2_FB_X2R10G10B10 && !g_fbs.on ? "x2r10g10b10" : "x8r8g8b8";
        gi.fb = &gfb;
        gi.fb_mode = g_fb_plan.mode == WEL2_FBM_BAND ? "band" : "guest";
    }
    if (guest_fdt_build((void *)(uintptr_t)gp.fdt, WEL2_GFDT_MAX, &gi, &size))
        fatal_msg("guest FDT: the builder refused the input or the result does not fit 32 KB");
    if (g_test_badfbfmt && gi.fb) {
        /* wel2.test=badfbfmt (E11 bench, negative test): the builder only accepts the two real formats, so the string of the
         * built node is overwritten in place with one the firmware does not know ("r5g6b5", zero padded: the property keeps
         * its length and stays NUL terminated). */
        uint8_t *f = (uint8_t *)(uintptr_t)gp.fdt;
        static const char f8[] = "x8r8g8b8", f10[] = "x2r10g10b10", bad[] = "r5g6b5";

        for (uint32_t i = 0; i + sizeof(f8) <= size; i++) {
            unsigned n = 0;

            if (f[i] != 'x')
                continue;
            for (unsigned k = 0; k < sizeof(f8) && f[i + k] == (uint8_t)f8[k]; k++)
                if (k == sizeof(f8) - 1)
                    n = sizeof(f8);
            for (unsigned k = 0; !n && i + k < size && k < sizeof(f10) && f[i + k] == (uint8_t)f10[k]; k++)
                if (k == sizeof(f10) - 1)
                    n = sizeof(f10);
            if (n) {
                memset(f + i, 0, n);
                memcpy(f + i, bad, sizeof(bad) - 1);
                break;
            }
        }
    }
    dcache_clean_range((const void *)(uintptr_t)gp.fdt, size);   /* EL2 wrote through its cacheable map; the guest reads with caches off */
    for (unsigned i = 0; i < gp.n; i++) {
        put_kv("Watari EL2: guest FDT /memory base = ", gp.ordered[i].base);
        put_kv("Watari EL2:   size = ", gp.ordered[i].size);
    }
    put_kv("Watari EL2: guest image at ", gp.entry);
    put_kv("Watari EL2:   image end = ", gp.image_end);
    put_kv("Watari EL2: guest FDT at ", gp.fdt);
    put_kn("Watari EL2:   built, ", size, " bytes\n");
    layer_checkpoint(WEL2_LCHK_ENTER_GUEST, "ENTER_GUEST");
    put_kv("Watari EL2: eret to the guest at EL1, entry = ", gp.entry);
    fb_handover();
    enter_el1(gp.entry, 0, SPSR_EL1H_MASKED, g_hcr, gp.fdt);
}

static void __attribute__((noreturn)) chain_to_edk2(uint64_t fdt)
{
    struct fdt_patch_info pi;

    /* EDK2's ArmGicV3 driver never does the GICR_WAKER handshake (it expects awake
     * redistributors, as left by TF-A or QEMU); a vCPU asleep in the model forwards
     * nothing and the first timer tick would be lost for good (F-21). The boot vCPU
     * (here) and each vCPU PSCI starts (el2_secondary_main) are handed over awake. */
    vgic_vcpu_wake(&g_vgic, this_cpu());
    if (g_ramdisk_arg && !g_abi_fdt)
        fatal_msg("wel2.ramdisk needs wel2.abi=fdt (and wel2.gfdt=build on the bench)");
    if (g_gfdt_build && !g_abi_fdt)
        fatal_msg("wel2.gfdt=build needs wel2.abi=fdt");
    if (g_vgicipa_moved && !(g_abi_fdt && g_gfdt_build) && !g_guest_mode)   /* the patched QEMU FDT would still say 0x08000000 */
        fatal_msg("wel2.vgicipa=m1 needs wel2.abi=fdt wel2.gfdt=build or the test guest (the guest must be told the moved windows)");
    if (!g_plat->m1_memory && g_nguest_ram && !g_abi_fdt)       /* the patched QEMU FDT would list the split holes as RAM */
        fatal_msg("wel2.split needs wel2.abi=fdt (and wel2.gfdt=build)");
    if (g_abi_fdt)
        chain_fdt();
    if (g_plat->m1_memory)
        m1_enter_guest();
    put_kv("Watari EL2: FDT from QEMU at ", fdt);
    if (!fdt || (fdt & 7) || fdt_check((void *)fdt))
        fatal_msg("x0 does not point to a valid FDT (is QEMU -kernel used?)");
    if (fdt_patch_for_guest((void *)fdt, g_carve_base, g_carve_size, g_ram_from_fdt ? g_ram_end : 0, &pi))
        fatal_msg("FDT is malformed, cannot patch it");
    if (!pi.mem_found || !pi.mem_patched)
        fatal_msg("FDT /memory not found or does not start at the layer's carve-out");
    if (!pi.psci_found)
        fatal_msg("FDT has no /psci/method");
    put_kv("Watari EL2: FDT /memory base now ", pi.mem_base_new);
    put_kv("Watari EL2: FDT /memory size now ", pi.mem_size_new);
    if (pi.mem_trimmed)
        put_kv("Watari EL2: FDT /memory trimmed to the mapped RAM end ", g_ram_end);
    puts_(pi.psci_patched ? "Watari EL2: FDT /psci method \"smc\" patched to \"hvc\"\n"
                           : "Watari EL2: FDT /psci method already \"hvc\"\n");
    if (pi.timer_found) {
        put_kv("Watari EL2: FDT timer INTID secure phys     = ", pi.timer_intid[0]);
        put_kv("Watari EL2: FDT timer INTID non-secure phys = ", pi.timer_intid[1]);
        put_kv("Watari EL2: FDT timer INTID virtual         = ", pi.timer_intid[2]);
    }
    /* Copy the patched FDT to the RAM base (EDK2_FDT_ADDR): EDK2 PrePi's debug
     * output reads the FDT there before it learns the real address (F-21). */
    uint32_t total = fdt_used_size((void *)fdt);
    put_kv("Watari EL2: FDT used bytes = ", total);
    if (total > ((uint64_t)(uintptr_t)__image_start - EDK2_FDT_ADDR - (g_guest_mode ? 0x1000 : 0)) || fdt < pi.mem_base_new)
        fatal_msg("FDT does not fit the hand-off buffer, or sits inside the layer's region");
    memcpy((void *)EDK2_FDT_ADDR, (void *)fdt, total);
    fdt_set_totalsize((void *)EDK2_FDT_ADDR, total);
    /* EL2 wrote through its cacheable map; the guest starts with MMU and caches off. */
    dcache_clean_range((void *)EDK2_FDT_ADDR, total);
    put_kv("Watari EL2: patched FDT copied to ", EDK2_FDT_ADDR);
    if (g_guest_mode) {
        uint64_t entry = g_guest_entry ? g_guest_entry : EDK2_ENTRY;

        if (!guest_ram_contains(entry) || (entry & 0xfff))
            fatal_msg("wel2.guest: entry is not 4 KB aligned guest RAM");
        if (*(volatile uint32_t *)(entry + 0x38) != 0x644d5241)
            fatal_msg("wel2.guest: no arm64 Image header at the guest entry");
        uint64_t info = write_guest_info((uint64_t)(uintptr_t)__image_start - 0x1000);

        put_kv("Watari EL2: guest info block at ", info);
        layer_checkpoint(WEL2_LCHK_ENTER_GUEST, "ENTER_GUEST");
        put_kv("Watari EL2: eret to the EL1 test guest, entry = ", entry);
        fb_handover();
        enter_el1(entry, 0, SPSR_EL1H_MASKED, g_hcr, info);
    }
    /* The plain EDK2 chain has no hand-over point (no info block, no built FDT): stage 2 was already built for wel2.fb. */
    if (g_fb_plan.mode != WEL2_FBM_LAYER)
        fatal_msg("wel2.fb=band|guest needs wel2.abi=fdt wel2.gfdt=build or the test guest (wel2.guest), not the plain EDK2 chain");
    uint32_t magic = *(volatile uint32_t *)(EDK2_ENTRY + 0x38);
    if (magic != 0x644d5241) {               /* "ARM\x64" */
        put_kv("Watari EL2: no arm64 Image header at EDK2 entry ", EDK2_ENTRY);
        put_kv("Watari EL2: found ", magic);
        fatal_msg("EDK2 image missing: add -device loader,file=QEMU_EFI-kernel.fd,addr=<carve end + 0x80000, 0x40280000 on QEMU>,force-raw=on");
    }
    layer_checkpoint(WEL2_LCHK_ENTER_GUEST, "ENTER_GUEST");
    put_kv("Watari EL2: eret to EDK2 at EL1, entry = ", EDK2_ENTRY);
    enter_el1(EDK2_ENTRY, 0, SPSR_EL1H_MASKED, g_hcr, EDK2_FDT_ADDR);
}
#endif

/* Boot arguments (/chosen/bootargs, QEMU -append), space separated:
 *   wel2.cpuif=hw|trap|trap-notc   mode of the virtual CPU interface (build default WEL2_CPUIF_TRAP_DEFAULT);
 *                        trap-notc = trap without ICH_HCR_EL2.TC (T6g). The M1 accepts trap and trap-notc only.
 *   wel2.ramdisk=0x<base>,0x<size>   (WEL2_CHAIN, needs wel2.abi=fdt) T21: a RAM disk image in guest RAM: guest FDT node + /memory cut-out
 *   wel2.pmlog=0x<base>,0x<size>   T16j: post-mortem log ring (el2/include/wel2_pmlog.h): 16 KB .. 64 MB inside guest RAM, 16 KB aligned; every console
 *                        line is also kept there and cleaned to memory; the range is cut out of the guest's RAM (stage 2 unmapped, /memory,
 *                        /reserved-memory/pmlog@<base>). Bad value: a WARNING line, no log, the boot goes on. Read back by watari-load.py --postmortem.
 *   wel2.vgicipa=m1|native   (QEMU bench, needs wel2.abi=fdt wel2.gfdt=build) T16b: the guest's vGIC distributor/redistributors at the M1
 *                        addresses (GICD 0xF_0000_0000, GICR 0xF_1000_0000: what the j293 ACPI tables say); QEMU's physical GIC is hidden by
 *                        stage-2 holes; every guest access traps to the vGIC model. No-op on the M1. Default native.
 *   wel2.vmpidr=m1|native    (QEMU bench with -smp 8 only) T16d: VMPIDR_EL2 of vCPU i = the M1's (E cores 0x80000000..3, P cores 0x80010100..3); the vGIC
 *                        (GICR_TYPER, ICC_SGI1R, IROUTER), the guest FDT/info block and PSCI CPU_ON/AFFINITY_INFO use them; the physical cores keep
 *                        QEMU's Aff0 0..7 (start.S stack slot = Aff0). No-op on the M1. Default native.
 *   wel2.hold=1          do not reset at the end of a step or of the guest (wel2.step=2, the guest's SYSTEM_RESET): paint the final
 *                        state, print the HOLD message and park, so the screen can be photographed (not wel2.step=1)
 *   wel2.hacr=<hex mask>   HACR_EL2 |= mask on every core (default on the M1: 0x100000000000000 = bit 56, routes the PMUv3 accesses to EL2; 0 = off; ignored off the M1)
 *   wel2.vpmu=percore|global[,nouser][,frq1][,n6][,src=pmc0|src=timer][,nosync][,hiwater][,run]   virtual PMU of catch mode (default global; PMCCNTR source: the M1's own cycle counter PMC0 on the M1, CNTPCT scaled to 1 GHz elsewhere; sync = every core starts at the boot core's value)
 *   wel2.catch=0|1|0x<mask>|pmu,dbg,impdef,actlr   catch mode (1 = all groups; mask bit0 PMU, bit1 debug, bit2 IMPDEF, bit3 ACTLR; default on the M1: pmu): trap PMU / debug / IMPLEMENTATION DEFINED registers and ACTLR_EL1 (HCR_EL2.TIDCP|TACR, MDCR_EL2.TPM|TPMCR|TDA|TDOSA|TDRA),
 *                        answer them RAZ/WI and log the first access of each distinct encoding (default: on on the M1, off on QEMU)
 *   wel2.tid3=1|0        HCR_EL2.TID3: emulate the ID register group, GIC forced to 1 (default: on on the M1, off on QEMU)
 *   wel2.step=N          hardware ladder rung (DESIGN 9), read by stage1.c; 1 resets after the relocation, 2 after checkpoint 5 (CPU_INIT),
 *                        3..5 select the guest's checks
 *   wel2.guard=on|off    P-6 pirq-guard storm limiter (el2/include/wel2_guard_cfg.h); default off on the M1, on on the QEMU bench platform
 *   wel2.lpi=off         do not expose LPIs/ITS (default: exposed when the physical GIC has them)
 *   wel2.trace=SKIP      log trapped GICD/GICR accesses after the first SKIP (M2 diagnostics)
 *   wel2.canary=1|0      U-22 layer canary (default 0): CRC32 of text, rodata and the stage-2 tables, re-checked 64 KB per second; LAYER CRC BAD on the panel (el2/include/wel2_canary.h)
 *   wel2.test=noeoi      test knob: LRs without EOI maintenance, only UIE refills them (#54) */
static bool arg_is(const char *p, const char *key)
{
    unsigned k = 0;

    while (key[k] && p[k] == key[k])
        k++;
    return !key[k] && (p[k] == 0 || p[k] == ' ');
}

static void parse_bootargs(uint64_t fdt)
{
    char args[256];
    const char *usb_err;          /* also the refusal text of the SPI and canary parsers */

    if (!fdt || (fdt & 7) || fdt_check((void *)fdt) || fdt_get_bootargs((void *)fdt, args, sizeof(args)) < 0)
        return;
    /* watari-usb G1b: the whole string, whatever the position. wel2.usb=host|dma and every malformed value stop the boot here. */
    usb_err = usb_windows_parse(args, &g_usb);
    if (usb_err)
        fatal_msg(usb_err);
    /* watari-spi-kbd K-5: the whole string too; a mode without its gate or power mask stops the boot here. */
    usb_err = spi_windows_parse(args, &g_spi);
    if (usb_err)
        fatal_msg(usb_err);
    /* watari-usb U-22: wel2.canary=1|0 (default off); wel2.canary.test=flip only in a WEL2_CANARY_TEST bench build. Bad value: fatal. */
    usb_err = canary_parse(args);
    if (usb_err)
        fatal_msg(usb_err);
    g_guard_arg = wel2_guard_parse(args);       /* P-6: wel2.guard=on|off, applied by guard_install() */
    for (const char *p = args; *p; p++) {
        if (p != args && p[-1] != ' ')
            continue;
        if (arg_is(p, "wel2.cpuif=trap")) {
            g_cpuif_trap = true;
            g_cpuif_notc = false;
        } else if (arg_is(p, "wel2.cpuif=trap-notc")) {
            g_cpuif_trap = true;
            g_cpuif_notc = true;
        } else if (arg_is(p, "wel2.hold=1")) {
            g_hold = true;
        } else if (arg_is(p, "wel2.tid3=1")) {
            g_tid3 = true;
        } else if (arg_is(p, "wel2.tid3=0")) {
            g_tid3 = false;
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'c' && p[6] == 'a' && p[7] == 't' &&
                   p[8] == 'c' && p[9] == 'h' && p[10] == '=') {
            uint32_t m;

            if (wel2_catch_parse(p + 11, &m, 0)) {
                g_catch_mask = m;
                g_catch = m != 0;
            } else {
                puts_("Watari EL2: WARNING: bad wel2.catch value (0|1|0x<mask>|pmu,dbg,impdef,actlr), keeping the default\n");
            }
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'v' && p[6] == 'p' && p[7] == 'm' &&
                   p[8] == 'u' && p[9] == '=') {
            uint32_t v;

            if (wel2_vpmu_parse(p + 10, &v, 0))
                g_vpmu = v;
            else
                puts_("Watari EL2: WARNING: bad wel2.vpmu value (percore|global[,nouser][,frq1][,n6][,src=pmc0|timer][,nosync][,hiwater][,run]), keeping the default\n");
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'h' && p[6] == 'a' && p[7] == 'c' &&
                   p[8] == 'r' && p[9] == '=') {
            uint64_t hm;

            if (wel2_hacr_parse(p + 10, &hm, 0))
                g_hacr = hm;
            else
                puts_("Watari EL2: WARNING: bad wel2.hacr value (hex mask, 0 = off), keeping the default\n");
        } else if (arg_is(p, "wel2.fbshadow=off")) {
            g_fbs.off = true;
        } else if (arg_is(p, "wel2.fbshadow=on")) {
            g_fbs.off = false;
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'f' && p[6] == 'b' && p[7] == 's' &&
                   p[8] == 'h' && p[9] == 'a' && p[10] == 'd' && p[11] == 'o' && p[12] == 'w' && p[13] == '=') {
            puts_("Watari EL2: WARNING: unknown wel2.fbshadow value (on or off), the shadow stays on\n");
        } else if (arg_is(p, "wel2.test=tcoff")) {
            g_test_tc = -1;
        } else if (arg_is(p, "wel2.test=tcon")) {
            g_test_tc = 1;
        } else if (arg_is(p, "wel2.lpi=off")) {
            g_lpi = false;
        } else if (arg_is(p, "wel2.aic=off")) {
            g_aic_allowed = false;
        } else if (arg_is(p, "wel2.cpuif=hw")) {
            /* DESIGN 5.4 / PLAN S12b: the hardware list-register mode is QEMU-only (the M1's ICH_VTR_EL2.SEIS = 1 erratum):
             * refused on the M1 with a log line, the mode stays trap. */
            if (g_plat->m1_memory)
                puts_("Watari EL2: wel2.cpuif=hw is refused on the M1 (SEIS erratum): the cpuif mode stays trap\n");
            else {
                g_cpuif_trap = false;
                g_cpuif_notc = false;
            }
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'c' &&
                   p[6] == 'p' && p[7] == 'u' && p[8] == 'i' && p[9] == 'f' && p[10] == '=') {
            /* trap, trap-notc and hw matched above; anything else is not silently ignored */
            puts_("Watari EL2: WARNING: unknown boot argument value, ignored: ");
            for (const char *q = p; *q && *q != ' '; q++)
                putc_(*q);
            puts_("\n");
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 't' &&
                 p[6] == 'r' && p[7] == 'a' && p[8] == 'c' && p[9] == 'e' && p[10] == '=') {
            g_trace_on = true;
            g_trace_skip = 0;
            for (const char *q = p + 11; *q >= '0' && *q <= '9'; q++)
                g_trace_skip = g_trace_skip * 10 + (unsigned)(*q - '0');
        } else if (arg_is(p, "wel2.test=noeoi")) {
            g_cpuif_noeoi = true;
        } else if (arg_is(p, "wel2.vgicipa=m1")) {
            g_vgicipa_m1 = true;
        } else if (arg_is(p, "wel2.vgicipa=native")) {
            g_vgicipa_m1 = false;
        } else if (arg_is(p, "wel2.vmpidr=m1")) {
            g_vmpidr_arg = true;
        } else if (arg_is(p, "wel2.vmpidr=native")) {
            g_vmpidr_arg = false;
#ifdef WEL2_CHAIN
        } else if (arg_is(p, "wel2.test=badfbfmt")) {
            g_test_badfbfmt = true;
        } else if (arg_is(p, "wel2.abi=fdt")) {
            g_abi_fdt = true;
        } else if (arg_is(p, "wel2.abi=info")) {
            g_abi_fdt = false;                       /* the default with wel2.guest: the test guest's info block */
        } else if (arg_is(p, "wel2.gfdt=build")) {
            g_gfdt_build = true;
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'r' && p[6] == 'a' &&
                   p[7] == 'm' && p[8] == 'd' && p[9] == 'i' && p[10] == 's' && p[11] == 'k' && p[12] == '=') {
            parse_ramdisk_arg(p + 13);
        } else if ((p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'a' &&
                    p[6] == 'b' && p[7] == 'i' && p[8] == '=') ||
                   (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'g' &&
                    p[6] == 'f' && p[7] == 'd' && p[8] == 't' && p[9] == '=')) {
            puts_("Watari EL2: WARNING: unknown boot argument value, ignored: ");
            for (const char *q = p; *q && *q != ' '; q++)
                putc_(*q);
            puts_("\n");
        } else if (p[0] == 'w' && p[1] == 'e' && p[2] == 'l' && p[3] == '2' && p[4] == '.' && p[5] == 'g' &&
                   p[6] == 'u' && p[7] == 'e' && p[8] == 's' && p[9] == 't' && p[10] == '=') {
            uint64_t v = 0;
            const char *q = p + 11;

            if (q[0] == '0' && (q[1] == 'x' || q[1] == 'X'))
                q += 2;
            for (; (*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'f') || (*q >= 'A' && *q <= 'F'); q++)
                v = v * 16 + (uint64_t)(*q <= '9' ? *q - '0' : (*q | 0x20) - 'a' + 10);
            g_guest_mode = true;
            g_guest_entry = v == 1 ? 0 : v;          /* 1 = on, default entry */
            put_kv("Watari EL2: wel2.guest parsed, value = ", v);
#endif
        }
    }
}

/* F-44: the framebuffer shadow. Called by the boot core after the boot arguments are read and before stage 2 is built, with the MMU on. When the guest is
 * handed (part of) an x2r10g10b10 panel it gets an x8r8g8b8 shadow in guest RAM instead (see wel2_fbshadow.h, docs/design/watari-el2/fb-shadow.md); an
 * x8r8g8b8 panel, wel2.fb=layer, wel2.fbshadow=off or no room: nothing changes (a WARNING says why when the shadow was wanted but cannot be had). Never fatal. */
void fbshadow_start(uint64_t fdt)
{
#ifdef WEL2_CHAIN
    struct wel2_range rs[WEL2_MAX_GUEST_RANGES], ex[5], cut[WEL2_MAX_GUEST_RANGES];
    struct wel2_fbs_place_in in;
    unsigned n, nex = 0, nc = 0;
    uint64_t base = 0, size = 0;

    if (!g_fb.fmt || g_fb.fmt != WEL2_FB_X2R10G10B10 || g_fb_plan.mode == WEL2_FBM_LAYER || (!g_abi_fdt && !g_guest_mode))
        return;                                       /* nothing to convert (or no way to tell the guest: the chain build stops on that later) */
    if (g_fbs.off) {
        puts_("Watari EL2: fb shadow off (wel2.fbshadow=off): the guest writes the x2r10g10b10 panel directly\n");
        return;
    }
    n = guest_ranges(rs);
    ex[nex].base = g_carve_base;
    ex[nex++].size = g_carve_size;
    if (g_ramdisk_arg && !g_ramdisk_bad && g_ramdisk_size) {
        ex[nex].base = g_ramdisk_base;
        ex[nex++].size = g_ramdisk_size;
    }
    if (g_pmlog_status == PMLOG_OK) {
        ex[nex].base = g_pmlog_base;
        ex[nex++].size = g_pmlog_size;
    }
    if (fdt && !(fdt & 7) && !fdt_check((void *)fdt)) {
        ex[nex].base = fdt;
        ex[nex++].size = fdt_totalsize((void *)fdt);
    }
    if (g_fake_fb_lo) {
        ex[nex].base = g_fake_fb_lo;
        ex[nex++].size = g_ram_end - g_fake_fb_lo;
    }
    in = (struct wel2_fbs_place_in){ rs, n, g_fb_plan.guest_bytes, 1ULL << g_gran, ex, nex, g_guest_entry ? g_guest_entry : (g_plat->m1_memory ? 0 : EDK2_ENTRY) };
    if (wel2_fbs_place(&in, &base, &size)) {
        puts_("Watari EL2: WARNING: fb shadow: no room in guest RAM clear of the layer, the RAM disk, the log ring and the EDK2 range: the guest writes the x2r10g10b10 panel directly (wrong colours)\n");
        return;
    }
    if (g_nguest_ram) {
        if (wel2_ranges_carve(g_guest_ram, g_nguest_ram, base, size, cut, WEL2_MAX_GUEST_RANGES, &nc) || !nc) {
            puts_("Watari EL2: WARNING: fb shadow: cutting it out of the guest RAM leaves too many pieces: the guest writes the x2r10g10b10 panel directly (wrong colours)\n");
            return;
        }
        for (unsigned i = 0; i < nc; i++)
            g_guest_ram[i] = cut[i];
        g_nguest_ram = nc;
    } else {
        g_fbs.hole = true;                            /* QEMU, one span: guest_ranges() and guest_ram_contains() leave it out */
    }
    g_fbs.base = base;
    g_fbs.size = size;
    g_fbs.width = g_fb.width;
    g_fbs.rows = g_fb_plan.guest_rows;
    g_fbs.stride = g_fb.stride;
    g_fbs.panel = g_fb_plan.guest_base;
    fbshadow_arm(base, size);
    put_kv("Watari EL2: fb shadow at ", base);
    put_kv("Watari EL2:   shadow size = ", size);
    put_kv("Watari EL2:   shadow stride = ", g_fbs.stride);
    put_kn("Watari EL2:   shadow rows = ", g_fbs.rows, "\n");
    puts_("Watari EL2:   shadow format = x8r8g8b8 (guest) -> x2r10g10b10 (panel), converted by the layer\n");
#else
    (void)fdt;
#endif
}

/* Per-core EL2 regime registers that change layout with HCR_EL2.E2H (Arm ARM D8.13, D24.2.37).
 * CPTR_EL2 with E2H = 1 uses the CPACR_EL1 layout: FPEN[21:20] = 0b11 (no FP/SIMD trap of EL1 and EL0; the
 * reset value is UNKNOWN and 0 would trap the guest's first FP instruction), ZEN[17:16] / SMEN[25:24] = 0b11
 * only where SVE / SME exist (the fields are RES0 otherwise); TCPAC, TAM, TTA = 0. With E2H = 0 the register is
 * left alone, as it always was (QEMU resets it to the no-trap value). */
static void regime_init_cpu(void)
{
    uint64_t pfr0, pfr1, cptr;

    if (!g_e2h)
        return;
    __asm__ volatile("mrs %0, id_aa64pfr0_el1" : "=r"(pfr0));
    __asm__ volatile("mrs %0, id_aa64pfr1_el1" : "=r"(pfr1));
    cptr = 3ULL << 20;
    if ((pfr0 >> 32) & 0xf)                      /* SVE */
        cptr |= 3ULL << 16;
    if ((pfr1 >> 24) & 0xf)                      /* SME */
        cptr |= 3ULL << 24;
    __asm__ volatile("msr cptr_el2, %0; isb" : : "r"(cptr));
}

/* #53: the stage-1 map is already on (start.S). Report the regime so the log proves it, and refuse to
 * continue without it (the locks and the unaligned-capable code depend on Normal memory). */
static void stage1_report(void)
{
    uint64_t sctlr, tcr, hcr;

    __asm__ volatile("mrs %0, sctlr_el2" : "=r"(sctlr));
    __asm__ volatile("mrs %0, tcr_el2" : "=r"(tcr));
    __asm__ volatile("mrs %0, hcr_el2" : "=r"(hcr));
    if ((sctlr & 0x1005) != 0x1005)
        fatal_msg("EL2 stage-1 MMU/caches are not on (SCTLR_EL2.M/C/I)");
    put_kv(g_gran == WEL2_GRAN_16K ? "Watari EL2: stage-1 on (identity, 16 KB, 36-bit), SCTLR_EL2 = "
                                   : "Watari EL2: stage-1 on (identity, 4 KB, 39-bit), SCTLR_EL2 = ", sctlr);
    put_kv("Watari EL2:   TCR_EL2 = ", tcr);
    put_kv("Watari EL2:   HCR_EL2.E2H = ", (hcr >> 34) & 1);
    if (((hcr >> 34) & 1) != (g_e2h ? 1u : 0u))
        fatal_msg("HCR_EL2.E2H on this core differs from the value the stage-1 map was built for");
    if (g_e2h_stuck)
        puts_("Watari EL2:   E2H = 0 was requested but the bit is stuck at 1 (the M1 case): running with E2H = 1\n");
    if (g_gran_fallback)
        puts_("Watari EL2:   the requested translation granule is not implemented: using the other one\n");
    if (g_plat->m1_memory)
        put_kv("Watari EL2: platform = M1, guest RAM ranges = ", g_nguest_ram);
    put_kv("Watari EL2: layer image (PIE, relocated) at ", g_layer_base);
    put_kv("Watari EL2:   carve-out base = ", g_carve_base);
    put_kv("Watari EL2:   carve-out size = ", g_carve_size);
    put_kv(g_ram_from_fdt ? "Watari EL2: RAM from the FDT /memory node, base " : "Watari EL2: no usable FDT /memory node: default RAM, base ", g_ram_base);
    put_kv("Watari EL2:   RAM end = ", g_ram_end);
}

/* Does the CPU implement pointer authentication? ID_AA64ISAR1_EL1: APA [7:4] / API [11:8] (address, architected /
 * implementation defined algorithm), GPA [27:24] / GPI [31:28] (generic); ID_AA64ISAR2_EL1: GPA3 [11:8] / APA3 [15:12]
 * [hypothesis: Arm ARM field positions from memory; the guest's G3 reads the same fields]. DESIGN 5.1 decision: when
 * it does, the guest gets the keys and the instructions (HCR_EL2.API | APK), on every platform. */
static bool cpu_has_pauth(void)
{
    uint64_t isar1, isar2;

    __asm__ volatile("mrs %0, id_aa64isar1_el1" : "=r"(isar1));
    __asm__ volatile("mrs %0, id_aa64isar2_el1" : "=r"(isar2));
    return ((isar1 >> 4) & 0xff) || ((isar1 >> 24) & 0xff) || ((isar2 >> 8) & 0xff);   /* ISAR2: GPA3 [11:8], APA3 [15:12] */
}

/* ---- EL2 main ---------------------------------------------------------------- */
void __attribute__((noreturn)) el2_main(uint64_t fdt)
{
    uint64_t el, vbar;
    __asm__ volatile("mrs %0, CurrentEL" : "=r"(el));
    __asm__ volatile("mrs %0, vbar_el2" : "=r"(vbar));

    checkpoint(WEL2_LCHK_STAGE1_ON);    /* checkpoint 1: s1_enable returned, the MMU and caches are on (before any text) */
    pmlog_start();                      /* T16j: wel2.pmlog=: from here on every line is also kept in the ring (no-op without it) */
    puts_("Watari EL2: hello from EL2\n");
    if (g_con_s5l_base) {
        put_kv("Watari EL2: console = Apple S5L UART at ", g_con_s5l_base);
        put_kv("Watari EL2:   window size = ", g_con_s5l_size);
    }
    if (g_fb.fmt) {                     /* geometry only; nothing else of the FDT is ever printed */
        put_kv("Watari EL2: framebuffer at ", g_fb.base);
        put_kn("Watari EL2:   width  = ", g_fb.width, " pixels\n");
        put_kn("Watari EL2:   height = ", g_fb.height, " pixels\n");
        put_kn("Watari EL2:   stride = ", g_fb.stride, " bytes\n");
        puts_(g_fb.fmt == WEL2_FB_X2R10G10B10 ? "Watari EL2:   format = x2r10g10b10\n"
                                               : "Watari EL2:   format = x8r8g8b8\n");
        if (g_fb_fake)
            puts_("Watari EL2:   bench panel: a block of RAM (wel2.fakefb), not in the guest's memory map\n");
        puts_(g_fb_plan.mode == WEL2_FBM_BAND ? "Watari EL2:   wel2.fb = band\n" :
              g_fb_plan.mode == WEL2_FBM_GUEST ? "Watari EL2:   wel2.fb = guest\n" : "Watari EL2:   wel2.fb = layer\n");
        if (g_fb_plan.mode != WEL2_FBM_LAYER) {
            put_kn("Watari EL2:   band rows = ", g_fb_plan.band_rows, " (the layer's, unmapped for the guest)\n");
            put_kv("Watari EL2:   guest part at ", g_fb_plan.guest_base);
            put_kn("Watari EL2:   guest rows = ", g_fb_plan.guest_rows, "\n");
        }
    }
    stage1_report();
    put_kv("Watari EL2: CurrentEL = ", el >> 2);
    put_kv("Watari EL2: VBAR_EL2  = ", vbar);
    if (g_step) {
        put_kv("Watari EL2: boot argument wel2.step = ", g_step);
        if (g_step == 1)                /* stage1.c would have reset: no watchdog node on this machine, so stop here */
            fatal_msg("wel2.step=1: the early reset did not happen (no watchdog node in the FDT?)");
    }
    layer_checkpoint(WEL2_LCHK_RELOCATED, "RELOCATED");      /* 0 and 1 were painted before the first text; logged now */
    layer_checkpoint(WEL2_LCHK_STAGE1_ON, "STAGE1_ON");
    layer_checkpoint(WEL2_LCHK_BANNER, "BANNER");

    /* Cores = redistributor frames (GICR_TYPER walk); vCPU i = core i. */
    regime_init_cpu();
    g_ncpu = g_plat->discover_cpus();
    bind_this_cpu();
    put_kv("Watari EL2: cores (redistributors) = ", g_ncpu);
    for (unsigned i = 0; i < g_ncpu; i++)
        g_pcpu[i].state = CPU_ST_OFF;
    g_pcpu[this_cpu()].state = CPU_ST_ON;      /* the cold-boot core is ON */
    layer_checkpoint(WEL2_LCHK_DISCOVER, "DISCOVER");

    /* HCR_EL2: RW=1 (EL1 is AArch64), IMO/FMO/AMO=1 (physical IRQ/FIQ/SError
     * routed to EL2, as designed). E2H as stage1.c left it on this core (1 on the M1; the guest then runs
     * with TGE=0 at EL1, its exceptions and the HVC/SMC/IRQ paths are the same); VM=1 since M1-1 (stage-2
     * with the GIC windows unmapped). M1-4 chain build: TSC=1 (EL1 SMC trapped). */
    /* E9: wel2_s2_map_fb uses stage-2 MemAttr 0b0101 (Normal NC), which is the encoding only while HCR_EL2.FWB (bit 46) is 0:
     * with FWB = 1 the field means something else. g_hcr never sets it; the assert keeps it so. */
    _Static_assert(!((HCR_RW | HCR_IMO | HCR_FMO | HCR_AMO | HCR_VM | HCR_E2H) & (1ULL << 46)), "HCR_EL2.FWB must stay 0 (stage-2 MemAttr encoding)");
    g_hcr = HCR_RW | HCR_IMO | HCR_FMO | HCR_AMO | HCR_VM | (g_e2h ? HCR_E2H : 0);
#ifdef WEL2_CHAIN
    g_hcr |= HCR_TSC;
#endif
    if (g_plat->m1_memory) {
        /* DESIGN 5.4 / 5.1: the M1 runs a trap mode (SEIS erratum: trap or trap-notc) and needs VHE (E2H stuck at 1). */
        if (!g_e2h)
            fatal_msg("M1 platform without HCR_EL2.E2H: the layer cannot run here");
        g_cpuif_trap = true;
        g_catch = true;                         /* M3a: bootmgr's UNDEF at EL1 was invisible; wel2.catch=0 overrides */
        g_hacr = WEL2_HACR_PMU;                 /* HACR_EL2[56]: the PMUv3 accesses trap to EL2 instead of UNDEF at EL1 [hypothesis]; wel2.hacr=0 overrides */
        g_catch_mask = WEL2_CATCH_G_PMU;        /* real M1: debug / ACTLR / IMPDEF registers exist and must reach the hardware (RAZ/WI broke Windows) */
        g_vpmu_m1 = true;                       /* wel2.vpmu src default = pmc0 (docs/design/watari-el2/pmc0-vpmu.md); QEMU keeps the timer source and never touches the Apple registers */
        g_tid3 = true;                          /* DESIGN 5.4: EDK2's GIC code and Windows read ID_AA64PFR0_EL1.GIC; wel2.tid3=0 overrides */
    }
    parse_bootargs(fdt);
    g_vgicipa_moved = plat_vgic_windows(g_plat, g_vgicipa_m1, &g_gicd_ipa, &g_gicr_ipa);
    if (g_vgicipa_moved)
        put_kv("Watari EL2: wel2.vgicipa=m1: guest vGIC distributor at ", g_gicd_ipa);
    else if (g_vgicipa_m1)
        puts_("Watari EL2: wel2.vgicipa=m1: the platform's windows already are the M1's, nothing to move\n");
    /* T16d: the guest-visible affinities. Identity unless wel2.vmpidr=m1 (QEMU bench with -smp 8 only). */
    for (unsigned i = 0; i < g_ncpu; i++)
        g_vaff[i] = g_pcpu[i].aff;
    if (g_vmpidr_arg) {
        uint32_t paff[MAX_CPUS];

        if (g_plat->m1_memory) {
            puts_("Watari EL2: wel2.vmpidr=m1: the real M1 already has these MPIDRs, nothing to do\n");
        } else {
            for (unsigned i = 0; i < g_ncpu; i++)
                paff[i] = g_pcpu[i].aff;
            if (!wel2_vm1_phys_ok(paff, g_ncpu))
                fatal_msg("wel2.vmpidr=m1 needs QEMU -smp 8 with Aff0 = 0..7 in one cluster");
            for (unsigned i = 0; i < g_ncpu; i++)
                g_vaff[i] = wel2_vm1_aff(i);
            g_vmpidr_m1 = true;
            g_core_idx8 = 1;                            /* start.S core_sp: stack slot = Aff0 (secondaries read it with the MMU off) */
            __asm__ volatile("dsb sy; dc civac, %0; dsb sy" : : "r"(&g_core_idx8) : "memory");
            put_kv("Watari EL2: wel2.vmpidr=m1: the guest sees the M1's MPIDRs; cores = ", g_ncpu);
        }
    }
    /* T6g: pointer authentication (DESIGN 5.1) and the ID register group (DESIGN 5.4). */
    if (cpu_has_pauth()) {
        g_hcr |= HCR_API | HCR_APK;
        puts_("Watari EL2: CPU implements pointer authentication: HCR_EL2.API|APK set, the guest owns the keys\n");
    }
    if (g_tid3) {
        g_hcr |= HCR_TID3;
        puts_("Watari EL2: HCR_EL2.TID3 set: ID registers emulated, ID_AA64PFR0_EL1.GIC presented as 1\n");
    }
    if (g_hacr && !g_plat->m1_memory) {
        puts_("Watari EL2: WARNING: wel2.hacr ignored: HACR_EL2 is only programmed on the M1 (QEMU has none)\n");
        g_hacr = 0;
    }
    if (g_hacr && !g_catch) {
        wel2_fb_catch_enable(&g_fb);
        catch_cpu_init(true);                   /* HACR only (wel2.catch=0): no trap bits, the PMU group is answered when it arrives */
    }
    if (g_catch) {
        g_hcr |= wel2_catch_hcr_bits(g_catch_mask);
        wel2_fb_catch_enable(&g_fb);            /* no-op when stage1.c already decided (it may have declined: then no area, logging stays) */
        puts_("Watari EL2: catch mode on: the enabled groups are caught (RAZ/WI), HCR_EL2.TIDCP|TACR as the mask says\n");
        catch_cpu_init(true);
    }
    vgic_setup(fdt);
    pirq_vcpu_on(&g_pirq, this_cpu());          /* the cold-boot core can take SPIs */
    layer_checkpoint(WEL2_LCHK_IRQ_READY, "IRQ_READY");
    /* PLAN S13: platform init (the interrupt controller's shared part, the Apple FIQ module / GIC cpu interface, the
     * WHOAMI check) comes before the guest stage 2 (it needs none of it; it only was written after it) = 5. */
    g_plat->init_boot();
    if (g_plat->init_cpu(this_cpu()))
        fatal_msg("AIC: WHOAMI of the boot core differs from its index");
    layer_checkpoint(WEL2_LCHK_CPU_INIT, "CPU_INIT");
    if (g_step == 2) {                          /* rung L2 (DESIGN 9): the layer alone, then the watchdog */
        puts_("Watari EL2: wel2.step=2: platform and interrupt controller are up, resetting the machine\n");
        layer_reset(false);                     /* wel2.hold=1: stay on the screen instead */
    }
    fbshadow_start(fdt);                        /* F-44: carve the framebuffer shadow out of the guest RAM before stage 2 is built */
    stage2_init();
    stage2_enable();
    canary_start(s2_pool, s2_pt.used * (1u << g_gran));   /* U-22: the stage-2 tables are final here (stage2_init is the only writer) */
    set_virtual_ids();
    puts_("Watari EL2: stage-2 on (identity, GICD/GICR unmapped), vGIC ready\n");
    layer_checkpoint(WEL2_LCHK_STAGE2_ON, "STAGE2_ON");
    cpuif_init(&g_vgic);
    puts_("Watari EL2: physical GIC owned by EL2, virtual CPU interface on\n");
    layer_checkpoint(WEL2_LCHK_CPUIF, "CPUIF");
#ifdef WEL2_CHAIN
    chain_to_edk2(fdt);
#else
    (void)fdt;
    layer_checkpoint(WEL2_LCHK_ENTER_GUEST, "ENTER_GUEST");
    puts_("Watari EL2: eret to EL1h payload\n");
    enter_el1((uint64_t)el1_main, (uint64_t)__el1_stack_top, SPSR_EL1H_MASKED, g_hcr, 0);
#endif
}

/* Cores 1..n: started by PSCI CPU_ON through the firmware (secondary_entry in
 * start.S, EL2, MMU off). Same per-core setup as the boot core, then ERET to
 * the entry point the guest asked for, x0 = context_id (PSCI 6.4.3). */
void __attribute__((noreturn)) el2_secondary_main(void)
{
    bind_this_cpu();
    unsigned me = this_cpu();

    {
        uint64_t sctlr;

        __asm__ volatile("mrs %0, sctlr_el2" : "=r"(sctlr));
        if ((sctlr & 0x1005) != 0x1005)
            fatal_msg("secondary core: EL2 stage-1 MMU/caches are not on");
    }
    regime_init_cpu();
    stage2_enable();
    set_virtual_ids();
    if (g_plat->init_cpu(me))
        fatal_msg("AIC: WHOAMI of a secondary core differs from its index");
    cpuif_init_cpu();
    if (g_catch || g_hacr)
        catch_cpu_init(false);

    big_lock();
#ifdef WEL2_CHAIN
    vgic_vcpu_wake(&g_vgic, me);               /* same hand-off contract as the boot vCPU */
#endif
    uint64_t entry = g_pcpu[me].entry, ctx = g_pcpu[me].ctx;
    if (g_plat->cpu_arrive && !g_plat->cpu_arrive(me, &entry, &ctx)) {
        big_unlock();                          /* T6f: a core nobody CPU_ON'ed (stray start) must not enter a guest */
        fatal_msg("secondary core started without a CPU_ON (stray start)");
    }
    g_pcpu[me].state = CPU_ST_ON;
    pirq_vcpu_on(&g_pirq, me);                 /* SPIs the guest routed here come back */
    put_kn("Watari EL2: cpu ", me, " up at EL2, eret to the guest entry point\n");
    big_unlock();
    /* No flush needed here: interrupts sent while ON_PENDING are delivered on
     * this core's first trap/IRQ, and the guest enables its CPU interface only
     * after it runs. */
    enter_el1(entry, 0, SPSR_EL1H_MASKED, g_hcr, ctx);
}
