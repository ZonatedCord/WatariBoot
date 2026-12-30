// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: entry, device add, PnP/power callbacks. BUILD NOT VERIFIED (README.md).
#include "WatariSpiHid.h"

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD WatariEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE WatariEvtPrepareHardware;
EVT_WDF_DEVICE_RELEASE_HARDWARE WatariEvtReleaseHardware;
EVT_WDF_DEVICE_D0_ENTRY WatariEvtD0Entry;
EVT_WDF_DEVICE_D0_EXIT WatariEvtD0Exit;

NTSTATUS WatariNtOf(wshdrv_nt n)
{
    switch (n) {
    case WSHDRV_NT_SUCCESS:           return STATUS_SUCCESS;
    case WSHDRV_NT_INVALID_PARAMETER: return STATUS_INVALID_PARAMETER;
    case WSHDRV_NT_CONFIG_ERROR:      return STATUS_DEVICE_CONFIGURATION_ERROR;
    case WSHDRV_NT_IO_TIMEOUT:        return STATUS_IO_TIMEOUT;
    case WSHDRV_NT_DATA_ERROR:        return STATUS_DEVICE_DATA_ERROR;
    case WSHDRV_NT_CRC_ERROR:         return STATUS_CRC_ERROR;
    case WSHDRV_NT_PROTOCOL_ERROR:    return STATUS_DEVICE_PROTOCOL_ERROR;
    case WSHDRV_NT_NOT_SUPPORTED:     return STATUS_NOT_SUPPORTED;
    case WSHDRV_NT_NOT_READY:         return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_DEVICE_DATA_ERROR;
}

NTSTATUS WatariNtOfVerdict(wshdrv_verdict v)
{
    switch (v) {
    case WSHDRV_OK:            return STATUS_SUCCESS;
    case WSHDRV_E_PROPS:       return STATUS_DEVICE_CONFIGURATION_ERROR;
    case WSHDRV_E_MODE_OFF:    return STATUS_NOT_SUPPORTED;
    case WSHDRV_E_MODE_PROBE:  return STATUS_NOT_SUPPORTED;
    case WSHDRV_E_MODE_IRQ:    return STATUS_NOT_SUPPORTED;      // G5, not implemented
    case WSHDRV_E_REGMAP_NAME: return STATUS_DEVICE_CONFIGURATION_ERROR;
    case WSHDRV_E_NOKBD:       return STATUS_DEVICE_NOT_READY;
    case WSHDRV_E_PINS:        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    return STATUS_DEVICE_CONFIGURATION_ERROR;
}

NTSTATUS DriverEntry(_In_ PDRIVER_OBJECT DriverObject, _In_ PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG config;

    WDF_DRIVER_CONFIG_INIT(&config, WatariEvtDeviceAdd);
    config.DriverPoolTag = WSH_POOL_TAG;
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &config, WDF_NO_HANDLE);
}

// Creates the device, its context and the objects the later callbacks use. No hardware is read or written here.
NTSTATUS WatariEvtDeviceAdd(_In_ WDFDRIVER Driver, _Inout_ PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS pnp;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDFDEVICE device;
    PDEVICE_CONTEXT ctx;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&pnp);
    pnp.EvtDevicePrepareHardware = WatariEvtPrepareHardware;
    pnp.EvtDeviceReleaseHardware = WatariEvtReleaseHardware;
    pnp.EvtDeviceD0Entry = WatariEvtD0Entry;
    pnp.EvtDeviceD0Exit = WatariEvtD0Exit;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&attrs, DEVICE_CONTEXT);
    status = WdfDeviceCreate(&DeviceInit, &attrs, &device);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("devicecreate 0x%08x\n", status);
        return status;
    }
    ctx = WatariGetContext(device);
    status = WatariPollCreate(device, ctx);
    if (!NT_SUCCESS(status))
        WSH_LOG("pollcreate 0x%08x\n", status);
    return status;
}

// Reads the _DSD, applies the mode gate, then maps the memory resources. The mode is checked BEFORE anything is mapped:
// a node in any mode other than poll fails here with STATUS_NOT_SUPPORTED and nothing of the SoC is touched.
NTSTATUS WatariEvtPrepareHardware(_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Raw, _In_ WDFCMRESLIST Translated)
{
    PDEVICE_CONTEXT ctx = WatariGetContext(Device);
    wshdrv_verdict v;
    NTSTATUS status;

    UNREFERENCED_PARAMETER(Raw);

    status = WatariReadDsd(Device, &ctx->Props);
    if (!NT_SUCCESS(status)) {
        WSH_LOG("dsd 0x%08x\n", status);
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    v = wshdrv_check_props(&ctx->Props, &ctx->Mode);
    if (v != WSHDRV_OK) {
        WSH_LOG("refused: %s (mode '%s')\n", wshdrv_verdict_str(v),
                (ctx->Props.seen & WSHDRV_P_MODE) ? ctx->Props.mode : "?");
        return WatariNtOfVerdict(v);
    }
    ctx->RegMap = wshdrv_regmap_by_name(ctx->Props.regmap);   // not NULL: checked above

    status = WatariMapResources(ctx, Translated);
    if (!NT_SUCCESS(status)) {
        WatariUnmapResources(ctx);
        return status;
    }
    status = WatariPrepareLibraries(ctx);
    if (!NT_SUCCESS(status)) {
        WatariUnmapResources(ctx);
        return status;
    }
    return STATUS_SUCCESS;
}

NTSTATUS WatariEvtReleaseHardware(_In_ WDFDEVICE Device, _In_ WDFCMRESLIST Translated)
{
    UNREFERENCED_PARAMETER(Translated);
    WatariUnmapResources(WatariGetContext(Device));
    return STATUS_SUCCESS;
}

// Always a full bring-up from scratch: reset pulse, discovery, VHF child, poll timer. No state of earlier stages is assumed
// (ARCHITECTURE section 8). A failure fails D0 entry with a named status; there is no retry loop.
NTSTATUS WatariEvtD0Entry(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE PreviousState)
{
    PDEVICE_CONTEXT ctx = WatariGetContext(Device);
    NTSTATUS status;

    UNREFERENCED_PARAMETER(PreviousState);

    WdfWaitLockAcquire(ctx->BusLock, NULL);
    status = WatariBringUp(ctx);
    if (NT_SUCCESS(status))
        status = WatariVhfStart(Device, ctx);
    if (!NT_SUCCESS(status)) {
        WatariVhfStop(ctx);
        WatariQuiesce(ctx);
        WdfWaitLockRelease(ctx->BusLock);
        return status;
    }
    WatariVhfStartPointer(Device, ctx);
    InterlockedExchange(&ctx->Running, 1);
    WdfWaitLockRelease(ctx->BusLock);
    WatariPollStart(ctx);
    WSH_LOG("started, keyboard child up, polling every %u ms\n", WSH_POLL_PERIOD_MS);
    return STATUS_SUCCESS;
}

NTSTATUS WatariEvtD0Exit(_In_ WDFDEVICE Device, _In_ WDF_POWER_DEVICE_STATE TargetState)
{
    PDEVICE_CONTEXT ctx = WatariGetContext(Device);

    UNREFERENCED_PARAMETER(TargetState);

    InterlockedExchange(&ctx->Running, 0);
    WatariPollStop(ctx);                         // timer stopped and work item drained: no bus access runs any more
    WdfWaitLockAcquire(ctx->BusLock, NULL);
    WatariVhfStop(ctx);                          // key release report, then VhfDelete
    WatariQuiesce(ctx);                          // chip select off
    WdfWaitLockRelease(ctx->BusLock);
    return STATUS_SUCCESS;
}
