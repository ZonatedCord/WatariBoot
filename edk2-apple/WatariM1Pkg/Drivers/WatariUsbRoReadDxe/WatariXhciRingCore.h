/** @file
  Watari Boot, watari-usb gate G3: the xHCI ring structures the test driver LOOKS AT after the transfers. The rings themselves are
  built and run by the stock EDK2 XhciDxe; this file never writes them. It reads the event ring through the Event Ring Segment
  Table and summarises it: how many events, which completion codes, and the physical addresses the controller was given (the
  evidence that DMA ran above 4 GB, i.e. through the DART bypass).

  Layouts [verified: xHCI 1.2, public: TRB 6.4 (parameter, status, control with cycle bit 0 and type 15:10), event TRBs 6.4.2
  (completion code status 31:24; Transfer Event 32, Command Completion 33, Port Status Change 34), Event Ring Segment Table entry
  6.5 (segment base 63:6, size 15:0)]. Plain C: DXE driver and host tests (-DWXR_HOST).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_XHCI_RING_CORE_H_
#define WATARI_XHCI_RING_CORE_H_

#ifdef WXR_HOST
#include <stdint.h>
typedef uint32_t  WXR_U32;
typedef uint64_t  WXR_U64;
#else
#include <Base.h>
typedef UINT32  WXR_U32;
typedef UINT64  WXR_U64;
#endif

typedef struct {
  WXR_U32  ParamLo, ParamHi, Status, Control;
} WXR_TRB;

typedef struct {
  WXR_U32  BaseLo, BaseHi, Size, Reserved;
} WXR_ERST_ENTRY;

#define WXR_TRB_TRANSFER_EVENT       32u
#define WXR_TRB_COMMAND_COMPLETION   33u
#define WXR_TRB_PORT_STATUS_CHANGE   34u
#define WXR_CC_SUCCESS               1u
#define WXR_CC_SHORT_PACKET          13u
#define WXR_MAX_SEGMENT              4096u      /* TRBs per segment, the xHCI maximum (6.5) */

WXR_U32 WxrTrbType (const WXR_TRB *Trb);
WXR_U32 WxrCompletionCode (const WXR_TRB *Trb);
WXR_U64 WxrTrbParameter (const WXR_TRB *Trb);
/* A TRB with this parameter, completion code (event TRBs), type and cycle bit. */
void WxrTrbMake (WXR_TRB *Trb, WXR_U64 Parameter, WXR_U32 CompletionCode, WXR_U32 Type, WXR_U32 Cycle);

/* Segment base and TRB count of one ERST entry; 0 = not usable (null base or a size outside 16..4096). */
int WxrErstSegment (const WXR_ERST_ENTRY *Entry, WXR_U64 *Base, WXR_U32 *Count);

typedef struct {
  WXR_U32  Events, Transfers, Commands, PortChanges, Errors;
  WXR_U32  FirstError;          /* completion code of the first event that is neither success nor short packet, 0 = none */
  WXR_U64  HighestPointer;      /* highest TRB pointer of a transfer or command event */
} WXR_SUMMARY;

/* Add the events of a segment to Sum. A TRB of type 0 is an unused slot (the ring starts zeroed; after a wrap old events are
 * counted once, so the totals are a lower bound). */
void WxrSummarise (const WXR_TRB *Segment, WXR_U32 Count, WXR_SUMMARY *Sum);

#endif
