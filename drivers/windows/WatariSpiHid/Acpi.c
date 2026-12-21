// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: reads the _DSD device properties of the ACPI node (wsh,mode, wsh,regmap, wsh,enable-pin, ...).
// The package is evaluated with IOCTL_ACPI_EVAL_METHOD_EX sent to the next lower driver and walked defensively: every
// length is checked against the buffer, nesting is bounded, unknown properties are ignored (wshdrv_props_set).
// BUILD NOT VERIFIED: the ACPI_METHOD_ARGUMENT walk follows the public acpiioct.h documentation, never compiled.
#include "WatariSpiHid.h"
#include <acpiioct.h>

#define WSH_DSD_BUFFER_BYTES 4096u
#define WSH_DSD_DEPTH_MAX    6u
#define WSH_DSD_NAME_MAX     40u

static BOOLEAN ArgFits(_In_ PACPI_METHOD_ARGUMENT A, _In_ PUCHAR End)
{
    PUCHAR p = (PUCHAR)A;

    if (p + FIELD_OFFSET(ACPI_METHOD_ARGUMENT, Data) > End)
        return FALSE;
    return (p + ACPI_METHOD_ARGUMENT_LENGTH(A->DataLength)) <= End;
}

static BOOLEAN IsPackage(_In_ PACPI_METHOD_ARGUMENT A)
{
    return A->Type == ACPI_METHOD_ARGUMENT_PACKAGE || A->Type == ACPI_METHOD_ARGUMENT_PACKAGE_EX;
}

// A string argument into a bounded, NUL-terminated copy (DataLength includes the terminator for strings; do not rely on it).
static VOID CopyString(_In_ PACPI_METHOD_ARGUMENT A, _Out_writes_(Cap) PCHAR Out, _In_ ULONG Cap)
{
    ULONG n = A->DataLength < Cap - 1u ? A->DataLength : Cap - 1u;
    ULONG i;

    RtlCopyMemory(Out, A->Data, n);
    Out[n] = 0;
    for (i = 0; i < n; i++) {
        if (Out[i] == 0)
            break;
    }
    Out[i] = 0;
}

static BOOLEAN IntValue(_In_ PACPI_METHOD_ARGUMENT A, _Out_ PULONG64 V)
{
    ULONG64 v64 = 0;

    *V = 0;                                             // defined on every path (Code Analysis C6101)
    if (A->DataLength == sizeof(ULONG)) {
        *V = A->Argument;
        return TRUE;
    }
    if (A->DataLength == sizeof(ULONG64)) {
        RtlCopyMemory(&v64, A->Data, sizeof v64);       // not aligned: copy
        *V = v64;
        return TRUE;
    }
    return FALSE;
}

// A property is a package of exactly two elements: a string name and a string or integer value (ACPI 6.x, _DSD).
static BOOLEAN AsProperty(_In_ PACPI_METHOD_ARGUMENT Pkg, _In_ PUCHAR End, _Inout_ wshdrv_props *P)
{
    PUCHAR data = Pkg->Data;
    PUCHAR dataEnd = data + Pkg->DataLength;
    PACPI_METHOD_ARGUMENT name = (PACPI_METHOD_ARGUMENT)data;
    PACPI_METHOD_ARGUMENT val;
    CHAR nameBuf[WSH_DSD_NAME_MAX];
    CHAR strBuf[WSHDRV_STR_MAX + 8];
    ULONG64 num = 0;
    int r;

    if (dataEnd > End || !ArgFits(name, dataEnd) || name->Type != ACPI_METHOD_ARGUMENT_STRING)
        return FALSE;
    val = ACPI_METHOD_NEXT_ARGUMENT(name);
    if (!ArgFits(val, dataEnd) || (PUCHAR)ACPI_METHOD_NEXT_ARGUMENT(val) != dataEnd)
        return FALSE;                                   // not exactly two elements
    if (name->DataLength >= sizeof nameBuf)
        return FALSE;                                   // a name that does not fit is rejected, never truncated
    CopyString(name, nameBuf, sizeof nameBuf);
    if (val->Type == ACPI_METHOD_ARGUMENT_STRING) {
        CopyString(val, strBuf, sizeof strBuf);
        r = wshdrv_props_set(P, nameBuf, strBuf, 0);
    } else if (val->Type == ACPI_METHOD_ARGUMENT_INTEGER && IntValue(val, &num)) {
        r = wshdrv_props_set(P, nameBuf, NULL, num);
    } else {
        return FALSE;
    }
    if (r < 0)
        WSH_LOG("_DSD: bad value for %s\n", nameBuf);
    return TRUE;
}

static VOID Walk(_In_ PACPI_METHOD_ARGUMENT A, _In_ PUCHAR End, _In_ ULONG Depth, _Inout_ wshdrv_props *P)
{
    PUCHAR dataEnd;
    PACPI_METHOD_ARGUMENT c;

    if (Depth > WSH_DSD_DEPTH_MAX || !ArgFits(A, End) || !IsPackage(A))
        return;
    if (AsProperty(A, End, P))
        return;
    dataEnd = A->Data + A->DataLength;
    if (dataEnd > End)
        return;
    for (c = (PACPI_METHOD_ARGUMENT)A->Data; ArgFits(c, dataEnd); c = ACPI_METHOD_NEXT_ARGUMENT(c))
        Walk(c, dataEnd, Depth + 1u, P);
}

NTSTATUS WatariReadDsd(_In_ WDFDEVICE Device, _Out_ wshdrv_props *Props)
{
    ACPI_EVAL_INPUT_BUFFER_EX in;
    WDF_MEMORY_DESCRIPTOR inDesc, outDesc;
    WDF_OBJECT_ATTRIBUTES attrs;
    WDF_REQUEST_SEND_OPTIONS opts;
    WDFMEMORY mem = NULL;
    PVOID buf = NULL;
    NTSTATUS status;
    ULONG_PTR got = 0;
    PACPI_EVAL_OUTPUT_BUFFER out;

    wshdrv_props_init(Props);

    RtlZeroMemory(&in, sizeof in);
    in.Signature = ACPI_EVAL_INPUT_BUFFER_SIGNATURE_EX;
    status = RtlStringCbCopyA(in.MethodName, sizeof in.MethodName, "_DSD");
    if (!NT_SUCCESS(status))
        return status;

    WDF_OBJECT_ATTRIBUTES_INIT(&attrs);
    attrs.ParentObject = Device;
    status = WdfMemoryCreate(&attrs, NonPagedPoolNx, WSH_POOL_TAG, WSH_DSD_BUFFER_BYTES, &mem, &buf);
    if (!NT_SUCCESS(status))
        return status;
    RtlZeroMemory(buf, WSH_DSD_BUFFER_BYTES);

    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&inDesc, &in, sizeof in);
    WDF_MEMORY_DESCRIPTOR_INIT_HANDLE(&outDesc, mem, NULL);
    WDF_REQUEST_SEND_OPTIONS_INIT(&opts, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&opts, WDF_REL_TIMEOUT_IN_SEC(5));

    status = WdfIoTargetSendIoctlSynchronously(WdfDeviceGetIoTarget(Device), NULL, IOCTL_ACPI_EVAL_METHOD_EX,
                                               &inDesc, &outDesc, &opts, &got);
    if (NT_SUCCESS(status)) {
        out = (PACPI_EVAL_OUTPUT_BUFFER)buf;
        if (got < sizeof(ACPI_EVAL_OUTPUT_BUFFER) || got > WSH_DSD_BUFFER_BYTES ||
            out->Signature != ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE || out->Length > got || out->Count == 0) {
            status = STATUS_DEVICE_CONFIGURATION_ERROR;
        } else {
            PUCHAR end = (PUCHAR)buf + got;
            PACPI_METHOD_ARGUMENT a = out->Argument;
            ULONG n;

            for (n = 0; n < out->Count && ArgFits(a, end); n++, a = ACPI_METHOD_NEXT_ARGUMENT(a))
                Walk(a, end, 0, Props);
        }
    }
    WdfObjectDelete(mem);
    return status;
}
