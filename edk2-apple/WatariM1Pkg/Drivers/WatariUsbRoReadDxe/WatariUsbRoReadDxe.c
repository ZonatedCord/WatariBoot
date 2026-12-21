/** @file
  Watari Boot, watari-usb gate G3: the TEST driver that lets the USB controller RUN and reads a mass-storage stick, read only.

  TEST BUILD ONLY (-D WATARI_M1_USB=TRUE, tools/build-edk2-m1.sh --usbg3), and it does something only when the layer's node says
  `watari,mode` = "dma" (which only a G3 layer test build can say: el2/boot/usb_windows.c). In any other mode nothing is touched
  and no xHCI is registered, so the stock XhciDxe never binds and USBCMD.R/S is never set.

  At entry:  DART verdict of the two instances (read only) -> G2's host init (WatariDwc3HostCore: core reset, host direction, HCH/CNR;
             no xHCI register written) -> AC64 check -> DART bypass (WatariDartCore) -> register the xHCI window as a
             NonDiscoverable device, DMA type from `watari,dma-type`. EDK2's XhciDxe / UsbBusDxe then enumerate at ConnectAll.
  After ConnectAll (called by the boot manager of this test build, TPL_APPLICATION, so hub timers run): wait, bounded, for a
             mass-storage interface (also behind hubs), find the Bulk-Only mass-storage interface, INQUIRY / TEST UNIT READY / READ CAPACITY(10) / READ(10) through our own
             read-only BOT code (no UsbMassStorageDxe, no Block I/O, no write opcode anywhere), block 0 and the first 64 MiB three
             times with CRC-32 and SHA-256, the coherency probe (TEST-STRATEGY 8), the DART error registers, and the addresses and
             completion codes of the controller's event ring; then the controller is disconnected (XhciDxe halts and resets it) and
             the xHCI handle's protocol removed; everything on screen, held for a photo.

  Design: docs/design/watari-usb/ (FR-7, DESIGN-IN-THE-SMALL 3.2; one module instead of the three of the design: DESIGN-STATUS).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <Uefi.h>
#include <IndustryStandard/Usb.h>
#include <Protocol/FdtClient.h>
#include <Protocol/GraphicsOutput.h>
#include <Protocol/NonDiscoverableDevice.h>
#include <Protocol/UsbIo.h>
#include <Protocol/WatariUsbG3.h>

#include <Library/BaseLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/CacheMaintenanceLib.h>
#include <Library/DebugLib.h>
#include <Library/DxeServicesTableLib.h>
#include <Library/IoLib.h>
#include <Library/MemoryAllocationLib.h>
#include <Library/NonDiscoverableDeviceRegistrationLib.h>
#include <Library/PrintLib.h>
#include <Library/UefiBootServicesTableLib.h>
#include <Library/UefiLib.h>
#include <Library/UefiUsbLib.h>

#include <Library/WatariUsbPlatformLib.h>

#include "../WatariDwc3HostDxe/WatariDwc3HostCore.h"
#include "../WatariUsbProbeDxe/WatariUsbProbeBlock.h"
#include "WatariDartCore.h"
#include "WatariUsbBotCore.h"
#include "WatariXhciRingCore.h"

#define LINES_MAX         28u                      /* a clean run uses 24: room for failure lines */
#define LINE_SIZE         80u
#define HOLD_SECONDS      60
#define BLOCK_MAX_SCALE   3
#define BLOCK_TITLE       "WATARI USB G3 (DMA, READ ONLY)"
#define XHCI_WINDOW       0x8000u                  /* what XhciDxe gets: the xHCI part below the DWC3 globals */
#define REGION_BYTES      (64u * 1024u * 1024u)
#define CHUNK_BYTES       (64u * 1024u)
#define PATTERN_LBA       2048u                    /* the block the stick image fills with 0x55 (coherency probe) */
#define USB_TIMEOUT_MS    5000u
#define ENUM_WAIT_MS      30000u                   /* at most this long for a mass-storage interface to appear (hubs included) */
#define ENUM_SETTLE_MS    3000u                    /* and this long with no new USB interface, so that a second one is seen too */
#define ENUM_STEP_MS      100u
#define MAX_CANDIDATES    4u

STATIC CHAR8          mLines[LINES_MAX][LINE_SIZE];
STATIC UINTN          mNumLines;
STATIC UINT64         mDwc3Base;
STATIC UINT64         mDartBase[WDA_INSTANCES];
STATIC BOOLEAN        mCoherent;
STATIC BOOLEAN        mRegistered;                  /* an xHCI was registered */
STATIC EFI_HANDLE     mXhciHandle;

STATIC EFI_GRAPHICS_OUTPUT_PROTOCOL  *mGop;
STATIC WUP_U32                       *mPixels;
STATIC UINTN                         mWidth, mHeight, mScale, mBlockH;

//
// Output
//
STATIC
VOID
Paint (
  IN CONST CHAR8  *Footer
  )
{
  if (mPixels == NULL) {
    return;
  }

  WupBlockRender (mPixels, (unsigned)mWidth, (unsigned)mScale, BLOCK_TITLE, &mLines[0][0], LINE_SIZE, (unsigned)mNumLines, Footer);
  mGop->Blt (mGop, (EFI_GRAPHICS_OUTPUT_BLT_PIXEL *)mPixels, EfiBltBufferToVideo, 0, 0, 0, mHeight - mBlockH, mWidth, mBlockH, 0);
}

STATIC
VOID
EFIAPI
Line (
  IN CONST CHAR8  *Format,
  ...
  )
{
  VA_LIST  Args;

  if (mNumLines == LINES_MAX) {
    return;
  }

  VA_START (Args, Format);
  AsciiVSPrint (mLines[mNumLines], LINE_SIZE, Format, Args);
  VA_END (Args);
  DEBUG ((DEBUG_ERROR, "%a\n", mLines[mNumLines]));
  mNumLines++;
}

STATIC
VOID
ScreenInit (
  VOID
  )
{
  if (EFI_ERROR (gBS->LocateProtocol (&gEfiGraphicsOutputProtocolGuid, NULL, (VOID **)&mGop)) || (mGop->Mode == NULL) ||
      (mGop->Mode->Info == NULL))
  {
    return;
  }

  mWidth  = mGop->Mode->Info->HorizontalResolution;
  mHeight = mGop->Mode->Info->VerticalResolution;
  mScale  = WupBlockScale ((unsigned)mWidth, (unsigned)mHeight, LINES_MAX, LINE_SIZE - 1, BLOCK_MAX_SCALE);
  if (mScale != 0) {
    mBlockH = WupBlockHeight (LINES_MAX, (unsigned)mScale);
    mPixels = AllocateZeroPool (mWidth * mBlockH * sizeof (WUP_U32));
  }
}

//
// MMIO for the pure cores
//
STATIC
UINT32
CoreRd (
  IN VOID    *Ctx,
  IN UINT64  Address
  )
{
  return WatariUsbRealOps ()->Read32 ((UINTN)Address);
}

STATIC
VOID
CoreWr (
  IN VOID    *Ctx,
  IN UINT64  Address,
  IN UINT32  Value
  )
{
  WatariUsbRealOps ()->Write32 ((UINTN)Address, Value);
}

STATIC
VOID
CoreDelay (
  IN VOID      *Ctx,
  IN unsigned  Us
  )
{
  gBS->Stall (Us);
}

STATIC CONST WDA_IO  mDartIo = { CoreRd, CoreWr, CoreDelay, NULL };

STATIC
VOID
DartLines (
  IN CONST CHAR8  *When
  )
{
  WDA_SNAPSHOT  Snap[WDA_INSTANCES];
  UINTN         I;

  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, mDartBase[I], &Snap[I]);
    Line (
      "USB: dart%d %a p2=%x cfg=%x en=%x err=%08x@%x_%08x tcr=%x,%x",
      (INT32)I,
      When,
      Snap[I].Params2,
      Snap[I].Config,
      Snap[I].StreamsEnable,
      Snap[I].Error,
      Snap[I].ErrorAddrHi,
      Snap[I].ErrorAddrLo,
      Snap[I].Tcr[0],
      Snap[I].Tcr[1]
      );
  }
}

//
// The transport of the BOT core over UsbIo
//
typedef struct {
  EFI_USB_IO_PROTOCOL  *UsbIo;
  UINT8                EpIn, EpOut, Interface;
} STICK;

STATIC
int
Bulk (
  IN     STICK   *S,
  IN     UINT8   Endpoint,
  IN OUT VOID    *Data,
  IN OUT UINTN   *Length
  )
{
  EFI_STATUS  Status;
  UINT32      Result;

  Result = 0;
  Status = S->UsbIo->UsbBulkTransfer (S->UsbIo, Endpoint, Data, Length, USB_TIMEOUT_MS, &Result);
  if (!EFI_ERROR (Status)) {
    return WUB_X_OK;
  }

  return ((Result & EFI_USB_ERR_STALL) != 0) ? WUB_X_STALL : WUB_X_ERROR;
}

STATIC
int
SendCbw (
  IN VOID           *Ctx,
  IN CONST UINT8    Cbw[WUB_CBW_LEN]
  )
{
  STICK  *S = Ctx;
  UINT8  Copy[WUB_CBW_LEN];
  UINTN  Length;

  CopyMem (Copy, Cbw, sizeof Copy);
  Length = sizeof Copy;
  return Bulk (S, S->EpOut, Copy, &Length);
}

STATIC
int
ReceiveIn (
  IN     VOID    *Ctx,
  OUT    VOID    *Data,
  IN OUT UINT32  *Length
  )
{
  STICK  *S = Ctx;
  UINTN  Len;
  int    Rc;

  Len     = *Length;
  Rc      = Bulk (S, S->EpIn, Data, &Len);
  *Length = (UINT32)Len;
  return Rc;
}

STATIC
VOID
ClearInHalt (
  IN VOID  *Ctx
  )
{
  STICK   *S = Ctx;
  UINT32  Result;

  UsbClearEndpointHalt (S->UsbIo, S->EpIn, &Result);
}

STATIC
VOID
ResetRecovery (
  IN VOID  *Ctx
  )
{
  STICK                   *S = Ctx;
  EFI_USB_DEVICE_REQUEST  Request;
  UINT32                  Result;

  ZeroMem (&Request, sizeof Request);
  Request.RequestType = 0x21;          /* host to device, class, interface */
  Request.Request     = 0xFF;          /* Bulk-Only Mass Storage Reset (no data) */
  Request.Index       = S->Interface;
  S->UsbIo->UsbControlTransfer (S->UsbIo, &Request, EfiUsbNoData, USB_TIMEOUT_MS, NULL, 0, &Result);
  gBS->Stall (100000);
  UsbClearEndpointHalt (S->UsbIo, S->EpIn, &Result);
  UsbClearEndpointHalt (S->UsbIo, S->EpOut, &Result);
}

//
// The bulk endpoints of a Bulk-Only mass-storage interface; FALSE for any other interface.
//
STATIC
BOOLEAN
IsStick (
  IN  EFI_USB_IO_PROTOCOL  *UsbIo,
  OUT STICK                *S
  )
{
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  EFI_USB_ENDPOINT_DESCRIPTOR   Ep;
  UINT8                         E;

  if (EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &If)) ||
      (If.InterfaceClass != 0x08) || (If.InterfaceSubClass != 0x06) || (If.InterfaceProtocol != 0x50))
  {
    return FALSE;
  }

  ZeroMem (S, sizeof *S);
  S->UsbIo     = UsbIo;
  S->Interface = If.InterfaceNumber;
  for (E = 0; E < If.NumEndpoints; E++) {
    if (EFI_ERROR (UsbIo->UsbGetEndpointDescriptor (UsbIo, E, &Ep)) || ((Ep.Attributes & 0x03) != USB_ENDPOINT_BULK)) {
      continue;
    }

    if ((Ep.EndpointAddress & 0x80) != 0) {
      S->EpIn = Ep.EndpointAddress;
    } else {
      S->EpOut = Ep.EndpointAddress;
    }
  }

  return (S->EpIn != 0) && (S->EpOut != 0);
}

//
// One look at the USB interfaces present now: how many, how many of them hubs, and the mass-storage ones.
//
STATIC
VOID
ScanUsb (
  OUT UINTN  *Count,
  OUT UINTN  *Hubs,
  OUT STICK  Sticks[MAX_CANDIDATES],
  OUT UINTN  *NumSticks
  )
{
  EFI_HANDLE                    *Handles;
  EFI_USB_IO_PROTOCOL           *UsbIo;
  EFI_USB_INTERFACE_DESCRIPTOR  If;
  UINTN                         I;

  *Count     = 0;
  *Hubs      = 0;
  *NumSticks = 0;
  if (EFI_ERROR (gBS->LocateHandleBuffer (ByProtocol, &gEfiUsbIoProtocolGuid, NULL, Count, &Handles))) {
    *Count = 0;
    return;
  }

  for (I = 0; I < *Count; I++) {
    if (EFI_ERROR (gBS->HandleProtocol (Handles[I], &gEfiUsbIoProtocolGuid, (VOID **)&UsbIo)) ||
        EFI_ERROR (UsbIo->UsbGetInterfaceDescriptor (UsbIo, &If)))
    {
      continue;
    }

    if (If.InterfaceClass == 0x09) {
      (*Hubs)++;
    } else if ((*NumSticks < MAX_CANDIDATES) && IsStick (UsbIo, &Sticks[*NumSticks])) {
      (*NumSticks)++;
    }
  }

  FreePool (Handles);
}

//
// Bounded wait at TPL_APPLICATION: UsbBusDxe's hub timers create the devices behind a hub while we Stall.
//
STATIC
UINTN
WaitForSticks (
  OUT STICK  Sticks[MAX_CANDIDATES]
  )
{
  UINTN  Count, Hubs, NumSticks, Last, Quiet, Waited;

  Last  = 0;
  Quiet = 0;
  for (Waited = 0; ; Waited += ENUM_STEP_MS) {
    ScanUsb (&Count, &Hubs, Sticks, &NumSticks);
    Quiet = (Count == Last) ? Quiet + ENUM_STEP_MS : 0;
    Last  = Count;
    if (((NumSticks != 0) && (Quiet >= ENUM_SETTLE_MS)) || (Waited >= ENUM_WAIT_MS)) {
      break;
    }

    gBS->Stall (ENUM_STEP_MS * 1000);
  }

  Line ("USB: enum interfaces=%d hubs=%d storage=%d after %d ms", (INT32)Count, (INT32)Hubs, (INT32)NumSticks, (INT32)Waited);
  return NumSticks;
}

STATIC
VOID
Hex (
  IN  CONST UINT8  *Data,
  IN  UINTN        Count,
  OUT CHAR8        *Out
  )
{
  UINTN  I;

  for (I = 0; I < Count; I++) {
    AsciiSPrint (Out + 2 * I, 3, "%02x", Data[I]);
  }
}

STATIC
UINTN
CountByte (
  IN CONST UINT8  *Data,
  IN UINTN        Size,
  IN UINT8        Value
  )
{
  UINTN  I;
  UINTN  N;

  N = 0;
  for (I = 0; I < Size; I++) {
    if (Data[I] == Value) {
      N++;
    }
  }

  return N;
}

//
// TEST-STRATEGY 8: a buffer full of dirty 0xAA lines, then a device read of a 0x55 block into it.
//
STATIC
VOID
CoherencyProbe (
  IN WUB_DEV  *Dev,
  IN UINT8    *Buffer,
  IN UINT32   BlockSize,
  IN UINT32   LastLba
  )
{
  UINTN  Reference55, Cached55, CachedAa, Inval55, InvalAa;
  int    Rc;

  if (LastLba < PATTERN_LBA) {
    Line ("USB: coherency SKIPPED (stick smaller than lba %d)", PATTERN_LBA);
    return;
  }

  //
  // What the block holds, from a clean buffer: without the 0x55 pattern the probe says nothing.
  //
  ZeroMem (Buffer, BlockSize);
  WriteBackInvalidateDataCacheRange (Buffer, BlockSize);
  Rc = WubRead10 (Dev, PATTERN_LBA, 1, BlockSize, Buffer);
  InvalidateDataCacheRange (Buffer, BlockSize);
  Reference55 = CountByte (Buffer, BlockSize, 0x55);
  if (Rc == WUB_OK) {
    SetMem (Buffer, BlockSize, 0xAA);
    MemoryFence ();
    Rc = WubRead10 (Dev, PATTERN_LBA, 1, BlockSize, Buffer);
  }

  if (Rc != WUB_OK) {
    Line ("USB: coherency FAIL read rc=%d", Rc);
    return;
  }

  Cached55 = CountByte (Buffer, BlockSize, 0x55);
  CachedAa = CountByte (Buffer, BlockSize, 0xAA);
  InvalidateDataCacheRange (Buffer, BlockSize);
  Inval55 = CountByte (Buffer, BlockSize, 0x55);
  InvalAa = CountByte (Buffer, BlockSize, 0xAA);
  Line (
    "USB: coherency %a cached 55=%d aa=%d inval 55=%d aa=%d %a",
    mCoherent ? "coherent" : "noncoherent",
    (INT32)Cached55,
    (INT32)CachedAa,
    (INT32)Inval55,
    (INT32)InvalAa,
    WubCoherencyVerdict (BlockSize, (UINT32)Reference55, (UINT32)Cached55, (UINT32)Inval55)
    );
}

//
// Read one candidate. FALSE when it has no readable medium (a card reader without a card): the caller tries the next one.
//
STATIC
BOOLEAN
ReadStick (
  IN STICK  *S
  )
{
  WUB_DEV     Dev;
  WUB_SHA256  Sha;
  EFI_USB_DEVICE_DESCRIPTOR  Device;
  UINT8       Inquiry[36];
  UINT8       Digest[32];
  CHAR8       Text[65];
  CHAR8       Vendor[25];
  UINT8       *Buffer;
  UINT32      LastLba, BlockSize, Lba, Blocks, Total, Crc;
  UINT64      Bytes;
  UINTN       I, Run;
  int         Rc;

  ZeroMem (&Dev, sizeof Dev);
  Dev.T.SendCbw       = SendCbw;
  Dev.T.ReceiveIn     = ReceiveIn;
  Dev.T.ClearInHalt   = ClearInHalt;
  Dev.T.ResetRecovery = ResetRecovery;
  Dev.T.Delay         = CoreDelay;
  Dev.T.Ctx           = S;
  if (!EFI_ERROR (S->UsbIo->UsbGetDeviceDescriptor (S->UsbIo, &Device))) {
    Line ("USB: stick %04x:%04x bcdusb=%04x bulk in=%02x out=%02x", Device.IdVendor, Device.IdProduct, Device.BcdUSB, S->EpIn, S->EpOut);
  }

  Rc = WubInquiry (&Dev, Inquiry);
  if (Rc != WUB_OK) {
    Line ("USB: scsi FAIL inquiry rc=%d", Rc);
    return FALSE;
  }

  for (I = 0; I < 24; I++) {
    Vendor[I] = ((Inquiry[8 + I] >= 0x20) && (Inquiry[8 + I] < 0x7f)) ? (CHAR8)Inquiry[8 + I] : '.';
  }

  Vendor[24] = 0;
  Rc         = WubWaitReady (&Dev, 30);
  if (Rc == WUB_OK) {
    Rc = WubReadCapacity (&Dev, &LastLba, &BlockSize);
  }

  if (Rc != WUB_OK) {
    Line ("USB: scsi FAIL ready/capacity rc=%d (%a)", Rc, Vendor);
    return FALSE;
  }

  Line ("USB: scsi '%a' lastlba=%u bs=%u", Vendor, LastLba, BlockSize);

  Buffer = AllocatePages (EFI_SIZE_TO_PAGES (CHUNK_BYTES));
  if (Buffer == NULL) {
    Line ("USB: FAIL no buffer");
    return TRUE;
  }

  Rc = WubRead10 (&Dev, 0, 1, BlockSize, Buffer);
  if (Rc != WUB_OK) {
    Line ("USB: block0 FAIL rc=%d", Rc);
    goto Done;
  }

  Hex (Buffer, 16, Text);
  Line ("USB: block0 buf=%lx first16=%a sig=%02x%02x", (UINT64)(UINTN)Buffer, Text, Buffer[510], Buffer[511]);
  WubSha256Init (&Sha);
  WubSha256Update (&Sha, Buffer, BlockSize);
  WubSha256Final (&Sha, Digest);
  Hex (Digest, 32, Text);
  Line ("USB: b0=%a", Text);
  Line ("USB: block0 crc32=%08x bytes=%u", WubCrc32 (0, Buffer, BlockSize), BlockSize);

  CoherencyProbe (&Dev, Buffer, BlockSize, LastLba);

  Total = REGION_BYTES / BlockSize;
  if (LastLba < Total - 1) {
    Total = LastLba + 1;                   /* smaller stick: what exists, and the byte count says so */
  }

  Line ("USB: region lba=0 blocks=%u bytes=%lu, 3 runs", Total, (UINT64)Total * BlockSize);
  for (Run = 1; Run <= 3; Run++) {
    WubSha256Init (&Sha);
    Crc   = 0;
    Bytes = 0;
    for (Lba = 0; Lba < Total; Lba += Blocks) {
      Blocks = CHUNK_BYTES / BlockSize;
      if (Blocks > Total - Lba) {
        Blocks = Total - Lba;
      }

      SetMem (Buffer, Blocks * BlockSize, 0xAA);      /* a lost transfer cannot look like the previous chunk */
      Rc = WubRead10 (&Dev, Lba, Blocks, BlockSize, Buffer);
      if (Rc != WUB_OK) {
        Line ("USB: run%d FAIL rc=%d at lba=%u", (INT32)Run, Rc, Lba);
        goto Done;
      }

      WubSha256Update (&Sha, Buffer, Blocks * BlockSize);
      Crc    = WubCrc32 (Crc, Buffer, Blocks * BlockSize);
      Bytes += Blocks * BlockSize;
      if ((Bytes % (8 * 1024 * 1024)) == 0) {
        CHAR8  Footer[LINE_SIZE];

        AsciiSPrint (Footer, sizeof Footer, "USB: RUN %d: %lu MIB", (INT32)Run, Bytes >> 20);
        Paint (Footer);
      }
    }

    WubSha256Final (&Sha, Digest);
    Hex (Digest, 32, Text);
    Line ("USB: run%d crc32=%08x bytes=%lu sha256:", (INT32)Run, Crc, Bytes);
    Line ("USB: h%d=%a", (INT32)Run, Text);
    Paint ("USB: READING");
  }

Done:
  FreePages (Buffer, EFI_SIZE_TO_PAGES (CHUNK_BYTES));
  return TRUE;
}

//
// Leave the controller quiet: disconnect the whole stack (UsbBusDxe's children go first, XhciDxe's Stop halts and resets the
// controller) and remove the xHCI handle's device protocol so that no later ConnectAll can start it again. The DART bypass stays set.
//
STATIC
VOID
StopController (
  VOID
  )
{
  CONST WATARI_MMIO_OPS  *Ops = WatariUsbRealOps ();
  UINTN                  Base = (UINTN)mDwc3Base;
  UINT32                 CapLength, Usbcmd, Usbsts;
  EFI_STATUS             Status;
  VOID                   *Device;

  Status = gBS->DisconnectController (mXhciHandle, NULL, NULL);
  if (!EFI_ERROR (Status) &&
      !EFI_ERROR (gBS->HandleProtocol (mXhciHandle, &gEdkiiNonDiscoverableDeviceProtocolGuid, &Device)))
  {
    Status = gBS->UninstallProtocolInterface (mXhciHandle, &gEdkiiNonDiscoverableDeviceProtocolGuid, Device);
  }

  CapLength = Ops->Read32 (Base) & 0xff;
  Usbcmd    = Ops->Read32 (Base + CapLength);
  Usbsts    = Ops->Read32 (Base + CapLength + 4);
  Line (
    "USB: stop %r usbcmd=%x usbsts=%x %a",
    Status,
    Usbcmd,
    Usbsts,
    (!EFI_ERROR (Status) && ((Usbcmd & WUH_USBCMD_RS) == 0) && ((Usbsts & WUH_USBSTS_HCH) != 0)) ? "halted" : "NOT HALTED: POWER OFF"
    );
}

//
// What the stock XhciDxe gave the controller: the addresses (above 4 GB = DMA through the bypass) and the completion codes.
//
STATIC
VOID
RingLines (
  VOID
  )
{
  CONST WATARI_MMIO_OPS  *Ops = WatariUsbRealOps ();
  UINTN                  Base = (UINTN)mDwc3Base;
  UINT32                 CapLength, Runtime, ErstSize, I, Count;
  UINT64                 Dcbaap, Erstba, SegBase;
  WXR_SUMMARY            Sum;

  CapLength = Ops->Read32 (Base) & 0xff;
  Runtime   = Ops->Read32 (Base + 0x18) & ~0x1fu;
  if (Runtime + 0x40 > XHCI_WINDOW) {
    Line ("USB: ring FAIL rtsoff=%x", Runtime);
    return;
  }

  Dcbaap   = Ops->Read32 (Base + CapLength + 0x30) | LShiftU64 (Ops->Read32 (Base + CapLength + 0x34), 32);
  ErstSize = Ops->Read32 (Base + Runtime + 0x28) & 0xffff;
  Erstba   = Ops->Read32 (Base + Runtime + 0x30) | LShiftU64 (Ops->Read32 (Base + Runtime + 0x34), 32);
  Line (
    "USB: xhci usbcmd=%x usbsts=%x dcbaap=%lx erstba=%lx",
    Ops->Read32 (Base + CapLength),
    Ops->Read32 (Base + CapLength + 4),
    Dcbaap,
    Erstba
    );
  if ((Erstba == 0) || (ErstSize == 0) || (ErstSize > 16)) {
    return;
  }

  ZeroMem (&Sum, sizeof Sum);
  for (I = 0; I < ErstSize; I++) {
    if (WxrErstSegment ((CONST WXR_ERST_ENTRY *)(UINTN)(Erstba & ~0x3fULL) + I, &SegBase, &Count)) {
      WxrSummarise ((CONST WXR_TRB *)(UINTN)SegBase, Count, &Sum);
    }
  }

  Line (
    "USB: events>=%u xfer=%u cmd=%u port=%u err=%u cc=%u hiptr=%lx",
    Sum.Events,
    Sum.Transfers,
    Sum.Commands,
    Sum.PortChanges,
    Sum.Errors,
    Sum.FirstError,
    Sum.HighestPointer
    );
}

//
// Noncoherent DMA only: EDK2's NonDiscoverablePciIo allocates the controller's common buffers as uncached memory and refuses when
// the RAM's GCD capabilities have neither WC nor UC, which is how this firmware declares its RAM; XhciDxe then ASSERTs [verified:
// bench 2026-12-21, XhciSched.c]. Add the WC capability to system memory, in this test build and only for this DMA type.
//
STATIC
VOID
AllowUncachedRam (
  VOID
  )
{
  EFI_GCD_MEMORY_SPACE_DESCRIPTOR  *Map;
  UINTN                            Count;
  UINTN                            I;
  UINTN                            Failed;

  if (EFI_ERROR (gDS->GetMemorySpaceMap (&Count, &Map))) {
    Line ("USB: noncoherent FAIL no memory map");
    return;
  }

  Failed = 0;
  for (I = 0; I < Count; I++) {
    if ((Map[I].GcdMemoryType == EfiGcdMemoryTypeSystemMemory) && ((Map[I].Capabilities & EFI_MEMORY_WC) == 0) &&
        EFI_ERROR (gDS->SetMemorySpaceCapabilities (Map[I].BaseAddress, Map[I].Length, Map[I].Capabilities | EFI_MEMORY_WC)))
    {
      Failed++;
    }
  }

  FreePool (Map);
  if (Failed != 0) {
    Line ("USB: noncoherent FAIL %d RAM ranges refuse WC", (INT32)Failed);
  }
}

STATIC
VOID
EFIAPI
RunG3 (
  VOID
  )
{
  STATIC BOOLEAN  Ran;
  STICK           Sticks[MAX_CANDIDATES];
  UINTN           NumSticks, Count, Hubs;
  EFI_TPL         OldTpl;
  UINTN           I;
  CHAR8           Footer[LINE_SIZE];

  if (Ran) {
    return;
  }

  Ran = TRUE;
  gBS->SetWatchdogTimer (0, 0, 0, NULL);       /* the wait, the three runs and the hold must not be cut short */
  ScreenInit ();
  Print (L"USB: G3 reading the stick (read only)\n");
  if (mRegistered) {
    Paint ("USB: LOOKING FOR THE STICK");
    WaitForSticks (Sticks);
    //
    // From here to the end of the reads at TPL_CALLBACK: the hub timers cannot run, so a hub dropping and re-enumerating cannot
    // free the UsbIo we hold. Scan once more under that TPL: these are the pointers used.
    //
    OldTpl = gBS->RaiseTPL (TPL_CALLBACK);
    ScanUsb (&Count, &Hubs, Sticks, &NumSticks);
    if (NumSticks == 0) {
      Line ("USB: stick FAIL no mass storage found");
    }

    for (I = 0; I < NumSticks; I++) {
      Paint ("USB: READING");
      if (ReadStick (&Sticks[I])) {
        break;
      }
    }

    RingLines ();                              /* before the stop: XhciDxe frees the rings */
    gBS->RestoreTPL (OldTpl);
    StopController ();
  }

  DartLines ("post");
  Line ("USB: g3 done");

  for (I = 0; I < mNumLines; I++) {
    Print (L"%a\n", mLines[I]);
  }

  for (I = 0; I < HOLD_SECONDS; I++) {
    AsciiSPrint (Footer, sizeof Footer, "USB: G3 DONE, HOLDING %d S", (INT32)(HOLD_SECONDS - I));
    Paint (Footer);
    gBS->Stall (1000000);
  }
}

STATIC WATARI_USB_G3_PROTOCOL  mG3Protocol = { RunG3 };

EFI_STATUS
EFIAPI
WatariUsbRoReadEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS           Status;
  WATARI_USB_NODE      Node;
  FDT_CLIENT_PROTOCOL  *FdtClient;
  INT32                FdtNode;
  CONST VOID           *Prop;
  UINT32               Size;
  WDA_SNAPSHOT         Snap[WDA_INSTANCES];
  WDA_VERDICT          Verdict;
  WUH_CFG              Cfg;
  WUH_IO               Io;
  STATIC WUH_RESULT    Result;
  EFI_HANDLE           Handle;
  EFI_GUID             G3Guid = WATARI_USB_G3_PROTOCOL_GUID;
  UINTN                I;
  int                  Rc;

  Status = WatariUsbGetNode (&Node);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: g3 nothing to do (node %r)\n", Status));
    return EFI_SUCCESS;
  }

  if (Node.Mode != WATARI_USB_MODE_DMA) {
    DEBUG ((DEBUG_ERROR, "USB: g3 mode=%u is not dma: nothing touched, no xHCI registered\n", Node.Mode));
    return EFI_SUCCESS;
  }

  if (((Node.PoweredMask & 0x7) != 0x7) || (Node.DartBase[0] == 0) || (Node.DartBase[1] == 0) || (Node.Dwc3Len < WUH_DWC3_MIN_LEN)) {
    DEBUG ((DEBUG_ERROR, "USB: g3 FAIL node (powered=%x, three windows needed): nothing touched\n", Node.PoweredMask));
    return EFI_SUCCESS;
  }

  //
  // DMA type: absent or unknown means noncoherent (EDK2 then does the cache maintenance).
  //
  mCoherent = FALSE;
  if (!EFI_ERROR (gBS->LocateProtocol (&gFdtClientProtocolGuid, NULL, (VOID **)&FdtClient)) &&
      !EFI_ERROR (FdtClient->FindCompatibleNode (FdtClient, WATARI_USB_COMPATIBLE, &FdtNode)) &&
      !EFI_ERROR (FdtClient->GetNodeProperty (FdtClient, FdtNode, "watari,dma-type", &Prop, &Size)) &&
      (Size == sizeof "coherent") && (AsciiStrCmp (Prop, "coherent") == 0))
  {
    mCoherent = TRUE;
  }

  mDwc3Base    = Node.Dwc3Base;
  mDartBase[0] = Node.DartBase[0];
  mDartBase[1] = Node.DartBase[1];
  Status       = WatariUsbMapWindow (Node.Dwc3Base, Node.Dwc3Len);
  for (I = 0; (I < WDA_INSTANCES) && !EFI_ERROR (Status); I++) {
    Status = WatariUsbMapWindow (mDartBase[I], SIZE_16KB);
  }

  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: g3 FAIL map %r\n", Status));
    return EFI_SUCCESS;
  }

  Line ("USB: g3 ctl=%u dwc3=%lx dma-type=%a", Node.Ctl, Node.Dwc3Base, mCoherent ? "coherent" : "noncoherent");

  //
  // Verdict first (reads only): a locked or faulted DART means the controller is not even reset.
  //
  for (I = 0; I < WDA_INSTANCES; I++) {
    WdaProbe (&mDartIo, mDartBase[I], &Snap[I]);
  }

  Verdict = WdaDecide (Snap);
  DartLines ("pre");
  Line ("USB: dart verdict=%a", WdaVerdictName (Verdict));
  if ((Verdict != WdaCanSetBypass) && (Verdict != WdaAlreadyBypass)) {
    Line ("USB: g3 STOP (dart): no DMA, no xHCI registered");
    goto Publish;
  }

  ZeroMem (&Cfg, sizeof Cfg);
  Cfg.ModeIsHost = 1;                        /* dma includes everything host does */
  Cfg.Powered    = Node.PoweredMask;
  Cfg.HaveDwc3   = 1;
  Cfg.HaveDart0  = 1;
  Cfg.HaveDart1  = 1;
  Cfg.Dwc3Base   = Node.Dwc3Base;
  Cfg.Dwc3Len    = Node.Dwc3Len;
  Io.Read32      = CoreRd;
  Io.Write32     = CoreWr;
  Io.Delay       = CoreDelay;
  Io.Ctx         = NULL;
  WuhRun (&Cfg, &Io, &Result);
  for (I = 0; I < Result.NumLines; I++) {
    DEBUG ((DEBUG_ERROR, "%a\n", Result.Lines[I]));
  }

  Line ("%a", (Result.NumLines != 0) ? Result.Lines[Result.NumLines - 1] : "USB: host init FAIL");
  if (!Result.Ok) {
    Line ("USB: g3 STOP (host init): no DMA, no xHCI registered");
    goto Publish;
  }

  if ((Result.Hccparams1 & 1) == 0) {
    Line ("USB: g3 STOP AC64=0 (no RAM below 4 GB on this machine): no DMA");
    goto Publish;
  }

  Rc = WdaApplyBypass (&mDartIo, mDartBase, 1);
  if (Rc != WDA_OK) {
    Line ("USB: g3 STOP dart bypass rc=%d: no xHCI registered", Rc);
    goto Publish;
  }

  if (!mCoherent) {
    AllowUncachedRam ();
  }

  Handle = NULL;
  Status = RegisterNonDiscoverableMmioDevice (
             NonDiscoverableDeviceTypeXhci,
             mCoherent ? NonDiscoverableDeviceDmaTypeCoherent : NonDiscoverableDeviceDmaTypeNonCoherent,
             NULL,
             &Handle,
             1,
             (UINTN)Node.Dwc3Base,
             (UINTN)XHCI_WINDOW
             );
  Line ("USB: bypass set, xhci registered %r", Status);
  mRegistered = !EFI_ERROR (Status);
  mXhciHandle = Handle;

Publish:
  Handle = NULL;
  Status = gBS->InstallProtocolInterface (&Handle, &G3Guid, EFI_NATIVE_INTERFACE, &mG3Protocol);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "USB: FAIL g3 hook %r\n", Status));
  }

  return EFI_SUCCESS;
}
