// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: memory resources, the wsh_io callbacks over MMIO, bring-up of the libraries. BUILD NOT VERIFIED.
// Safety: no PMGR, no DART, no DMA. The only registers written are the ones the libraries write through wsh_io: the SPI
// controller (spihid-ctrl) and the two pin registers (spihid-pin), and only in mode poll, and only when the tables are
// marked usable (the v1 tables are, since the G2 run of 2026-12-27, except their interrupt rows).
#include "WatariSpiHid.h"

#define WSH_BUSY_STALL_MAX_US 1000u      // waits up to this are busy waits; longer ones sleep at passive level

// ---- wsh_io over a mapped window ----------------------------------------------------------------------------------

static uint32_t IoRd32(void *c, uint64_t off)
{
    const WSH_WINDOW *w = (const WSH_WINDOW *)c;

    if (w == NULL || w->Base == NULL || (off & 3u) != 0 || w->Length < 4u || off > (uint64_t)w->Length - 4u)
        return 0xffffffffu;                                  // the libraries read all ones as "no answer"
    return READ_REGISTER_ULONG((PULONG)(w->Base + (SIZE_T)off));
}

static void IoWr32(void *c, uint64_t off, uint32_t v)
{
    const WSH_WINDOW *w = (const WSH_WINDOW *)c;

    if (w == NULL || w->Base == NULL || (off & 3u) != 0 || w->Length < 4u || off > (uint64_t)w->Length - 4u)
        return;                                              // never written outside the mapped window
    WRITE_REGISTER_ULONG((PULONG)(w->Base + (SIZE_T)off), v);
#if defined(_M_ARM64)
    __dsb(_ARM64_BARRIER_SY);                                // the contract of wsh_io.wr32: a DSB after the store
#else
    KeMemoryBarrier();
#endif
}

static uint64_t NowUs(const WSH_WINDOW *w)
{
    LARGE_INTEGER c = KeQueryPerformanceCounter(NULL);
    ULONGLONG f = w->QpcFreq;
    ULONGLONG n = (ULONGLONG)c.QuadPart;

    if (f == 0)
        return 0;
    return (n / f) * 1000000ull + ((n % f) * 1000000ull) / f;   // no overflow of n * 1e6
}

static void StallUs(uint32_t us)
{
    if (us == 0)
        return;
    if (us <= WSH_BUSY_STALL_MAX_US || KeGetCurrentIrql() >= DISPATCH_LEVEL) {
        while (us > 0) {                                     // KeStallExecutionProcessor in chunks of at most 50 us
            ULONG chunk = us > 50u ? 50u : us;
            KeStallExecutionProcessor(chunk);
            us -= chunk;
        }
    } else {
        LARGE_INTEGER due;
        due.QuadPart = -(LONGLONG)us * 10;                   // relative, 100 ns units; Windows rounds up to its tick
        KeDelayExecutionThread(KernelMode, FALSE, &due);
    }
}

// ---- wshdrv_ops: what the glue needs, built from the libraries ---------------------------------------------------

static wsh_err OpEnable(void *c, bool level)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)c;
    return wsh_pin_out(&ctx->IoEnable, &ctx->PinEnable, ctx->Props.enable_pin, level);
}

static wsh_err OpReady(void *c, bool *level)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)c;
    return wsh_pin_in(&ctx->IoReady, &ctx->PinReady, ctx->Props.ready_pin, level);
}

static wsh_err OpCs(void *c, bool active)
{
    return wsh_ctrl_cs(&((PDEVICE_CONTEXT)c)->Ctrl, active);
}

static wsh_err OpXfer(void *c, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t timeout_us)
{
    return wsh_ctrl_xfer(&((PDEVICE_CONTEXT)c)->Ctrl, tx, rx, len, timeout_us);
}

static uint64_t IoNow(void *c)                { return NowUs((const WSH_WINDOW *)c); }
static void     IoStall(void *c, uint32_t us) { UNREFERENCED_PARAMETER(c); StallUs(us); }
static uint64_t OpNow(void *c)                { return NowUs(&((PDEVICE_CONTEXT)c)->Win[0]); }
static void     OpStall(void *c, uint32_t us) { UNREFERENCED_PARAMETER(c); StallUs(us); }

// ---- resources ---------------------------------------------------------------------------------------------------

// The three memory windows in the order of the ACPI _CRS: spi3, pinctrl_ap, pinctrl_nub (ARCHITECTURE section 4).
// A different count is refused. The interrupt resources, if the SSDT has any, are counted and not connected (mode poll).
NTSTATUS WatariMapResources(_In_ PDEVICE_CONTEXT Ctx, _In_ WDFCMRESLIST Translated)
{
    ULONG count = WdfCmResourceListGetCount(Translated);

    for (ULONG i = 0; i < count; i++) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR d = WdfCmResourceListGetDescriptor(Translated, i);

        if (d == NULL)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        if (d->Type == CmResourceTypeMemory) {
            if (Ctx->MemoryResources >= WSH_NUM_WINDOWS) {
                WSH_LOG("resources: more than %u memory windows\n", WSH_NUM_WINDOWS);
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            }
            if (d->u.Memory.Length == 0) {
                WSH_LOG("resources: window %lu has an empty length\n", Ctx->MemoryResources);
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            }
            Ctx->Win[Ctx->MemoryResources].Pa = d->u.Memory.Start;
            Ctx->Win[Ctx->MemoryResources].Length = d->u.Memory.Length;
            Ctx->MemoryResources++;
        } else if (d->Type == CmResourceTypeInterrupt) {
            Ctx->InterruptResources++;
        }
    }
    if (Ctx->MemoryResources != WSH_NUM_WINDOWS) {
        WSH_LOG("resources: %lu memory windows, need %u\n", Ctx->MemoryResources, WSH_NUM_WINDOWS);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    if (Ctx->Win[0].Length < Ctx->RegMap->window_len) {
        WSH_LOG("resources: spi3 window shorter than the register map\n");
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    for (ULONG i = 0; i < WSH_NUM_WINDOWS; i++) {
        // Device memory, uncached. MmMapIoSpaceEx is the documented mapping call for Windows 10 1803 and later.
        Ctx->Win[i].Base = (PUCHAR)MmMapIoSpaceEx(Ctx->Win[i].Pa, Ctx->Win[i].Length, PAGE_READWRITE | PAGE_NOCACHE);
        if (Ctx->Win[i].Base == NULL) {
            WSH_LOG("resources: map of window %lu failed\n", i);
            return STATUS_INSUFFICIENT_RESOURCES;
        }
    }
    return STATUS_SUCCESS;
}

VOID WatariUnmapResources(_In_ PDEVICE_CONTEXT Ctx)
{
    for (ULONG i = 0; i < WSH_NUM_WINDOWS; i++) {
        if (Ctx->Win[i].Base != NULL) {
            MmUnmapIoSpace(Ctx->Win[i].Base, Ctx->Win[i].Length);
            Ctx->Win[i].Base = NULL;
        }
    }
    Ctx->MemoryResources = 0;
    Ctx->InterruptResources = 0;
}

// Builds the pin maps and the callback structs. Reads and writes nothing.
NTSTATUS WatariPrepareLibraries(_In_ PDEVICE_CONTEXT Ctx)
{
    LARGE_INTEGER freq;
    WSH_WINDOW *en = &Ctx->Win[Ctx->Props.enable_res];
    WSH_WINDOW *rd = &Ctx->Win[Ctx->Props.ready_res];

    KeQueryPerformanceCounter(&freq);
    for (ULONG i = 0; i < WSH_NUM_WINDOWS; i++)
        Ctx->Win[i].QpcFreq = (ULONGLONG)freq.QuadPart;

    Ctx->IoCtrl   = (wsh_io){ &Ctx->Win[0], IoRd32, IoWr32, IoNow, IoStall };
    Ctx->IoEnable = (wsh_io){ en,           IoRd32, IoWr32, IoNow, IoStall };
    Ctx->IoReady  = (wsh_io){ rd,           IoRd32, IoWr32, IoNow, IoStall };

    // One pin per window: the map names only the pin that lives there (wsh_pin.h). wshdrv_check_props allowed only the pins
    // the table was measured with.
    Ctx->EnablePins[0] = Ctx->Props.enable_pin;
    Ctx->ReadyPins[0]  = Ctx->Props.ready_pin;
    Ctx->PinEnable = wsh_pinmap_v1;
    Ctx->PinEnable.allowed_pins = Ctx->EnablePins;
    Ctx->PinEnable.n_allowed = 1;
    Ctx->PinEnable.win_len = (uint32_t)(en->Length > 0xffffffffu ? 0xffffffffu : en->Length);
    Ctx->PinEnable.mode = Ctx->Mode;
    Ctx->PinReady = wsh_pinmap_v1;
    Ctx->PinReady.allowed_pins = Ctx->ReadyPins;
    Ctx->PinReady.n_allowed = 1;
    Ctx->PinReady.win_len = (uint32_t)(rd->Length > 0xffffffffu ? 0xffffffffu : rd->Length);
    Ctx->PinReady.mode = Ctx->Mode;

    Ctx->Ops = (wshdrv_ops){ Ctx, OpEnable, OpReady, OpCs, OpXfer, OpNow, OpStall };
    return STATUS_SUCCESS;
}

// The trackpad as it is before anyone enables multitouch: its own descriptor, nothing sent to it [hypothesis: it then
// reports as a relative mouse]. Optional: whatever is wrong leaves PtrDescLen 0 and the keyboard goes on alone.
static VOID WatariPickPointer(_In_ PDEVICE_CONTEXT Ctx, _In_ const wsh_disc_result *res)
{
    int ptr = wshdrv_find_pointer(res);
    uint32_t len, first;
    wsh_hid_summary s;

    if (ptr < 0) {
        WSH_LOG("pointer: no mouse interface, keyboard only\n");
        return;
    }
    len = res->iface[ptr].desc_len;
    RtlCopyMemory(Ctx->PtrDesc, res->iface[ptr].desc, len);
    // As for the keyboard: only the first top-level collection, when the prefix passes the check.
    first = wshdrv_first_collection_len(Ctx->PtrDesc, len);
    if (first != 0 && first < len && wsh_hid_desc_check(Ctx->PtrDesc, first, &s) == WSH_OK)
        len = first;
    if (wsh_hid_desc_check(Ctx->PtrDesc, len, &Ctx->PtrSummary) != WSH_OK ||
        wsh_input_init_dev(&Ctx->PtrInput, WSH_DEV_TRACKPAD) != WSH_OK) {
        WSH_LOG("pointer: descriptor refused, keyboard only\n");
        return;
    }
    Ctx->PtrDescLen = len;
    WSH_LOG("desc ptr 0x%lx ok (iface %d)\n", Ctx->PtrDescLen, ptr);
}

// D0 entry, step by step. Each failure names its step on the debug channel and maps the library error to an NTSTATUS.
// The order is the design's: controller to PIO with chip select released, enable pin pulse, discovery, descriptor check.
NTSTATUS WatariBringUp(_In_ PDEVICE_CONTEXT Ctx)
{
    const wsh_disc_result *res = NULL;
    const char *step = "idle";
    wsh_err e;
    int kbd;

    Ctx->PtrDescLen = 0;                        // nothing of an earlier D0 is kept
    Ctx->PtrLogged = FALSE;
    // Before the first write: the SPI3 pins must already be routed by the boot chain (read only, window pinctrl_ap, which
    // wshdrv_check_props made the enable window). This driver never writes them.
    e = wshdrv_check_pinfunc(&Ctx->IoEnable, &Ctx->PinEnable);
    if (e != WSH_OK) {
        WSH_LOG("pinfunc: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    e = wsh_ctrl_init(&Ctx->Ctrl, &Ctx->IoCtrl, Ctx->RegMap, Ctx->Props.ref_clk_hz, Ctx->Props.bus_hz, Ctx->Mode);
    if (e != WSH_OK) {
        WSH_LOG("ctrl-init: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    Ctx->CtrlReady = TRUE;

    e = wshdrv_link_init(&Ctx->Link, &Ctx->Ops, &wsh_wire_apple, TRUE /* ready line level-low active [hypothesis H-6] */);
    if (e != WSH_OK) {
        WSH_LOG("link: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    e = wshdrv_reset_pulse(&Ctx->Link);
    if (e != WSH_OK) {
        WSH_LOG("reset: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    e = wshdrv_discover(&Ctx->Link, &Ctx->Disc, &wsh_disc_script_m1, &res, &step);
    if (e != WSH_OK) {
        WSH_LOG("discovery: %s at %s\n", wsh_err_str(e), step);
        return WatariNtOf(wshdrv_nt_of(e));
    }
    if (res->no_boot != 0)
        WSH_LOG("discovery: no good boot packet, the device answered without it\n");
    if (res->resent != 0 || res->bad_crc != 0)
        WSH_LOG("discovery: %lu requests sent again, %lu bad checksums\n", (ULONG)res->resent, (ULONG)res->bad_crc);
    kbd = wshdrv_find_keyboard(res);
    if (kbd < 0) {
        WSH_LOG("%s\n", wshdrv_verdict_str(WSHDRV_E_NOKBD));
        return WatariNtOfVerdict(WSHDRV_E_NOKBD);
    }
    Ctx->KbdDescLen = res->iface[kbd].desc_len;
    RtlCopyMemory(Ctx->KbdDesc, res->iface[kbd].desc, Ctx->KbdDescLen);
    e = wsh_hid_desc_check(Ctx->KbdDesc, Ctx->KbdDescLen, &Ctx->KbdSummary);   // no VHF child for a descriptor that fails
    if (e != WSH_OK) {
        WSH_LOG("desc: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    // The HID child is a plain keyboard: only the first top-level collection of the device's descriptor. A shorter prefix
    // that no longer passes the check is not used.
    {
        uint32_t first = wshdrv_first_collection_len(Ctx->KbdDesc, Ctx->KbdDescLen);
        wsh_hid_summary s;

        if (first != 0 && first < Ctx->KbdDescLen && wsh_hid_desc_check(Ctx->KbdDesc, first, &s) == WSH_OK) {
            WSH_LOG("desc: child gets the first collection, 0x%x of 0x%lx bytes\n", first, Ctx->KbdDescLen);
            Ctx->KbdDescLen = first;
            Ctx->KbdSummary = s;
        }
    }
    e = wsh_input_init(&Ctx->Input);
    if (e != WSH_OK) {
        WSH_LOG("input-init: %s\n", wsh_err_str(e));
        return WatariNtOf(wshdrv_nt_of(e));
    }
    wshdrv_poll_init(&Ctx->Poll);
    WSH_LOG("desc kbd 0x%lx ok (iface %d)\n", Ctx->KbdDescLen, kbd);
    WatariPickPointer(Ctx, res);
    return STATUS_SUCCESS;
}

VOID WatariQuiesce(_In_ PDEVICE_CONTEXT Ctx)
{
    if (Ctx->CtrlReady) {
        (void)wsh_ctrl_cs(&Ctx->Ctrl, false);    // chip select off; the enable pin is left as it is
        Ctx->CtrlReady = FALSE;
    }
}
