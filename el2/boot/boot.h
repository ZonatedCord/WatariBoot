/* SPDX-License-Identifier: MIT */
/* Watari EL2 boot spike: shared declarations (M1-3). */
#ifndef WEL2_BOOT_H
#define WEL2_BOOT_H

#include "wel2_coreidx.h"
#include <stdbool.h>
#include <stdint.h>
#include "wel2_vgic.h"
#include "wel2_pirq.h"
#include "wel2_fb.h"
#include "wel2_fbshadow.h"
#include "wel2_maps.h"
#include "fdt_m1.h"
#include "wel2_chk.h"
#include "wel2_diag.h"

/* QEMU virt GICv3 windows (hw/arm/virt.c memmap). */
#define GICD_PHYS   0x08000000UL
#define GICD_SIZE   0x10000UL
#define GICR_PHYS   0x080A0000UL   /* redistributor frame of CPU 0 (RD_base) */
#define GICR_STRIDE 0x20000UL      /* RD_base + SGI_base frames */
#define MAX_CPUS    VGIC_MAX_VCPUS
_Static_assert(MAX_CPUS == WEL2_NSTACKS, "one EL2 stack slot per vCPU/core (wel2_coreidx.h)");
/* Guest RAM (QEMU virt, up to -m 2G) and, in the M1-4 chain build, the part of it
 * the layer keeps for itself: the first g_carve_size of RAM, cut off the FDT
 * /memory node (INTERFACES 3.2). Inside it, [RAM base, layer image) is the FDT
 * hand-off buffer (mapped, read by the guest) and [layer image, carve end) is the
 * layer (image + stacks, unmapped in stage 2).
 * The patched FDT is copied to the RAM base: EDK2's early DebugLib reads it at
 * PcdDeviceTreeInitialBaseAddress = 0x40000000 (F-21). EDK2 itself is loaded right
 * after the carve-out, at the address an arm64 Image with text_offset 0x80000 would
 * have there. */
/* T6a: the image is position independent, so nothing here is a link-time constant any more. stage1_build() (MMU off,
 * boot core) fills these from the run-time address of _start; read by everyone after. QEMU: the layer is loaded at
 * RAM base + 0x80000, the carve-out is the 2 MB block that contains it. The M1 uses a larger block (design D 2.3). */
#define WEL2_CARVE_SIZE_QEMU 0x200000ULL    /* default g_carve_size */
#define WEL2_CARVE_SIZE_M1   0x2000000ULL   /* the M1 (T6c): one 32 MB block, 32 MB aligned (design D 2.3), anywhere in the RAM */
extern uint64_t g_layer_base;               /* run-time address of _start (16 KB aligned) */
extern uint64_t g_carve_base, g_carve_size; /* [g_carve_base, +g_carve_size): FDT hand-off buffer + the layer */
#define EDK2_FDT_ADDR    (g_carve_base)
#define EDK2_ENTRY       (g_carve_base + g_carve_size + 0x80000ULL)
#define PL031_PHYS  0x09010000UL   /* QEMU virt RTC, SPI 2 = INTID 34 */

/* Exception frame saved by start.S (layout fixed there). */
struct frame {
    uint64_t x[31];
    uint64_t esr, elr, spsr, far;
};

/* Per physical core == per vCPU (the vCPU index is the core index). */
#define CPU_ST_ON         0   /* values are the PSCI AFFINITY_INFO results */
#define CPU_ST_OFF        1
#define CPU_ST_ON_PENDING 2
struct pcpu {
    volatile int state;      /* CPU_ST_* ; protected by the big lock */
    uint64_t entry, ctx;     /* guest entry point and context_id (CPU_ON) */
    uint32_t aff;            /* Aff3.Aff2.Aff1.Aff0 packed, as GICR_TYPER[63:32] */
    uint64_t gicr;           /* physical RD_base of this core's redistributor */
};
extern struct pcpu g_pcpu[MAX_CPUS];
extern unsigned g_ncpu;
/* T16d (QEMU bench, wel2.vmpidr=m1): the guest sees the M1's eight MPIDRs. g_vmpidr_m1 false = everything below is the identity (default, and
 * always on plat_m1). g_vaff[i] = packed Aff3.Aff2.Aff1.Aff0 the guest sees for vCPU i (== g_pcpu[i].aff when off); g_core_idx8 (start.S) selects
 * the flat Aff0 stack-slot rule for the 8 QEMU cores. include/wel2_vmpidr.h. */
extern bool g_vmpidr_m1;
extern uint32_t g_vaff[MAX_CPUS];
extern volatile uint64_t g_core_idx8;
extern struct vgic g_vgic;
extern uint64_t g_hcr;
extern bool g_cpuif_noeoi;         /* test knob wel2.test=noeoi: LRs without EOI maintenance */
extern bool g_trace_on;          /* main.c: wel2.trace diagnostics */
extern bool g_cpuif_trap;          /* cpuif.c: TRAP_EMULATE (true) or HW list registers */
unsigned cpuif_mode(void);         /* cpuif.c: WEL2_CPUIF_HW / _TRAP / _TRAP_NOTC */
extern int g_test_tc;              /* cpuif.c: test knob, see there */
extern bool g_cpuif_notc;          /* cpuif.c: with g_cpuif_trap, the TC registers (PMR, CTLR, RPR) go to the hardware (trap-notc) */
extern unsigned g_step;            /* stage1.c: wel2.step=N (0 = none): the hardware ladder rung, DESIGN 9 */
extern bool g_tid3;                /* idreg.c: HCR_EL2.TID3 set */
extern unsigned g_idreg_n;         /* idreg.c: ID-register reads emulated */
bool idreg_trap(struct frame *f);  /* idreg.c: a trapped read of the TID3 group (EC 0x18) */
extern uint32_t g_vpmu;            /* catch.c: wel2.vpmu flags (WEL2_VPMU_*) */
extern bool g_vpmu_m1;             /* catch.c: the M1 platform (the Apple PMU registers exist; default PMCCNTR source = PMC0). Set by main.c */
extern uint32_t g_catch_mask;      /* catch.c: enabled groups (WEL2_CATCH_G_*), 0 when g_catch is false */
extern bool g_catch;               /* catch.c: wel2.catch=1 (default on the M1): HCR_EL2.TIDCP|TACR and MDCR_EL2 trap bits set */
struct wel2_stats;
extern uint64_t g_hacr;           /* catch.c: wel2.hacr mask ORed into HACR_EL2 on every core (M1 default 1<<56), 0 = HACR never touched */
bool catch_trap_ec3f(struct frame *f);   /* catch.c: an EC 0x3F (IMPLEMENTATION DEFINED) exception: the PMUv3 access routed by HACR_EL2[56], ISS from AFSR1_EL2 */
bool wel2_inject_undef(struct frame *f);  /* inject_undef.c: bench-only wel2.vpmu=undef, reflect the trapped access to guest EL1 as UNDEFINED */
bool catch_trap(struct frame *f);  /* catch.c: a trapped PMU/debug/IMPDEF/ACTLR_EL1 access (EC 0x18): RAZ/WI + one log line per encoding */
void catch_cpu_init(bool log);     /* catch.c: MDCR_EL2 |= trap bits, every core before it enters the guest */
uint64_t hvc_guest_exc_count(void);   /* main.c: WEL2_REPORT_EXC calls so far (only the first 8 were printed) */
void catch_stats(void);
extern struct wel2_psci_rec g_psci_rec;   /* psci.c: every guest PSCI call, under the big lock (INTERFACES 7.6) */
void diag_tick(bool force);        /* catch.c: refresh the PSCI / IRQ panel rows (rate limited, no-op without the catch area) */
void diag_stats(void);             /* catch.c: the two rows as text, in the final statistics */            /* catch.c: summary + one line per distinct encoding (cpuif_stats) */
void catch_stats_fill(struct wel2_stats *out);

/* main.c: UART, locks and per-core helpers. */
void putc_(char c);
struct wel2_uart;
extern struct wel2_uart g_con;       /* util.c: the console (PL011 until con_select_s5l) */
void con_select_s5l(uint64_t base);
void con_select_none(void);                  /* util.c: null console (the M1 without a UART node) */
extern uint64_t g_con_s5l_base, g_con_s5l_size;   /* stage1.c: S5L UART window from the FDT, 0 = none */  /* switch the console to the Apple S5L UART at base (MMU may be off) */
void puts_(const char *s);
void console_bytes(const uint8_t *b, unsigned n);   /* util.c: WEL2_CONSOLE_WRITE sink: raw to the UART, printable to the framebuffer */
/* Framebuffer output (T5b, util.c): g_fb is set by stage1_build from the FDT (fmt NONE = no framebuffer, every call
 * a no-op). putc_/puts_ mirror to it. checkpoint(n) paints square n green (reached), checkpoint_state(n, s) with
 * s = 0 running / 1 pass / 2 fail, checkpoint_fail() repaints the current one red. All use aligned 32-bit stores
 * only and need no stack-heavy or lock-taking code, so they run with the MMU off. */
extern struct wel2_fb g_fb;
extern bool g_fb_mute;                       /* util.c: text to the UART only, not to the panel */
extern bool g_summary_on_panel;              /* util.c: the guest's SUMMARY block is on the panel (main.c sets it) */
void checkpoint(unsigned n);
void checkpoint_state(unsigned n, unsigned state);
void checkpoint_fail(void);
extern struct wel2_fb_plan g_fb_plan;        /* stage1.c: E9, what the guest gets of the panel (mode layer = nothing) */
extern uint64_t g_fake_fb_lo;                /* stage1.c: bench fake panel [lo, RAM end), 0 = none */
extern bool g_fb_fake;
uint64_t guest_ram_span_end(void);          /* stage1.c: end of the QEMU guest RAM span (below the fake panel when there is one) */
void fb_handover(void);                      /* stage1.c: E9, the switch at the eret (no-op for wel2.fb=layer) */
extern bool g_hold;                           /* main.c: wel2.hold=1, stop on the screen instead of resetting */
void layer_reset(bool locked) __attribute__((noreturn));   /* main.c: the guest's / the ladder's reset, or the hold with wel2.hold=1 */
void layer_checkpoint(unsigned n, const char *name);   /* main.c: paint square n and log one line (MMU on) */
#if !__STDC_HOSTED__                          /* util.c provides these for the layer; the host tests have libc */
void *memcpy(void *d, const void *s, unsigned long n);
void *memset(void *d, int c, unsigned long n);
#endif
void dcache_clean_range(const void *p, unsigned long n);
void puthex(uint64_t v);
void put_kv(const char *k, uint64_t v);
void put_kn(const char *pre, unsigned n, const char *post);  /* one atomic line */
unsigned this_cpu(void);                     /* TPIDR_EL2 */
void big_lock(void);                         /* serialises all EL2 shared state */
void big_unlock(void);
void enter_el1(uint64_t entry, uint64_t sp, uint64_t spsr, uint64_t hcr, uint64_t x0)
    __attribute__((noreturn));
/* Build defaults of the two M1 switches, overridden by the boot arguments wel2.e2h=0|1 and wel2.gran=4k|16k
 * (stage1.c). 1 / 16 KB is what the real M1 needs (E2H stuck at 1, 16 KB translation granule only). */
#ifndef WEL2_DEF_E2H
#define WEL2_DEF_E2H 1
#endif
#ifndef WEL2_DEF_GRAN
#define WEL2_DEF_GRAN 14              /* 12 = 4 KB, 14 = 16 KB */
#endif
extern unsigned g_gran;                      /* translation granule shift of the stage-1 and stage-2 maps */
extern bool g_e2h;                           /* HCR_EL2.E2H the layer runs with */
extern bool g_e2h_stuck;                     /* wel2.e2h=0 was asked and the bit reads 1 (the M1) */
extern bool g_gran_fallback;                 /* the requested granule is not implemented, the other is used */
void stage1_build(uint64_t fdt);             /* stage1.c: boot core, MMU off; fdt = x0 from the loader */
/* Guest RAM [g_ram_base, g_ram_end) as the FDT /memory node describes it (stage1.c). Without a
 * usable node: the old fixed map, 0x40000000-0x13fffffff (a -m 4G machine). g_ram_from_fdt says which. */
extern uint64_t g_ram_base, g_ram_end;
extern bool g_ram_from_fdt;
/* T6c: the FDT lists the platform switch was taken from (stage1.c; valid when g_plat is plat_m1) and the guest's RAM
 * as ranges. M1: usable[] minus the layer's block, rounded inward to 32 MB (WEL2_M1_S2_ALIGN): the guest stage 2 maps
 * exactly these. QEMU: empty, the guest RAM is the single range [g_ram_base, g_ram_end). g_ram_base / g_ram_end are
 * then the lowest start and the highest end of the list. */
_Static_assert(WEL2_MAX_GUEST_RANGES == M1_MAX_USABLE + 2, "one cut can split one more piece, plus slack");
extern struct m1_platform g_m1;
extern struct wel2_range g_guest_ram[WEL2_MAX_GUEST_RANGES];
extern unsigned g_nguest_ram;
/* T16j: wel2.pmlog=0x<base>,0x<size>, the post-mortem log ring (include/wel2_pmlog.h). stage1.c (MMU off) validates the argument and
 * cuts the range out of the guest RAM; g_pmlog_status says what it decided (0 = not asked, 1 = ok, > 1 = a refusal, pmlog_start prints
 * why). g_pmlog_hole: QEMU without wel2.split, where the carve-out is a stage-2 hole instead (guest_ranges() cuts the FDT's /memory). */
#define PMLOG_OK 1
extern uint64_t g_pmlog_base, g_pmlog_size;
extern unsigned g_pmlog_status;
extern bool g_pmlog_hole;
extern bool g_pmlog_on;                      /* util.c: the ring is live, puts_/console_bytes copy every line into it */
void pmlog_start(void);                      /* util.c: el2_main, MMU on: reports the argument's fate, sets the ring up */
/* F-44: the framebuffer shadow (include/wel2_fbshadow.h, fbshadow_hw.c, docs/design/watari-el2/fb-shadow.md). When the panel is x2r10g10b10 and the guest
 * is handed (part of) it, the guest gets an x8r8g8b8 shadow in guest RAM and the layer converts it into the panel from its exception paths.
 * off = wel2.fbshadow=off (default: on); on = carved, mapped and polled; hole = QEMU without wel2.split: guest_ranges() / guest_ram_contains() cut it
 * (on the M1 and with wel2.split it is cut out of g_guest_ram[] itself). */
struct fbs_hw {
	bool off, on, hole;
	uint64_t base, size;                 /* the carve, granule aligned: [base, base + size) */
	uint32_t width, rows, stride;        /* the guest's part of the panel; the shadow has the same geometry and stride */
	uint64_t panel;                      /* address of the guest's first panel row (g_fb_plan.guest_base) */
	uint64_t line;                       /* data cache line, bytes */
	struct wel2_fbs_sched sched;
	uint64_t full_syncs;
	uint64_t t_start;                    /* counter value when the scheduler started (statistics) */
};
extern struct fbs_hw g_fbs;
void fbshadow_start(uint64_t fdt);           /* main.c: after the boot arguments, before stage 2: place, cut and zero the shadow (or say why not) */
void fbshadow_arm(uint64_t base, uint64_t size);   /* fbshadow_hw.c: zero + flush the carved block, start the scheduler, g_fbs.on = true */
void fbshadow_poll(void);                    /* end of every EL2 exit, no lock held: one converted slice when due */
void fbshadow_final(void);                   /* convert every row now, then stop for good (the guest's final reset on hold) */
void fbshadow_report(void);                  /* statistics line(s): slices, frames, longest slice, duty */
/* canary_hw.c: wel2.canary=1 (include/wel2_canary.h). canary_parse returns NULL or a fatal message; canary_start after stage2_init;
 * canary_poll at the end of every EL2 exit, no lock held, only when g_canary_on. */
const char *canary_parse(const char *args);
void canary_start(const uint8_t *s2, uint32_t s2_len);
void canary_poll(void);
extern bool g_canary_on;
void fbshadow_stat(void);                    /* fbshadow_report to the UART only; periodic (from the poll) and at reset / power off */
void fbshadow_stop(void);                    /* fatal paths: no more slices, ever (waits a little for a slice in progress) */
unsigned guest_ranges(struct wel2_range *out);   /* stage1.c: the ranges the guest FDT lists, out[WEL2_MAX_GUEST_RANGES] */
bool guest_ram_contains(uint64_t pa);        /* pa is guest RAM (M1: inside one of g_guest_ram[]) */
struct fdt_aic_info;
extern struct fdt_aic_info g_aic_info;       /* main.c: the QEMU hybrid machine's Watari AIC node (#42) */
extern bool g_aic_allowed;                   /* wel2.aic=off clears it */
void stage2_enable(void);                    /* VTCR/VTTBR of this core */
void fatal_msg(const char *why) __attribute__((noreturn));
void fatal_dump(struct frame *f, unsigned idx, const char *why) __attribute__((noreturn));   /* main.c: why + register dump + halt */
void secondary_entry(void);                  /* start.S: EL2 entry of cores 1..n */
/* start.S: a core that CPU_OFF parked is woken: new EL2 stack (top of its slot), then el2_secondary_main(). MMU and
 * caches are on already; the exception frames of the old stack are abandoned. */
void secondary_rewake(void) __attribute__((noreturn));
void el2_secondary_main(void) __attribute__((noreturn));
void el2_main(uint64_t fdt) __attribute__((noreturn));   /* x0 at reset = FDT from QEMU */

/* psci.c: guest PSCI over HVC (PSCI DEN0022F.b, SMC64 + SMC32 IDs). */
bool psci_handle(struct frame *f, uint32_t fid);   /* true: x0 holds the result */

/* payload.c (runs at EL1) */
void el1_main(void) __attribute__((noreturn));

/* Physical interrupt INTIDs the generic code knows (QEMU virt GICv3 numbering; the platform maps them, plat.h).
 * The QEMU GICv3 itself is behind g_plat (plat.h, gic_phys.h). */
#define PPI_MAINT  25u   /* GIC maintenance interrupt (QEMU virt: PPI 25) */
#define PPI_VTIMER 27u   /* EL1 virtual timer (CNTV) */
#define SGI_KICK   15u   /* physical SGI reserved for EL2: "re-evaluate your vGIC" */
extern volatile uint64_t g_bad_mpidr;           /* MPIDR|bit63 of a core parked by start.S bad_core, else 0; written
                                                 * with caches off: read it via psci.c report_bad_core() */
unsigned cpu_from_mpidr(uint64_t mpidr);     /* index into g_pcpu, or ~0u */

/* pirq_qemu.c: SPI policy (wel2_pirq.h) on the QEMU physical GICv3. */
extern struct pirq g_pirq;
#include "wel2_guard_cfg.h"
/* guard.c (P-6): the pirq-guard between the SPI policy and its backend. wel2.guard=on|off, default off on the M1, on on the bench. */
extern bool g_guard_on;
extern enum wel2_guard_arg g_guard_arg;      /* parse_bootargs() */
void guard_install(void);                    /* after g_plat->pirq_init() */
uint32_t guard_arrive(struct pirq *p, unsigned vcpu, uint32_t phys);   /* pirq_arrive() with the budget applied (a plain pirq_arrive when off) */
void guard_effect(struct pirq *p, enum vgic_effect eff, uint32_t intid, int arg);
void guard_poll(void);                       /* end of every EL2 exit */
#ifdef WEL2_GUARD_PEAK
void guard_peak_report(void);                /* U-41 measurement build only */
#endif
void pirq_qemu_init(struct vgic *v, unsigned nr_vcpus);   /* before the guest can touch the vGIC */
/* #42: the hybrid machine (QEMU patched with aic=on) also has a Watari AIC that owns some devices' lines. */
struct fdt_aic_info;
struct pirq_aic;
extern bool g_aic_on;                        /* the AIC backend is active (FDT node found and accepted) */
extern struct pirq_aic g_aic;
int  pirq_qemu_init_aic(struct vgic *v, unsigned nr_vcpus, const struct fdt_aic_info *ai, const char **why);
int  pirq_qemu_init_aic_cpu(unsigned vcpu);  /* every core, after its GIC interface is up */
void pirq_qemu_aic_irq(unsigned me);         /* drain this core's AIC events (IRQ branch) */

/* cpuif.c: virtual CPU interface (ICH_*) driven from the vGIC model. */
void cpuif_init(struct vgic *v);             /* boot core: shared + per-core init */
void cpuif_init_cpu(void);                   /* every core */
void cpuif_cpu_down(void);                   /* CPU_OFF: ICH off, LR state dropped */
void cpuif_flush(void);                      /* harvest LRs, fill from vGIC */
void cpuif_kick_others(void);                /* kick cores with a deliverable vIRQ */
void cpuif_irq(void);                        /* physical IRQ taken at EL2 */
void cpuif_maint_backstop(void);             /* IRQ and FIQ exit tails, after cpuif_flush(): g_plat->maint_backstop (M1) */
void cpuif_stats(void);
struct wel2_intr_sum;
void cpuif_intr_sum(struct wel2_intr_sum *s);   /* photo diagnostics: interrupt activity summed over the cores (cpuif.c) */
struct wel2_stats;
void cpuif_stats_fill(struct wel2_stats *out);   /* WEL2_STATS: trap counters per ICC register, system wide */
bool cpuif_sysreg_trap(struct frame *f);     /* ICC_SGI*R_EL1 writes */
void cpuif_vgic_effect(enum vgic_effect eff, uint32_t intid, int arg);

#endif
