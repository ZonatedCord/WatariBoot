// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: the VHF keyboard and pointer children and the poll path (WDF timer -> passive work item -> one bus step -> VhfReadReportSubmit).
// The timer only enqueues the work item; the work item (passive level) is the only code that touches the controller while
// the device runs, under the bus wait lock. BUILD NOT VERIFIED (README.md).
#include "WatariSpiHid.h"

EVT_WDF_TIMER WatariEvtPollTimer;
EVT_WDF_WORKITEM WatariEvtPollWork;
EVT_VHF_ASYNC_OPERATION WatariEvtVhfRefuse;
EVT_VHF_CLEANUP WatariEvtVhfCleanup;

// ---- VHF child ----------------------------------------------------------------------------------------------------

// Write, GetFeature and SetFeature are refused for now (design 2.6: forwarding to the device is a later step).
VOID WatariEvtVhfRefuse(_In_ PVOID VhfClientContext, _In_ VHFOPERATIONHANDLE OperationHandle,
                        _In_opt_ PVOID OperationContext, _In_ PHID_XFER_PACKET Packet)
{
    UNREFERENCED_PARAMETER(VhfClientContext);
    UNREFERENCED_PARAMETER(OperationContext);
    UNREFERENCED_PARAMETER(Packet);
    VhfAsyncOperationComplete(OperationHandle, STATUS_NOT_SUPPORTED);
}

VOID WatariEvtVhfCleanup(_In_ PVOID VhfClientContext)
{
    UNREFERENCED_PARAMETER(VhfClientContext);
}

// VhfCreate/VhfStart of one child. A failure leaves no child (*Handle NULL).
static NTSTATUS WatariVhfChild(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx, _In_ PUCHAR Desc, _In_ ULONG DescLen,
                               _Out_ VHFHANDLE *Handle)
{
    VHF_CONFIG cfg;
    NTSTATUS status;

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(Device), (USHORT)DescLen, Desc);
    cfg.VhfClientContext = Ctx;
    // VendorID and ProductID stay 0: placeholders, to be set when our own IDs are decided (never another company's vendor ID).
    cfg.EvtVhfAsyncOperationWriteReport = WatariEvtVhfRefuse;
    cfg.EvtVhfAsyncOperationGetFeature = WatariEvtVhfRefuse;
    cfg.EvtVhfAsyncOperationSetFeature = WatariEvtVhfRefuse;
    cfg.EvtVhfCleanup = WatariEvtVhfCleanup;

    status = VhfCreate(&cfg, Handle);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("vhfcreate 0x%08x\n", status);
        *Handle = NULL;
        return status;
    }
    status = VhfStart(*Handle);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("vhfstart 0x%08x\n", status);
        VhfDelete(*Handle, TRUE);
        *Handle = NULL;
    }
    return status;
}

// Descriptor check first (wsh_hid_desc_check in WatariBringUp), then the child.
NTSTATUS WatariVhfStart(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx)
{
    return WatariVhfChild(Device, Ctx, Ctx->KbdDesc, Ctx->KbdDescLen, &Ctx->Vhf);
}

// The glue's submit callback: one report to the VHF child.
static wsh_err WatariSubmit(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)c;
    HID_XFER_PACKET pkt;
    NTSTATUS st;

    pkt.reportBuffer = buf;
    pkt.reportBufferLen = len;
    pkt.reportId = id;
    st = VhfReadReportSubmit(ctx->Vhf, &pkt);
    if (NT_SUCCESS(st))
        return WSH_OK;
    if ((ctx->Poll.kbd.submit_failed & (ctx->Poll.kbd.submit_failed - 1)) == 0)   // the 1st, 2nd, 3rd, 5th, 9th ... failure
        WSH_LOG("submit 0x%08x\n", st);
    return WSH_E_NOTREADY;
}

// The pointer's submit callback; its failures are logged once, by the work item.
static wsh_err WatariSubmitPointer(void *c, uint8_t *buf, uint32_t len, uint8_t id)
{
    PDEVICE_CONTEXT ctx = (PDEVICE_CONTEXT)c;
    HID_XFER_PACKET pkt;

    pkt.reportBuffer = buf;
    pkt.reportBufferLen = len;
    pkt.reportId = id;
    return NT_SUCCESS(VhfReadReportSubmit(ctx->VhfPointer, &pkt)) ? WSH_OK : WSH_E_NOTREADY;
}

// A second VHF child of the same device [hypothesis: VHF allows it; not run yet]. No failure here reaches D0 entry.
VOID WatariVhfStartPointer(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx)
{
    if (Ctx->PtrDescLen == 0)
        return;
    if (!NT_SUCCESS(WatariVhfChild(Device, Ctx, Ctx->PtrDesc, Ctx->PtrDescLen, &Ctx->VhfPointer))) {
        WSH_LOG("pointer: no child, keyboard only\n");
        return;
    }
    wshdrv_poll_pointer(&Ctx->Poll, &Ctx->PtrInput, &Ctx->PtrSummary, WatariSubmitPointer, Ctx);
}

// Releases every key and button first (none stays held in the HID stack), then deletes the children, pointer first.
// Idempotent.
VOID WatariVhfStop(_In_ PDEVICE_CONTEXT Ctx)
{
    if (Ctx->Vhf == NULL)
        return;
    wshdrv_poll_release(&Ctx->Poll, WatariSubmit, Ctx);
    if (Ctx->VhfPointer != NULL) {                             // the pointer exists only beside the keyboard
        wshdrv_poll_pointer(&Ctx->Poll, NULL, NULL, NULL, NULL);
        VhfDelete(Ctx->VhfPointer, TRUE);
        Ctx->VhfPointer = NULL;
    }
    VhfDelete(Ctx->Vhf, TRUE);
    Ctx->Vhf = NULL;
}

// ---- polling ------------------------------------------------------------------------------------------------------

NTSTATUS WatariPollCreate(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx)
{
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_TIMER_CONFIG tcfg;
    WDF_WORKITEM_CONFIG wcfg;
    NTSTATUS status;

    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = Device;
    status = WdfWaitLockCreate(&attrs, &Ctx->BusLock);
    if (!NT_SUCCESS(status))
        return status;

    WDF_WORKITEM_CONFIG_INIT(&wcfg, WatariEvtPollWork);
    wcfg.AutomaticSerialization = FALSE;                       // the bus lock serialises; the parent is not a serialised object
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = Device;
    status = WdfWorkItemCreate(&wcfg, &attrs, &Ctx->PollWork);
    if (!NT_SUCCESS(status))
        return status;

    WDF_TIMER_CONFIG_INIT_PERIODIC(&tcfg, WatariEvtPollTimer, WSH_POLL_PERIOD_MS);
    tcfg.AutomaticSerialization = FALSE;
    tcfg.TolerableDelay = 0;
    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = Device;
    return WdfTimerCreate(&tcfg, &attrs, &Ctx->PollTimer);
}

VOID WatariPollStart(_In_ PDEVICE_CONTEXT Ctx)
{
    WdfTimerStart(Ctx->PollTimer, WDF_REL_TIMEOUT_IN_MS(WSH_POLL_PERIOD_MS));
}

// Stops the timer (waits for a running callback), then drains the work item: after this no bus access is in flight.
VOID WatariPollStop(_In_ PDEVICE_CONTEXT Ctx)
{
    WdfTimerStop(Ctx->PollTimer, TRUE);
    WdfWorkItemFlush(Ctx->PollWork);
}

VOID WatariEvtPollTimer(_In_ WDFTIMER Timer)
{
    PDEVICE_CONTEXT ctx = WatariGetContext(WdfTimerGetParentObject(Timer));

    if (ctx->Running)
        WdfWorkItemEnqueue(ctx->PollWork);                     // an item that is already queued stays one
}

// One work item is one tick of the glue (wshdrv_glue.h): packets, the releases after anything lost, the backoff of a dead
// controller. When the tick gives up the device is marked failed, which shows in Device Manager and pnputil.
VOID WatariEvtPollWork(_In_ WDFWORKITEM Item)
{
    WDFDEVICE device = (WDFDEVICE)WdfWorkItemGetParentObject(Item);
    PDEVICE_CONTEXT ctx = WatariGetContext(device);
    BOOLEAN giveUp = FALSE;

    WdfWaitLockAcquire(ctx->BusLock, NULL);
    if (ctx->Running && ctx->Vhf != NULL && !ctx->Poll.dead) {
        uint32_t fails = ctx->Poll.fails;

        if (!wshdrv_poll_tick(&ctx->Poll, &ctx->Link, &ctx->Input, &ctx->KbdSummary, ctx->Frame, sizeof ctx->Frame,
                              WatariSubmit, ctx)) {
            giveUp = TRUE;
            WSH_LOG("poll: gave up after %lu errors, last: %s\n", (ULONG)ctx->Poll.fails, wsh_err_str(ctx->Poll.last_error));
        } else if (ctx->Poll.fails > fails && (ctx->Poll.fails & (ctx->Poll.fails - 1)) == 0) {
            WSH_LOG("poll: %s (error %lu in a row)\n", wsh_err_str(ctx->Poll.last_error), (ULONG)ctx->Poll.fails);
        }
        if (!ctx->PtrLogged &&
            (ctx->Poll.ptr.bad_msg | ctx->Poll.ptr.dropped | ctx->Poll.ptr.submit_failed) != 0) {
            ctx->PtrLogged = TRUE;
            WSH_LOG("pointer: lost reports (bad message %lu, too long %lu, submit %lu), logged once\n",
                    (ULONG)ctx->Poll.ptr.bad_msg, (ULONG)ctx->Poll.ptr.dropped, (ULONG)ctx->Poll.ptr.submit_failed);
        }
    }
    WdfWaitLockRelease(ctx->BusLock);
    if (giveUp)
        WdfDeviceSetFailed(device, WdfDeviceFailedNoRestart);   // asynchronous: D0 exit follows and flushes this work item
}
