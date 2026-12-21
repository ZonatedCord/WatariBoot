/** @file
  Host tests of WatariUsbBotCore: CBW encoding, the read-only opcode list, the BOT sequence against a fake stick, CRC-32 and
  SHA-256 known answers. SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariUsbBotCore.h"

static int  mChecks, mFails;
#define CHECK(C)  do { mChecks++; if (!(C)) { mFails++; printf ("FAIL %s:%d %s\n", __FILE__, __LINE__, #C); } } while (0)

#define BLOCKS  256u

enum { F_NONE, F_BAD_TAG, F_PHASE, F_FAILED, F_STALL_DATA, F_SHORT, F_STALL_CSW, F_SEND };

typedef struct {
  WUB_U8    Disk[BLOCKS * 512];
  WUB_U8    Cbw[31];
  int       Stage;                  /* 0 idle, 1 data, 2 csw */
  int       Fault;
  unsigned  Cbws, Resets, ClearHalts, NotReady, Delays;
  WUB_U8    Opcodes[64];
  WUB_U8    Lun;
  WUB_U32   Residue;
  WUB_U8    Status;
} STICK;

static WUB_U32
Le32 (const WUB_U8 *P)
{
  return P[0] | (P[1] << 8) | (P[2] << 16) | ((WUB_U32)P[3] << 24);
}

static int
Send (void *C, const WUB_U8 Cbw[31])
{
  STICK  *S = C;

  if (S->Fault == F_SEND) {
    return WUB_X_ERROR;
  }

  memcpy (S->Cbw, Cbw, 31);
  CHECK (Le32 (Cbw) == WUB_CBW_SIGNATURE);
  CHECK (Cbw[12] == (Le32 (Cbw + 8) ? 0x80 : 0x00));                  /* never data-out */
  S->Opcodes[S->Cbws++ % 64] = Cbw[15];
  S->Stage   = Le32 (Cbw + 8) ? 1 : 2;
  S->Status  = 0;
  S->Residue = 0;
  if ((Cbw[15] == WUB_OP_TEST_UNIT_READY) && S->NotReady) {
    S->NotReady--;
    S->Status = 1;
  }

  return WUB_X_OK;
}

static int
Receive (void *C, void *Data, WUB_U32 *Length)
{
  STICK     *S = C;
  WUB_U8    *D = Data;
  WUB_U32   Want = Le32 (S->Cbw + 8), Lba, N;
  WUB_U8    Op = S->Cbw[15];

  if (S->Stage == 1) {
    S->Stage = 2;
    if (S->Fault == F_STALL_DATA) {
      *Length   = 0;
      S->Status = 1;
      return WUB_X_STALL;
    }

    CHECK (*Length == Want);
    memset (D, 0, Want);
    if (Op == WUB_OP_READ10) {
      Lba = ((WUB_U32)S->Cbw[17] << 24) | (S->Cbw[18] << 16) | (S->Cbw[19] << 8) | S->Cbw[20];
      N   = (S->Cbw[22] << 8) | S->Cbw[23];
      CHECK (Want == N * 512 && Lba + N <= BLOCKS);
      memcpy (D, S->Disk + Lba * 512, Want);
    } else if (Op == WUB_OP_READ_CAPACITY10) {
      D[3] = BLOCKS - 1;
      D[6] = 2;
    } else if (Op == WUB_OP_INQUIRY) {
      memcpy (D + 8, "WATARI  TESTSTICK       ", 24);
    } else if (Op == WUB_OP_REQUEST_SENSE) {
      D[2] = 6; D[12] = 0x29;
    }

    if (S->Fault == F_SHORT) {
      *Length    = Want / 2;
      S->Residue = Want - Want / 2;
    }

    return WUB_X_OK;
  }

  CHECK (S->Stage == 2);
  if (S->Fault == F_STALL_CSW) {
    S->Fault = F_NONE;
    return WUB_X_STALL;
  }

  CHECK (*Length == 13);
  D[0] = 'U'; D[1] = 'S'; D[2] = 'B'; D[3] = 'S';
  memcpy (D + 4, S->Cbw + 4, 4);
  if (S->Fault == F_BAD_TAG) {
    D[4] ^= 0xff;
  }

  D[8]  = (WUB_U8)S->Residue; D[9] = (WUB_U8)(S->Residue >> 8); D[10] = (WUB_U8)(S->Residue >> 16); D[11] = 0;
  D[12] = (S->Fault == F_PHASE) ? 2 : (S->Fault == F_FAILED) ? 1 : S->Status;
  *Length  = 13;
  S->Stage = 0;
  return WUB_X_OK;
}

static void ClearHalt (void *C) { ((STICK *)C)->ClearHalts++; }
static void Recovery (void *C)  { ((STICK *)C)->Resets++; }
static void Delay (void *C, unsigned Us) { ((STICK *)C)->Delays += Us; }

static void
HexOf (const WUB_U8 *D, char *Out)
{
  unsigned  I;

  for (I = 0; I < 32; I++) {
    sprintf (Out + 2 * I, "%02x", D[I]);
  }
}

static void
Sha (const void *P, size_t N, size_t Step, char *Hex)
{
  WUB_SHA256  S;
  WUB_U8      D[32];
  size_t      Off;

  WubSha256Init (&S);
  for (Off = 0; Off < N; Off += Step) {
    WubSha256Update (&S, (const WUB_U8 *)P + Off, (N - Off) < Step ? N - Off : Step);
  }

  WubSha256Final (&S, D);
  HexOf (D, Hex);
}

int
main (void)
{
  static STICK  S;
  static WUB_U8 Buf[BLOCKS * 512];
  WUB_DEV       Dev = { { Send, Receive, ClearHalt, Recovery, Delay, &S }, 0, 0 };
  WUB_U8        Cbw[31], Inq[36], K, A, Q;
  WUB_U8        Cdb[16] = { 0 };
  WUB_U32       Last, Bs;
  unsigned      I, Op, Allowed;
  char          Hex[65];

  /* known answers */
  CHECK (WubCrc32 (0, "123456789", 9) == 0xcbf43926);
  CHECK (WubCrc32 (WubCrc32 (0, "1234", 4), "56789", 5) == 0xcbf43926);
  Sha ("abc", 3, 3, Hex);
  CHECK (!strcmp (Hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
  Sha ("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56, 7, Hex);
  CHECK (!strcmp (Hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
  Sha ("", 0, 1, Hex);
  CHECK (!strcmp (Hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));

  CHECK (!strcmp (WubCoherencyVerdict (512, 512, 512, 512), "PASS"));
  CHECK (!strcmp (WubCoherencyVerdict (512, 512, 448, 512), "FAIL"));
  CHECK (!strcmp (WubCoherencyVerdict (512, 512, 512, 0), "FAIL"));
  CHECK (!strcmp (WubCoherencyVerdict (512, 3, 2, 2), "NO-PATTERN"));      /* a stick without the pattern, random bytes */
  CHECK (!strcmp (WubCoherencyVerdict (512, 0, 0, 0), "NO-PATTERN"));

  /* the opcode list: of all 256 operation codes exactly the five read ones build a CBW; every SCSI write opcode is refused */
  Allowed = 0;
  for (Op = 0; Op < 256; Op++) {
    Cdb[0] = (WUB_U8)Op;
    if ((WubBuildCbw (Cbw, 1, 0, Cdb, 6, 0) == WUB_OK) || (WubBuildCbw (Cbw, 1, 0, Cdb, 10, 0) == WUB_OK) ||
        (WubBuildCbw (Cbw, 1, 0, Cdb, 12, 0) == WUB_OK) || (WubBuildCbw (Cbw, 1, 0, Cdb, 16, 0) == WUB_OK)) {
      Allowed++;
      CHECK (Op == 0x00 || Op == 0x03 || Op == 0x12 || Op == 0x25 || Op == 0x28);
    }
  }

  CHECK (Allowed == 5);
  {
    static const WUB_U8  WriteOps[] = { 0x04, 0x0a, 0x2a, 0x2e, 0x41, 0x42, 0x48, 0x8a, 0x8e, 0x93, 0xaa, 0xae, 0x35 };

    for (I = 0; I < sizeof WriteOps; I++) {
      Cdb[0] = WriteOps[I];
      CHECK (WubCommand (&Dev, Cdb, 10, Buf, 512) == WUB_E_OPCODE);
    }

    CHECK (S.Cbws == 0);                                  /* nothing was sent */
  }

  /* CBW encoding */
  {
    WUB_U8  R[10] = { 0x28, 0, 0x01, 0x02, 0x03, 0x04, 0, 0x00, 0x80, 0 };

    CHECK (WubBuildCbw (Cbw, 0x11223344, 0, R, 10, 0x10000) == WUB_OK);
    CHECK (!memcmp (Cbw, "USBC\x44\x33\x22\x11\x00\x00\x01\x00\x80\x00\x0a", 15));
    CHECK (!memcmp (Cbw + 15, R, 10));
    for (I = 25; I < 31; I++) {
      CHECK (Cbw[I] == 0);
    }
  }

  /* a whole session */
  for (I = 0; I < sizeof S.Disk; I++) {
    S.Disk[I] = (WUB_U8)(I * 7 + (I >> 9));
  }

  S.NotReady = 2;
  CHECK (WubInquiry (&Dev, Inq) == WUB_OK && !memcmp (Inq + 8, "WATARI  ", 8));
  CHECK (WubWaitReady (&Dev, 5) == WUB_OK && S.Delays == 200000);
  CHECK (WubReadCapacity (&Dev, &Last, &Bs) == WUB_OK && Last == BLOCKS - 1 && Bs == 512);
  CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_OK && !memcmp (Buf, S.Disk, 512));
  CHECK (WubRead10 (&Dev, 128, 128, 512, Buf) == WUB_OK && !memcmp (Buf, S.Disk + 128 * 512, 128 * 512));
  CHECK (WubRead10 (&Dev, 0, 0, 512, Buf) == WUB_E_ARG && WubRead10 (&Dev, 0, 0x10000, 512, Buf) == WUB_E_ARG);
  CHECK (WubRequestSense (&Dev, &K, &A, &Q) == WUB_OK && K == 6 && A == 0x29);
  CHECK (S.Resets == 0);
  for (I = 0; I < S.Cbws && I < 64; I++) {
    CHECK (S.Opcodes[I] == 0x00 || S.Opcodes[I] == 0x03 || S.Opcodes[I] == 0x12 || S.Opcodes[I] == 0x25 || S.Opcodes[I] == 0x28);
  }

  /* failures */
  S.Fault = F_BAD_TAG;   CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_E_CSW && S.Resets == 1);
  S.Fault = F_PHASE;     CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_E_CSW && S.Resets == 2);
  S.Fault = F_FAILED;    CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_E_FAILED && S.Resets == 2);
  S.Fault = F_STALL_DATA; CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_E_FAILED && S.ClearHalts == 1);
  S.Fault = F_SHORT;     CHECK (WubRead10 (&Dev, 0, 2, 512, Buf) == WUB_E_SHORT);
  S.Fault = F_STALL_CSW; CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_OK && S.ClearHalts == 2);
  S.Fault = F_SEND;      CHECK (WubRead10 (&Dev, 0, 1, 512, Buf) == WUB_E_SEND && S.Resets == 3);

  printf ("test_bot: %d checks, %d failed\n", mChecks, mFails);
  return mFails != 0;
}
