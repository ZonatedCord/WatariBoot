// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: the VHF keyboard child and the poll path (WDF timer -> passive work item -> one bus step -> VhfReadReportSubmit).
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

// Descriptor check first (wsh_hid_desc_check in WatariBringUp), then VhfCreate/VhfStart. A failure leaves no child.
NTSTATUS WatariVhfStart(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx)
{
    VHF_CONFIG cfg;
    NTSTATUS status;

    VHF_CONFIG_INIT(&cfg, WdfDeviceWdmGetDeviceObject(Device), (USHORT)Ctx->KbdDescLen, Ctx->KbdDesc);
    cfg.VhfClientContext = Ctx;
    cfg.VersionNumber = 1;
    cfg.EvtVhfAsyncOperationWriteReport = WatariEvtVhfRefuse;
    cfg.EvtVhfAsyncOperationGetFeature = WatariEvtVhfRefuse;
    cfg.EvtVhfAsyncOperationSetFeature = WatariEvtVhfRefuse;
    cfg.EvtVhfCleanup = WatariEvtVhfCleanup;

    status = VhfCreate(&cfg, &Ctx->Vhf);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("vhfcreate 0x%08x\n", status);
        Ctx->Vhf = NULL;
        return status;
    }
    status = VhfStart(Ctx->Vhf);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("vhfstart 0x%08x\n", status);
        VhfDelete(Ctx->Vhf, TRUE);
        Ctx->Vhf = NULL;
    }
    return status;
}

// Submits an all-zero input report first (no key stays held in the HID stack), then deletes the child. Idempotent.
VOID WatariVhfStop(_In_ PDEVICE_CONTEXT Ctx)
{
    if (Ctx->Vhf == NULL)
        return;
    if (Ctx->HaveLayout && Ctx->KbdLayout.report_len != 0 && Ctx->KbdLayout.report_len <= sizeof Ctx->Frame) {
        HID_XFER_PACKET pkt;

        RtlZeroMemory(Ctx->Frame, Ctx->KbdLayout.report_len);
        if (Ctx->KbdLayout.report_id != 0)
            Ctx->Frame[0] = Ctx->KbdLayout.report_id;       // report_len counts the ID byte (wsh_hid.h)
        pkt.reportBuffer = Ctx->Frame;
        pkt.reportBufferLen = Ctx->KbdLayout.report_len;
        pkt.reportId = Ctx->KbdLayout.report_id;
        (void)VhfReadReportSubmit(Ctx->Vhf, &pkt);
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
    tcfg.UseHighResolutionTimer = TRUE;                        // [hypothesis: lets the 8 ms period hold; measured at G4]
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

// One work item: up to WSH_POLL_BURST packets while the line stays asserted. Errors are counted by the glue and logged at
// powers of two so a dead bus does not flood the debug channel; polling never stops on an error (D0 exit stops it).
VOID WatariEvtPollWork(_In_ WDFWORKITEM Item)
{
    PDEVICE_CONTEXT ctx = WatariGetContext(WdfWorkItemGetParentObject(Item));

    WdfWaitLockAcquire(ctx->BusLock, NULL);
    for (ULONG i = 0; i < WSH_POLL_BURST && ctx->Running && ctx->Vhf != NULL; i++) {
        const uint8_t *rep = NULL;
        uint32_t len = 0, outLen = 0;
        uint8_t id = 0;
        bool got = false;
        wsh_err e = wshdrv_poll_step(&ctx->Link, &ctx->Input, &got, &rep, &len);

        if (e != WSH_OK) {
            ULONG n = ctx->Link.bus_errors;
            if ((n & (n - 1)) == 0)                            // 1, 2, 4, 8, ...
                WSH_LOG("poll: %s (error %lu)\n", wsh_err_str(e), n);
            if (e != WSH_E_CRC && e != WSH_E_FRAME && e != WSH_E_PROTO)
                break;                                         // a bus error: wait for the next tick
            continue;                                          // a bad packet was consumed; the line may have more
        }
        if (rep != NULL) {
            e = wshdrv_frame_report(&ctx->KbdSummary, rep, len, ctx->Frame, sizeof ctx->Frame, &outLen, &id);
            if (e != WSH_OK) {
                ctx->Dropped++;
            } else {
                HID_XFER_PACKET pkt;
                NTSTATUS st;

                pkt.reportBuffer = ctx->Frame;
                pkt.reportBufferLen = outLen;
                pkt.reportId = id;
                st = VhfReadReportSubmit(ctx->Vhf, &pkt);
                if (NT_SUCCESS(st)) {
                    ctx->Submitted++;
                } else {
                    ctx->SubmitFailed++;
                    if ((ctx->SubmitFailed & (ctx->SubmitFailed - 1)) == 0)
                        WSH_LOG("submit 0x%08x\n", st);
                }
            }
        }
        if (!got)
            break;                                             // the line was idle: nothing more this tick
    }
    WdfWaitLockRelease(ctx->BusLock);
}
