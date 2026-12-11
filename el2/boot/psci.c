// SPDX-License-Identifier: MIT
// Watari EL2 M1-3: guest PSCI (Arm DEN0022F.b, version 1.1) over HVC.
// Written from the specification: function ids (Table 3 / section 5.1.1),
// return codes (5.1.x), CPU_OFF 5.5, CPU_ON 5.6, AFFINITY_INFO 5.7,
// MIGRATE_INFO_TYPE 5.9, SYSTEM_OFF 5.10, PSCI_FEATURES 5.16, entry state 6.4.3.
//
// The guest runs at EL1 and calls with HVC (INTERFACES section 9). Physical
// cores are started and stopped through the firmware conduit: QEMU virt with
// virtualization=on implements PSCI behind SMC, and EL2 is the caller.
//
// Core numbering: vCPU index == physical core index (g_pcpu[]). The MPIDR the
// guest sees (VMPIDR_EL2) equals the physical one, so target_cpu is passed
// through to the firmware unchanged once validated. Exception (T16d, wel2.vmpidr=m1, QEMU bench): the guest sees the M1's MPIDRs
// and the physical QEMU MPIDR of the same vCPU index is handed to the firmware.

#include "boot.h"
#include "plat.h"
#include "wel2_coreidx.h"
#include "wel2_cpu_start.h"
#include "wel2_vmpidr.h"
#include "wel2_diag.h"

struct wel2_psci_rec g_psci_rec;       /* photo diagnostics (INTERFACES 7.6): counted and kept under the big lock */

#define PSCI_VERSION          0x84000000u
#define PSCI_CPU_SUSPEND_32   0x84000001u
#define PSCI_CPU_SUSPEND_64   0xC4000001u
#define PSCI_CPU_OFF          0x84000002u
#define PSCI_CPU_ON_32        0x84000003u
#define PSCI_CPU_ON_64        0xC4000003u
#define PSCI_AFFINITY_INFO_32 0x84000004u
#define PSCI_AFFINITY_INFO_64 0xC4000004u
#define PSCI_MIGRATE_INFO_TYPE 0x84000006u
#define PSCI_SYSTEM_OFF       0x84000008u
#define PSCI_SYSTEM_RESET     0x84000009u
#define PSCI_FEATURES         0x8400000Au

#define PSCI_VER_1_1          0x00010001u
#define PSCI_SUCCESS          0LL
#define PSCI_NOT_SUPPORTED    (-1LL)
#define PSCI_INVALID_PARAMETERS (-2LL)
#define PSCI_DENIED           (-3LL)
#define PSCI_ALREADY_ON       (-4LL)
#define PSCI_ON_PENDING       (-5LL)
#define PSCI_INTERNAL_FAILURE (-6LL)
#define PSCI_INVALID_ADDRESS  (-9LL)

/* Guest RAM = the Normal stage-2 blocks (main.c, boot.h). */

/* MPIDR as used by CPU_ON / AFFINITY_INFO (section 5.1.4): Aff3 [39:32],
 * Aff2 [23:16], Aff1 [15:8], Aff0 [7:0]; all other bits must be zero. */
#define PSCI_MPIDR_MASK 0x000000ff00ffffffULL
/* MPIDR_EL1 bits that are not affinity: bit 31 (RES1), bit 30 (U), bit 24 (MT). The guest on the M1 reads VMPIDR_EL2 =
 * the physical MPIDR with bit 31 set, and a guest that passes it unmasked must still find its core (Linux masks it
 * itself; Windows is [hypothesis]). QEMU keeps the strict spec behaviour: only platforms without firmware PSCI strip. */
#define PSCI_MPIDR_RES_BITS ((1ULL << 31) | (1ULL << 30) | (1ULL << 24))

/* T17: the final statistics (about 25 lines on the M1) must not scroll the guest's summary off the panel: after a
 * SUMMARY block they go to the UART only. The reset / HOLD lines that follow still go to the panel. */
static void final_stats(void)
{
    g_fb_mute = g_summary_on_panel;
    cpuif_stats();
    g_fb_mute = false;
}

static void __attribute__((noreturn)) psci_system_off(void)
{
    fbshadow_stat();
    g_plat->system_off();
    fatal_msg("SYSTEM_OFF returned");
}

/* A core that start.S parked (no valid stack slot) wrote g_bad_mpidr with its caches off: drop our line first.
 * Report once, then clear and clean the line so the next report starts from 0. */
static void report_bad_core(void)
{
    __asm__ volatile("dc ivac, %0; dsb sy" : : "r"(&g_bad_mpidr) : "memory");
    uint64_t v = g_bad_mpidr;
    if (!v)
        return;
    put_kv("Watari EL2: a core parked without a stack slot, MPIDR|bit63 = ", v);
    g_bad_mpidr = 0;
    __asm__ volatile("dc civac, %0; dsb sy" : : "r"(&g_bad_mpidr) : "memory");
}

/* vCPU of a PSCI target MPIDR as the guest names it: the physical MPIDR, or (T16d, wel2.vmpidr=m1) the M1's. ~0u if none. */
static unsigned guest_cpu_from_target(uint64_t target)
{
    return g_vmpidr_m1 ? wel2_vm1_find(target) : cpu_from_mpidr(target);
}

static unsigned g_cpu_on_idx;   // the core index of the CPU_ON being handled (~0u: not a known core); under the big lock

static int64_t cpu_on_do(uint64_t target, uint64_t entry, uint64_t ctx, bool is64)
{
    report_bad_core();
    if (!is64) {                                   /* SMC32 convention: 32-bit args */
        target &= 0xffffffffULL;
        entry &= 0xffffffffULL;
        ctx &= 0xffffffffULL;
    }
    if (g_plat->native_psci || g_vmpidr_m1)
        target &= ~PSCI_MPIDR_RES_BITS;
    if (target & ~PSCI_MPIDR_MASK)
        return PSCI_INVALID_PARAMETERS;
    unsigned idx = guest_cpu_from_target(target);
    g_cpu_on_idx = idx;
    if (idx == ~0u)
        return PSCI_INVALID_PARAMETERS;
    if (g_vmpidr_m1) {
        /* T16d: the guest's name for the core is the M1's; the firmware starts the physical core by QEMU's MPIDR. */
        target = wel2_aff_to_mpidr(g_pcpu[idx].aff);
        if (wel2_flat8_index(target) == ~0u)
            return PSCI_INVALID_PARAMETERS;
    } else if (wel2_core_index(target) == WEL2_CORE_INVALID) {
        /* The core needs an EL2 stack slot (wel2_core_index, start.S): refuse before powering it on. */
        return PSCI_INVALID_PARAMETERS;
    }
    /* Entry point: a 4-byte aligned address inside guest RAM, else the
     * implementation knows it is unavailable to the caller (5.6.2). */
    if ((entry & 3) || !guest_ram_contains(entry))
        return PSCI_INVALID_ADDRESS;
    if (g_pcpu[idx].state == CPU_ST_ON)
        return PSCI_ALREADY_ON;
    if (g_pcpu[idx].state == CPU_ST_ON_PENDING)
        return PSCI_ON_PENDING;

    if (g_plat->native_psci) {
        /* M1 (T6f): the module owns the state machine (spin table first time, wake flag after a park); its codes are
         * the PSCI codes. g_pcpu[].state is only the mirror the kick logic reads, updated on success. */
        int64_t r = g_plat->cpu_start(target, idx, entry, ctx);

        if (r == PSCI_SUCCESS) {
            g_pcpu[idx].entry = entry;
            g_pcpu[idx].ctx = ctx;
            g_pcpu[idx].state = CPU_ST_ON_PENDING;
            put_kn("Watari EL2: PSCI CPU_ON cpu ", idx, " accepted\n");
        } else if (r == PSCI_INTERNAL_FAILURE) {
            put_kv("Watari EL2: M1 CPU_ON failed: no usable release address or already released, ret = ", (uint64_t)r);
        }
        return r;
    }

    g_pcpu[idx].entry = entry;
    g_pcpu[idx].ctx = ctx;
    g_pcpu[idx].state = CPU_ST_ON_PENDING;

    /* Physical power-on through the firmware: the core starts at EL2 in
     * secondary_entry (start.S) and ends in el2_secondary_main(). A core that
     * went through CPU_OFF may still be shutting down: retry briefly on the
     * firmware's ALREADY_ON. */
    int64_t r = PSCI_ALREADY_ON;
    for (unsigned tries = 0; r == PSCI_ALREADY_ON && tries < 100000; tries++)
        r = g_plat->cpu_start(target, idx, entry, ctx);
    if (r != PSCI_SUCCESS) {
        g_pcpu[idx].state = CPU_ST_OFF;
        put_kv("Watari EL2: firmware CPU_ON failed, ret = ", (uint64_t)r);
        return PSCI_INTERNAL_FAILURE;
    }
    put_kn("Watari EL2: PSCI CPU_ON cpu ", idx, " accepted\n");
    return PSCI_SUCCESS;
}

// The panel's core count (wel2_fb_cpu_on, first band line): every CPU_ON, accepted or not, so a refusal is on the photo too.
static int64_t cpu_on(uint64_t target, uint64_t entry, uint64_t ctx, bool is64)
{
    int64_t r;

    g_cpu_on_idx = ~0u;
    r = cpu_on_do(target, entry, ctx, is64);
    wel2_fb_cpu_on(&g_fb, g_cpu_on_idx, r == PSCI_SUCCESS);
    return r;
}

/* CPU_OFF: the calling core powers itself down and does not return. DENIED for
 * the last core that is ON: the spec allows powering the system's last core
 * down, but nothing would ever wake it (F-14: no silent hang), so the guest
 * must use SYSTEM_OFF instead. */
static int64_t cpu_off(void)
{
    unsigned me = this_cpu(), others = 0;

    if (g_plat->cpu_off_begin) {
        /* M1 (T6f): the module decides FIRST, under the lock; the teardown below runs only on SUCCESS. DENIED /
         * INVALID_PARAMETERS go back to the guest with nothing torn down. */
        int64_t r0 = g_plat->cpu_off_begin(me);

        if (r0 != PSCI_SUCCESS)
            return r0;
    } else {
        for (unsigned i = 0; i < g_ncpu; i++)
            if (i != me && g_pcpu[i].state != CPU_ST_OFF)
                others++;
        if (!others)
            return PSCI_DENIED;
    }

    put_kn("Watari EL2: PSCI CPU_OFF cpu ", me, "\n");
    vgic_vcpu_reset(&g_vgic, me);      /* redistributor asleep, private IRQs dropped */
    uint32_t moved = g_pirq.st.retargets;

    pirq_vcpu_off(&g_pirq, me);        /* SPIs routed here move to an online core first */
    put_kv("Watari EL2: SPIs re-routed away from the core going off = ", g_pirq.st.retargets - moved);
    cpuif_cpu_down();
    g_plat->cpu_down();
    g_pcpu[me].state = CPU_ST_OFF;
    big_unlock();                       /* this core never comes back to release it */
    __asm__ volatile("dsb sy" ::: "memory");
    int64_t r = g_plat->cpu_off();     /* QEMU: the firmware powers the core down. M1: park, then restart (no return) */
    put_kv("Watari EL2: firmware CPU_OFF returned, ret = ", (uint64_t)r);
    fatal_msg("CPU_OFF returned");
}

static int64_t affinity_info(uint64_t target, uint64_t level, bool is64)
{
    if (!is64) {
        target &= 0xffffffffULL;
        level &= 0xffffffffULL;
    }
    /* Levels above 0 are optional since PSCI 1.0 (5.7.1): not supported. */
    if (g_plat->native_psci || g_vmpidr_m1)
        target &= ~PSCI_MPIDR_RES_BITS;
    if (level != 0 || (target & ~PSCI_MPIDR_MASK))
        return PSCI_INVALID_PARAMETERS;
    unsigned idx = guest_cpu_from_target(target);
    if (idx == ~0u)
        return PSCI_INVALID_PARAMETERS;
    if (g_plat->native_psci)
        return wel2_cs_affinity(&g_cs, target);       /* one source of truth on the M1 */
    return g_pcpu[idx].state;           /* ON 0, OFF 1, ON_PENDING 2 */
}

static int64_t features(uint32_t fid)
{
    switch (fid) {
    case PSCI_VERSION:
    case PSCI_CPU_OFF:
    case PSCI_CPU_ON_32:
    case PSCI_CPU_ON_64:
    case PSCI_AFFINITY_INFO_32:
    case PSCI_AFFINITY_INFO_64:
    case PSCI_MIGRATE_INFO_TYPE:
    case PSCI_SYSTEM_OFF:
    case PSCI_SYSTEM_RESET:
    case PSCI_FEATURES:
        return 0;                       /* implemented, no feature flags */
    default:
        return PSCI_NOT_SUPPORTED;
    }
}

static bool psci_dispatch(struct frame *f, uint32_t fid)
{
    int64_t ret;

    switch (fid) {
    case PSCI_VERSION:
        ret = PSCI_VER_1_1;
        break;
    case PSCI_CPU_ON_64:
        ret = cpu_on(f->x[1], f->x[2], f->x[3], true);
        break;
    case PSCI_CPU_ON_32:
        ret = cpu_on(f->x[1], f->x[2], f->x[3], false);
        break;
    case PSCI_CPU_OFF:
        ret = cpu_off();                /* returns only on error */
        break;
    case PSCI_AFFINITY_INFO_64:
        ret = affinity_info(f->x[1], f->x[2], true);
        break;
    case PSCI_AFFINITY_INFO_32:
        ret = affinity_info(f->x[1], f->x[2], false);
        break;
    case PSCI_MIGRATE_INFO_TYPE:
        ret = 2;                        /* MP or no Trusted OS: nothing to migrate (5.9.1) */
        break;
    case PSCI_FEATURES:
        ret = features((uint32_t)f->x[1]);
        break;
    case PSCI_SYSTEM_OFF:
        diag_tick(true);                   /* the panel keeps the last call, shown as not returned */
        final_stats();
        puts_(g_plat->native_psci ? "Watari EL2: PSCI SYSTEM_OFF -> halt (no firmware)\n"
                                  : "Watari EL2: PSCI SYSTEM_OFF -> forwarding to QEMU firmware (SMC)\n");
        psci_system_off();
    case PSCI_SYSTEM_RESET:                /* 5.11: EDK2 ResetSystem(); M1-4 */
        diag_tick(true);
        final_stats();
        puts_(g_plat->native_psci ? "Watari EL2: PSCI SYSTEM_RESET -> watchdog (no firmware)\n"
                                  : "Watari EL2: PSCI SYSTEM_RESET -> forwarding to QEMU firmware (SMC)\n");
        layer_reset(true);                 /* big lock held; wel2.hold=1 holds on the screen instead */
    case PSCI_CPU_SUSPEND_32:
    case PSCI_CPU_SUSPEND_64:
    default:
        ret = PSCI_NOT_SUPPORTED;
        break;
    }
    /* SMCCC: result in x0, x1-x3 zeroed (INTERFACES section 9). */
    f->x[0] = (uint64_t)ret;
    f->x[1] = f->x[2] = f->x[3] = 0;
    return true;
}

/* Photo diagnostics (INTERFACES 7.6): every guest PSCI call is counted and the last one kept; a refused call (a negative result, other
 * than a PSCI_FEATURES probe answering NOT_SUPPORTED, which is counted apart) is also kept as the last refused one, and the first
 * WEL2_DIAG_REFUSED_LOG of them get a console line. psci_handle answers every function id, so unknown ids and CPU_SUSPEND count here. */
bool psci_handle(struct frame *f, uint32_t fid)
{
    bool ok, log;

    wel2_psci_enter(&g_psci_rec, this_cpu(), fid, f->x[1], f->x[2]);
    ok = psci_dispatch(f, fid);                    /* does not return for SYSTEM_OFF / SYSTEM_RESET / a successful CPU_OFF: LAST then shows "?" */
    log = wel2_psci_leave(&g_psci_rec, (int64_t)f->x[0]);
    if (log) {
        char line[WEL2_DIAG_LINE_MAX + 32];

        wel2_psci_format_refused(line, sizeof(line), &g_psci_rec.bad);
        puts_(line);
        puts_("\n");
    }
    diag_tick(log);
    return ok;
}
