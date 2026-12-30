// SPDX-License-Identifier: MIT
// WatariSpiHid.sys: KMDF HID source driver on VHF for the internal keyboard of the M1 MacBook (watari-spi-kbd, task K-13).
// Windows side only. The logic is in wshdrv_glue.c and in the libraries of drivers/spi-hid: this driver is glue.
// BUILD NOT VERIFIED: written for the WDK headers from public documentation, never compiled (README.md).
#ifndef WATARI_SPI_HID_H
#define WATARI_SPI_HID_H

#include <ntddk.h>
#include <wdf.h>
#include <ntstrsafe.h>
#include <hidport.h>
#include <vhf.h>

#include "wshdrv_glue.h"

#define WSH_POOL_TAG        'iHsW'      // "WsHi" in a pool dump
#define WSH_NUM_WINDOWS     3u          // spi3, pinctrl_ap, pinctrl_nub (ARCHITECTURE section 4)
#define WSH_POLL_PERIOD_MS  8u          // NFR-8: at most 10 ms [hypothesis: the timer may round it up, measured at G4]

// Panel string, as in the design: "SPIKBD: <text>". Error level so that it shows without a debug mask.
#define WSH_LOG(...) DbgPrintEx(DPFLTR_IHVDRIVER_ID, DPFLTR_ERROR_LEVEL, "SPIKBD: " __VA_ARGS__)

typedef struct _WSH_WINDOW {
    PUCHAR  Base;                       // MmMapIoSpaceEx, NULL when not mapped
    SIZE_T  Length;
    PHYSICAL_ADDRESS Pa;
    ULONGLONG QpcFreq;                  // copy of the performance counter frequency: wsh_io has one ctx for rd/wr/time
} WSH_WINDOW;

typedef struct _DEVICE_CONTEXT {
    // ---- hardware, set in EvtDevicePrepareHardware ----
    WSH_WINDOW        Win[WSH_NUM_WINDOWS];
    ULONG             MemoryResources;
    ULONG             InterruptResources;      // counted only: the poll mode takes no interrupt
    wshdrv_props      Props;
    enum wsh_mode     Mode;
    const wsh_regmap *RegMap;

    // ---- library state, owned by the bus lock ----
    wsh_io            IoCtrl, IoEnable, IoReady;
    uint32_t          EnablePins[1], ReadyPins[1];
    wsh_pinmap        PinEnable, PinReady;
    wsh_ctrl          Ctrl;
    BOOLEAN           CtrlReady;
    wshdrv_ops        Ops;
    wshdrv_link       Link;
    wsh_disc          Disc;
    wsh_input         Input;
    LARGE_INTEGER     QpcFreq;

    // ---- the keyboard child ----
    UCHAR             KbdDesc[WSH_DESC_MAX];
    ULONG             KbdDescLen;
    wsh_hid_summary   KbdSummary;
    VHFHANDLE         Vhf;
    UCHAR             Frame[WSH_MSG_MAX];      // report as submitted (bus lock)

    // ---- the pointer child (the trackpad), optional: PtrDescLen 0 or VhfPointer NULL means none ----
    UCHAR             PtrDesc[WSH_DESC_MAX];
    ULONG             PtrDescLen;
    wsh_hid_summary   PtrSummary;
    wsh_input         PtrInput;
    VHFHANDLE         VhfPointer;
    BOOLEAN           PtrLogged;               // one line per D0 for whatever goes wrong while polling (bus lock)

    // ---- polling ----
    // BusLock: controller access (work item, later feature reports); never a DPC. It is held across VhfDelete(.., TRUE) in D0Exit,
    // so NO VHF callback may take it (deadlock).
    WDFWAITLOCK       BusLock;
    WDFTIMER          PollTimer;               // DISPATCH level, only enqueues the work item
    WDFWORKITEM       PollWork;
    volatile LONG     Running;
    wshdrv_poll       Poll;                    // releases, backoff and counters (bus lock)
} DEVICE_CONTEXT, *PDEVICE_CONTEXT;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(DEVICE_CONTEXT, WatariGetContext)

// Driver.c
NTSTATUS WatariNtOf(wshdrv_nt n);
NTSTATUS WatariNtOfVerdict(wshdrv_verdict v);

// Acpi.c: the _DSD of the device into Props. A property that is absent is simply not set.
NTSTATUS WatariReadDsd(_In_ WDFDEVICE Device, _Out_ wshdrv_props *Props);

// Hw.c
NTSTATUS WatariMapResources(_In_ PDEVICE_CONTEXT Ctx, _In_ WDFCMRESLIST Translated);
VOID     WatariUnmapResources(_In_ PDEVICE_CONTEXT Ctx);
NTSTATUS WatariPrepareLibraries(_In_ PDEVICE_CONTEXT Ctx);   // pin maps, wsh_io, ops (no register is touched)
NTSTATUS WatariBringUp(_In_ PDEVICE_CONTEXT Ctx);            // controller init, reset pulse, discovery, child picks
VOID     WatariQuiesce(_In_ PDEVICE_CONTEXT Ctx);            // chip select released, best effort

// Vhf.c
NTSTATUS WatariVhfStart(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx);
VOID     WatariVhfStartPointer(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx);   // optional, after the keyboard; never fails D0
VOID     WatariVhfStop(_In_ PDEVICE_CONTEXT Ctx);
NTSTATUS WatariPollCreate(_In_ WDFDEVICE Device, _In_ PDEVICE_CONTEXT Ctx);   // timer, work item and lock objects
VOID     WatariPollStart(_In_ PDEVICE_CONTEXT Ctx);
VOID     WatariPollStop(_In_ PDEVICE_CONTEXT Ctx);

#endif
