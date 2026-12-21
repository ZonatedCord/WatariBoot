/** @file
  Watari Boot, watari-usb gate G3: a READ-ONLY USB Mass Storage Bulk-Only-Transport reader (PRD FR-7: raw SCSI over UsbIo, never
  UsbMassStorageDxe, no Block I/O), plus CRC-32 and SHA-256 for the evidence lines.

  Read-only by construction:
    - the CBW builder accepts five SCSI operation codes only (TEST UNIT READY 0x00, REQUEST SENSE 0x03, INQUIRY 0x12,
      READ CAPACITY(10) 0x25, READ(10) 0x28); there is no write opcode anywhere in this driver;
    - the transport interface has no data-out entry: the only thing that can be sent to the device is a 31-byte CBW, and the only
      CBWs that exist have the data-in (or no-data) direction.

  Sources (public specifications, written from them, no code copied): USB Mass Storage Class Bulk-Only Transport 1.0 (CBW 31 bytes,
  CSW 13 bytes, reset recovery) [verified: USB-IF BOT 1.0 sections 5 and 6]; SCSI SPC/SBC command layouts [verified: T10 SBC READ(10),
  READ CAPACITY(10); SPC INQUIRY, REQUEST SENSE]; SHA-256 FIPS 180-4; CRC-32 (IEEE, reflected 0xEDB88320).
  Plain C: built into the DXE driver and into the host tests (-DWUB_HOST).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_USB_BOT_CORE_H_
#define WATARI_USB_BOT_CORE_H_

#ifdef WUB_HOST
#include <stdint.h>
#include <stddef.h>
typedef uint8_t   WUB_U8;
typedef uint32_t  WUB_U32;
typedef uint64_t  WUB_U64;
#else
#include <Base.h>
typedef UINT8   WUB_U8;
typedef UINT32  WUB_U32;
typedef UINT64  WUB_U64;
#endif

#define WUB_CBW_LEN          31u
#define WUB_CSW_LEN          13u
#define WUB_CBW_SIGNATURE    0x43425355u
#define WUB_CSW_SIGNATURE    0x53425355u

#define WUB_OP_TEST_UNIT_READY  0x00u
#define WUB_OP_REQUEST_SENSE    0x03u
#define WUB_OP_INQUIRY          0x12u
#define WUB_OP_READ_CAPACITY10  0x25u
#define WUB_OP_READ10           0x28u

/* Transfer results of the transport callbacks. */
#define WUB_X_OK       0
#define WUB_X_STALL    1
#define WUB_X_ERROR    2

typedef struct {
  /* Bulk-OUT of exactly one CBW. */
  int   (*SendCbw)(void *Ctx, const WUB_U8 Cbw[WUB_CBW_LEN]);
  /* Bulk-IN of up to *Length bytes; *Length = bytes received. */
  int   (*ReceiveIn)(void *Ctx, void *Data, WUB_U32 *Length);
  /* CLEAR_FEATURE(ENDPOINT_HALT) on the bulk-IN endpoint. */
  void  (*ClearInHalt)(void *Ctx);
  /* BOT reset recovery: Mass Storage Reset, then clear both halts. */
  void  (*ResetRecovery)(void *Ctx);
  void  (*Delay)(void *Ctx, unsigned Us);
  void  *Ctx;
} WUB_TRANSPORT;

typedef struct {
  WUB_TRANSPORT  T;
  WUB_U32        Tag;
  WUB_U8         Lun;
} WUB_DEV;

#define WUB_OK            0
#define WUB_E_OPCODE     (-1)     /* not one of the five read-only opcodes, or a bad CDB length: nothing was sent */
#define WUB_E_SEND       (-2)
#define WUB_E_DATA       (-3)
#define WUB_E_CSW        (-4)     /* no CSW, bad signature / tag, or phase error: reset recovery was run */
#define WUB_E_FAILED     (-5)     /* CSW status 1: the command failed (see sense) */
#define WUB_E_SHORT      (-6)     /* passed, but fewer bytes than asked */
#define WUB_E_ARG        (-7)

/* Build a CBW. Returns WUB_OK or WUB_E_OPCODE. The direction flag is data-in whenever DataLength != 0. */
int WubBuildCbw (WUB_U8 Cbw[WUB_CBW_LEN], WUB_U32 Tag, WUB_U8 Lun, const WUB_U8 *Cdb, unsigned CdbLength, WUB_U32 DataLength);

/* One command: CBW, data-in, CSW. */
int WubCommand (WUB_DEV *Dev, const WUB_U8 *Cdb, unsigned CdbLength, void *Data, WUB_U32 DataLength);

int WubInquiry (WUB_DEV *Dev, WUB_U8 Data[36]);
int WubRequestSense (WUB_DEV *Dev, WUB_U8 *Key, WUB_U8 *Asc, WUB_U8 *Ascq);
/* TEST UNIT READY, up to Tries times with REQUEST SENSE and a 100 ms pause after a failure. */
int WubWaitReady (WUB_DEV *Dev, unsigned Tries);
/* Last LBA and block size. Block size must be 512, 1024, 2048 or 4096. */
int WubReadCapacity (WUB_DEV *Dev, WUB_U32 *LastLba, WUB_U32 *BlockSize);
/* READ(10) of Blocks blocks at Lba into Data (Blocks <= 65535). */
int WubRead10 (WUB_DEV *Dev, WUB_U32 Lba, WUB_U32 Blocks, WUB_U32 BlockSize, void *Data);

/* Coherency probe verdict (TEST-STRATEGY 8). Reference55 = 0x55 bytes of a plain read of the block; Cached55 / Invalidated55 = those of
 * the probe read into a dirty buffer. A block that is not all 0x55 says nothing: NO-PATTERN, never FAIL. */
const char *WubCoherencyVerdict (WUB_U32 BlockSize, WUB_U32 Reference55, WUB_U32 Cached55, WUB_U32 Invalidated55);

WUB_U32 WubCrc32 (WUB_U32 Crc, const void *Data, WUB_U64 Length);   /* start with 0 */

typedef struct {
  WUB_U32  H[8];
  WUB_U64  Length;
  WUB_U8   Block[64];
  WUB_U32  Used;
} WUB_SHA256;

void WubSha256Init (WUB_SHA256 *S);
void WubSha256Update (WUB_SHA256 *S, const void *Data, WUB_U64 Length);
void WubSha256Final (WUB_SHA256 *S, WUB_U8 Digest[32]);

#endif
