/** @file
  Watari Boot, watari-usb gate G3: read-only BOT / SCSI reader, CRC-32 and SHA-256 (see WatariUsbBotCore.h).

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include "WatariUsbBotCore.h"

static void
PutLe32 (
  WUB_U8   *P,
  WUB_U32  V
  )
{
  P[0] = (WUB_U8)V;
  P[1] = (WUB_U8)(V >> 8);
  P[2] = (WUB_U8)(V >> 16);
  P[3] = (WUB_U8)(V >> 24);
}

static WUB_U32
GetLe32 (
  const WUB_U8  *P
  )
{
  return (WUB_U32)P[0] | ((WUB_U32)P[1] << 8) | ((WUB_U32)P[2] << 16) | ((WUB_U32)P[3] << 24);
}

static WUB_U32
GetBe32 (
  const WUB_U8  *P
  )
{
  return ((WUB_U32)P[0] << 24) | ((WUB_U32)P[1] << 16) | ((WUB_U32)P[2] << 8) | (WUB_U32)P[3];
}

static int
OpcodeAllowed (
  WUB_U8    Opcode,
  unsigned  CdbLength
  )
{
  switch (Opcode) {
    case WUB_OP_TEST_UNIT_READY:
    case WUB_OP_REQUEST_SENSE:
    case WUB_OP_INQUIRY:
      return CdbLength == 6;
    case WUB_OP_READ_CAPACITY10:
    case WUB_OP_READ10:
      return CdbLength == 10;
    default:
      return 0;
  }
}

int
WubBuildCbw (
  WUB_U8        Cbw[WUB_CBW_LEN],
  WUB_U32       Tag,
  WUB_U8        Lun,
  const WUB_U8  *Cdb,
  unsigned      CdbLength,
  WUB_U32       DataLength
  )
{
  unsigned  I;

  if ((Cdb == 0) || !OpcodeAllowed (Cdb[0], CdbLength)) {
    return WUB_E_OPCODE;
  }

  PutLe32 (Cbw, WUB_CBW_SIGNATURE);
  PutLe32 (Cbw + 4, Tag);
  PutLe32 (Cbw + 8, DataLength);
  Cbw[12] = (DataLength != 0) ? 0x80 : 0x00;       /* data-in, or no data: never data-out */
  Cbw[13] = Lun & 0x0f;
  Cbw[14] = (WUB_U8)CdbLength;
  for (I = 0; I < 16; I++) {
    Cbw[15 + I] = (I < CdbLength) ? Cdb[I] : 0;
  }

  return WUB_OK;
}

int
WubCommand (
  WUB_DEV       *Dev,
  const WUB_U8  *Cdb,
  unsigned      CdbLength,
  void          *Data,
  WUB_U32       DataLength
  )
{
  WUB_U8   Cbw[WUB_CBW_LEN];
  WUB_U8   Csw[WUB_CSW_LEN];
  WUB_U32  Got;
  WUB_U32  Len;
  WUB_U32  Residue;
  int      Rc;
  int      DataRc;

  if ((DataLength != 0) && (Data == 0)) {
    return WUB_E_ARG;
  }

  Rc = WubBuildCbw (Cbw, ++Dev->Tag, Dev->Lun, Cdb, CdbLength, DataLength);
  if (Rc != WUB_OK) {
    return Rc;
  }

  if (Dev->T.SendCbw (Dev->T.Ctx, Cbw) != WUB_X_OK) {
    Dev->T.ResetRecovery (Dev->T.Ctx);
    return WUB_E_SEND;
  }

  DataRc = WUB_X_OK;
  Got    = 0;
  if (DataLength != 0) {
    Got    = DataLength;
    DataRc = Dev->T.ReceiveIn (Dev->T.Ctx, Data, &Got);
    if (DataRc == WUB_X_STALL) {
      Dev->T.ClearInHalt (Dev->T.Ctx);              /* the CSW follows (BOT 6.7.2) */
    } else if (DataRc != WUB_X_OK) {
      Dev->T.ResetRecovery (Dev->T.Ctx);
      return WUB_E_DATA;
    }
  }

  Len = WUB_CSW_LEN;
  Rc  = Dev->T.ReceiveIn (Dev->T.Ctx, Csw, &Len);
  if (Rc == WUB_X_STALL) {
    Dev->T.ClearInHalt (Dev->T.Ctx);
    Len = WUB_CSW_LEN;
    Rc  = Dev->T.ReceiveIn (Dev->T.Ctx, Csw, &Len);
  }

  if ((Rc != WUB_X_OK) || (Len != WUB_CSW_LEN) || (GetLe32 (Csw) != WUB_CSW_SIGNATURE) || (GetLe32 (Csw + 4) != Dev->Tag) || (Csw[12] > 1)) {
    Dev->T.ResetRecovery (Dev->T.Ctx);
    return WUB_E_CSW;
  }

  if (Csw[12] != 0) {
    return WUB_E_FAILED;
  }

  Residue = GetLe32 (Csw + 8);
  if ((DataRc != WUB_X_OK) || (Got != DataLength) || (Residue != 0)) {
    return WUB_E_SHORT;
  }

  return WUB_OK;
}

int
WubInquiry (
  WUB_DEV  *Dev,
  WUB_U8   Data[36]
  )
{
  static const WUB_U8  Cdb[6] = { WUB_OP_INQUIRY, 0, 0, 0, 36, 0 };

  return WubCommand (Dev, Cdb, 6, Data, 36);
}

int
WubRequestSense (
  WUB_DEV  *Dev,
  WUB_U8   *Key,
  WUB_U8   *Asc,
  WUB_U8   *Ascq
  )
{
  static const WUB_U8  Cdb[6] = { WUB_OP_REQUEST_SENSE, 0, 0, 0, 18, 0 };
  WUB_U8               Data[18];
  int                  Rc;

  Rc = WubCommand (Dev, Cdb, 6, Data, sizeof Data);
  if (Rc == WUB_OK) {
    *Key  = Data[2] & 0x0f;
    *Asc  = Data[12];
    *Ascq = Data[13];
  }

  return Rc;
}

int
WubWaitReady (
  WUB_DEV   *Dev,
  unsigned  Tries
  )
{
  static const WUB_U8  Cdb[6] = { WUB_OP_TEST_UNIT_READY, 0, 0, 0, 0, 0 };
  WUB_U8               Key;
  WUB_U8               Asc;
  WUB_U8               Ascq;
  unsigned             I;
  int                  Rc;

  Rc = WUB_E_FAILED;
  for (I = 0; I < Tries; I++) {
    Rc = WubCommand (Dev, Cdb, 6, 0, 0);
    if (Rc == WUB_OK) {
      break;
    }

    (void)WubRequestSense (Dev, &Key, &Asc, &Ascq);      /* clears a pending unit attention */
    Dev->T.Delay (Dev->T.Ctx, 100000);
  }

  return Rc;
}

int
WubReadCapacity (
  WUB_DEV  *Dev,
  WUB_U32  *LastLba,
  WUB_U32  *BlockSize
  )
{
  static const WUB_U8  Cdb[10] = { WUB_OP_READ_CAPACITY10, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  WUB_U8               Data[8];
  WUB_U32              Size;
  int                  Rc;

  Rc = WubCommand (Dev, Cdb, 10, Data, sizeof Data);
  if (Rc != WUB_OK) {
    return Rc;
  }

  Size = GetBe32 (Data + 4);
  if ((Size != 512) && (Size != 1024) && (Size != 2048) && (Size != 4096)) {
    return WUB_E_DATA;
  }

  *LastLba   = GetBe32 (Data);
  *BlockSize = Size;
  return WUB_OK;
}

int
WubRead10 (
  WUB_DEV  *Dev,
  WUB_U32  Lba,
  WUB_U32  Blocks,
  WUB_U32  BlockSize,
  void     *Data
  )
{
  WUB_U8  Cdb[10];

  if ((Blocks == 0) || (Blocks > 0xffff) || (BlockSize == 0) || (BlockSize > 4096)) {
    return WUB_E_ARG;
  }

  Cdb[0] = WUB_OP_READ10;
  Cdb[1] = 0;
  Cdb[2] = (WUB_U8)(Lba >> 24);
  Cdb[3] = (WUB_U8)(Lba >> 16);
  Cdb[4] = (WUB_U8)(Lba >> 8);
  Cdb[5] = (WUB_U8)Lba;
  Cdb[6] = 0;
  Cdb[7] = (WUB_U8)(Blocks >> 8);
  Cdb[8] = (WUB_U8)Blocks;
  Cdb[9] = 0;
  return WubCommand (Dev, Cdb, 10, Data, Blocks * BlockSize);
}

const char *
WubCoherencyVerdict (
  WUB_U32  BlockSize,
  WUB_U32  Reference55,
  WUB_U32  Cached55,
  WUB_U32  Invalidated55
  )
{
  if (Reference55 != BlockSize) {
    return "NO-PATTERN";
  }

  return ((Cached55 == BlockSize) && (Invalidated55 == BlockSize)) ? "PASS" : "FAIL";
}

WUB_U32
WubCrc32 (
  WUB_U32     Crc,
  const void  *Data,
  WUB_U64     Length
  )
{
  static WUB_U32  Table[256];
  const WUB_U8    *P;
  WUB_U64         I;
  unsigned        N;
  unsigned        K;
  WUB_U32         C;

  if (Table[1] == 0) {
    for (N = 0; N < 256; N++) {
      C = N;
      for (K = 0; K < 8; K++) {
        C = (C >> 1) ^ (0xEDB88320u & (0u - (C & 1u)));
      }

      Table[N] = C;
    }
  }

  P = (const WUB_U8 *)Data;
  C = ~Crc;
  for (I = 0; I < Length; I++) {
    C = Table[(C ^ P[I]) & 0xff] ^ (C >> 8);
  }

  return ~C;
}

/* SHA-256, FIPS 180-4. */
static const WUB_U32  mK[64] = {
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
};

#define ROR(X, N)  (((X) >> (N)) | ((X) << (32 - (N))))

static void
Sha256Block (
  WUB_SHA256    *S,
  const WUB_U8  *P
  )
{
  WUB_U32   W[64];
  WUB_U32   V[8];
  WUB_U32   T1;
  WUB_U32   T2;
  unsigned  I;

  for (I = 0; I < 16; I++) {
    W[I] = GetBe32 (P + 4 * I);
  }

  for (I = 16; I < 64; I++) {
    W[I] = (ROR (W[I - 2], 17) ^ ROR (W[I - 2], 19) ^ (W[I - 2] >> 10)) + W[I - 7] +
           (ROR (W[I - 15], 7) ^ ROR (W[I - 15], 18) ^ (W[I - 15] >> 3)) + W[I - 16];
  }

  for (I = 0; I < 8; I++) {
    V[I] = S->H[I];
  }

  for (I = 0; I < 64; I++) {
    T1 = V[7] + (ROR (V[4], 6) ^ ROR (V[4], 11) ^ ROR (V[4], 25)) + ((V[4] & V[5]) ^ (~V[4] & V[6])) + mK[I] + W[I];
    T2 = (ROR (V[0], 2) ^ ROR (V[0], 13) ^ ROR (V[0], 22)) + ((V[0] & V[1]) ^ (V[0] & V[2]) ^ (V[1] & V[2]));
    V[7] = V[6];
    V[6] = V[5];
    V[5] = V[4];
    V[4] = V[3] + T1;
    V[3] = V[2];
    V[2] = V[1];
    V[1] = V[0];
    V[0] = T1 + T2;
  }

  for (I = 0; I < 8; I++) {
    S->H[I] += V[I];
  }
}

void
WubSha256Init (
  WUB_SHA256  *S
  )
{
  S->H[0] = 0x6a09e667;
  S->H[1] = 0xbb67ae85;
  S->H[2] = 0x3c6ef372;
  S->H[3] = 0xa54ff53a;
  S->H[4] = 0x510e527f;
  S->H[5] = 0x9b05688c;
  S->H[6] = 0x1f83d9ab;
  S->H[7] = 0x5be0cd19;
  S->Length = 0;
  S->Used   = 0;
}

void
WubSha256Update (
  WUB_SHA256  *S,
  const void  *Data,
  WUB_U64     Length
  )
{
  const WUB_U8  *P;

  P          = (const WUB_U8 *)Data;
  S->Length += Length;
  while (Length != 0) {
    if ((S->Used == 0) && (Length >= 64)) {
      Sha256Block (S, P);
      P      += 64;
      Length -= 64;
      continue;
    }

    S->Block[S->Used++] = *P++;
    Length--;
    if (S->Used == 64) {
      Sha256Block (S, S->Block);
      S->Used = 0;
    }
  }
}

void
WubSha256Final (
  WUB_SHA256  *S,
  WUB_U8      Digest[32]
  )
{
  WUB_U64   Bits;
  WUB_U8    Pad;
  unsigned  I;

  Bits = S->Length * 8;
  Pad  = 0x80;
  WubSha256Update (S, &Pad, 1);
  Pad = 0;
  while (S->Used != 56) {
    WubSha256Update (S, &Pad, 1);
  }

  for (I = 0; I < 8; I++) {
    Pad = (WUB_U8)(Bits >> (56 - 8 * I));
    WubSha256Update (S, &Pad, 1);
  }

  for (I = 0; I < 8; I++) {
    Digest[4 * I]     = (WUB_U8)(S->H[I] >> 24);
    Digest[4 * I + 1] = (WUB_U8)(S->H[I] >> 16);
    Digest[4 * I + 2] = (WUB_U8)(S->H[I] >> 8);
    Digest[4 * I + 3] = (WUB_U8)S->H[I];
  }
}
