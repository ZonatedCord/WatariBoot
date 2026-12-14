/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: WatariUsbPlatformLib (node parser, panel strings, fake MMIO ops). */
#include <stdio.h>
#include <string.h>
#include "fake_mmio.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* ---- a node as the layer emits it ---- */
static unsigned char REG3[48], REG2[32];
static const unsigned char CTL0[4] = {0, 0, 0, 0}, CTL1[4] = {0, 0, 0, 1}, CTL2[4] = {0, 0, 0, 2};
static const unsigned char GSIV[4] = {0, 0, 3, 0x29};        /* 809 */
static const unsigned char POW7[4] = {0, 0, 0, 7}, POW3[4] = {0, 0, 0, 3};
static const char NAMES3[] = "dwc3\0dart0\0dart1";            /* + the implicit final NUL = 17 bytes */

static void Put64 (unsigned char *P, uint64_t V) { for (int i = 0; i < 8; i++) P[i] = (unsigned char)(V >> (56 - 8 * i)); }
static void Win (unsigned char *R, unsigned I, uint64_t Base, uint64_t Len) { Put64 (R + 16 * I, Base); Put64 (R + 16 * I + 8, Len); }

static WUPL_NODE_PROPS Good (const char *Mode)
{
  WUPL_NODE_PROPS P;

  memset (&P, 0, sizeof P);
  Win (REG3, 0, 0x382280000ULL, 0x10000);
  Win (REG3, 1, 0x3382f00000ULL, 0x4000);
  Win (REG3, 2, 0x3382f80000ULL, 0x4000);
  P.CompatFound = 1;
  P.Mode = Mode; P.ModeSize = (uint32_t)strlen (Mode) + 1;
  P.Ctl = CTL0; P.CtlSize = 4;
  P.Gsiv = GSIV; P.GsivSize = 4;
  P.Powered = POW7; P.PoweredSize = 4;
  P.Reg = REG3; P.RegSize = 48;
  P.RegNames = NAMES3; P.RegNamesSize = 17;
  P.AddressCells = 2; P.SizeCells = 2;
  return P;
}

static WATARI_USB_NODE Sentinel (void)
{
  WATARI_USB_NODE N;

  memset (&N, 0xA5, sizeof N);
  return N;
}

static int Untouched (const WATARI_USB_NODE *N)
{
  WATARI_USB_NODE S = Sentinel ();

  return memcmp (N, &S, sizeof S) == 0;
}

static void test_parse_good (void)
{
  WUPL_NODE_PROPS  P = Good ("host");
  WATARI_USB_NODE  N = Sentinel ();

  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS);
  CHECK (N.Mode == WATARI_USB_MODE_HOST && N.Ctl == 0);
  CHECK (N.Dwc3Base == 0x382280000ULL && N.Dwc3Len == 0x10000);
  CHECK (N.DartBase[0] == 0x3382f00000ULL && N.DartBase[1] == 0x3382f80000ULL);
  CHECK (N.Gsiv == 809 && N.PoweredMask == 7);
  CHECK (N.DmaCoherent == 0 && N.RouteIsLayer == 0);

  P = Good ("probe");
  P.Ctl = CTL1;
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS);
  CHECK (N.Mode == WATARI_USB_MODE_PROBE && N.Ctl == 1);

  /* ctl 1 with two windows only (the layer's powered = 3 case): dart1 absent -> base 0 */
  memset (REG2, 0, sizeof REG2);
  Win (REG2, 0, 0x502280000ULL, 0x10000);
  Win (REG2, 1, 0x5502f00000ULL, 0x4000);
  P = Good ("probe");
  P.Ctl = CTL1; P.Reg = REG2; P.RegSize = 32; P.RegNames = "dwc3\0dart0"; P.RegNamesSize = 11;
  P.Powered = POW3;
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS);
  CHECK (N.Dwc3Base == 0x502280000ULL && N.DartBase[0] == 0x5502f00000ULL && N.DartBase[1] == 0 && N.PoweredMask == 3);

  /* optional props absent: gsiv 0, powered 0 (fail closed) */
  P = Good ("host");
  P.Gsiv = 0; P.Powered = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS && N.Gsiv == 0 && N.PoweredMask == 0);

  /* window order does not matter, an unknown extra name is ignored */
  P = Good ("host");
  P.RegNames = "dart1\0dwc3\0other"; P.RegNamesSize = 17;
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS);
  CHECK (N.Dwc3Base == 0x3382f00000ULL && N.DartBase[1] == 0x382280000ULL);
}

static void test_parse_modes (void)
{
  WUPL_U32  M = 99;

  CHECK (WuplParseMode ("off", 4, &M) == WUPL_SUCCESS && M == 0);
  CHECK (WuplParseMode ("probe", 6, &M) == WUPL_SUCCESS && M == 1);
  CHECK (WuplParseMode ("host", 5, &M) == WUPL_SUCCESS && M == 2);
  CHECK (WuplParseMode ("dma", 4, &M) == WUPL_SUCCESS && M == 3);          /* parsed as 3; nothing here enables it */
  M = 99;
  CHECK (WuplParseMode ("hots", 5, &M) == WUPL_UNSUPPORTED && M == 99);
  CHECK (WuplParseMode ("Host", 5, &M) == WUPL_UNSUPPORTED);
  CHECK (WuplParseMode ("", 1, &M) == WUPL_UNSUPPORTED);
  CHECK (WuplParseMode ("host", 4, &M) == WUPL_UNSUPPORTED);               /* NUL beyond the property */
  CHECK (WuplParseMode ("host", 0, &M) == WUPL_UNSUPPORTED);
  CHECK (WuplParseMode (0, 5, &M) == WUPL_INVALID_PARAMETER);
  CHECK (WuplParseMode ("host", 5, 0) == WUPL_INVALID_PARAMETER);

  WUPL_NODE_PROPS  P = Good ("dma");
  WATARI_USB_NODE  N = Sentinel ();
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS && N.Mode == WATARI_USB_MODE_DMA);
  N = Sentinel ();
  P = Good ("turbo");
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.Mode = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
}

static void test_parse_errors (void)
{
  WUPL_NODE_PROPS  P;
  WATARI_USB_NODE  N = Sentinel ();

  CHECK (WuplParseNode (0, &N) == WUPL_INVALID_PARAMETER);
  P = Good ("host");
  CHECK (WuplParseNode (&P, 0) == WUPL_INVALID_PARAMETER);

  P = Good ("host"); P.CompatFound = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_NOT_FOUND && Untouched (&N));

  /* ctl */
  P = Good ("host"); P.Ctl = CTL2;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.CtlSize = 3;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.Ctl = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.PoweredSize = 8;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.GsivSize = 2;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);

  /* cells */
  P = Good ("host"); P.AddressCells = 1;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.SizeCells = 1;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.AddressCells = 3;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);

  /* reg size */
  P = Good ("host"); P.RegSize = 40;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.RegSize = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.Reg = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_NOT_FOUND);
  P = Good ("host"); P.RegNames = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_NOT_FOUND);
  P = Good ("host"); P.RegSize = 16 * (WUPL_MAX_WINDOWS + 1);
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);

  /* names count mismatch (fewer names than windows, more names than windows) */
  P = Good ("host"); P.RegNames = "dwc3\0dart0"; P.RegNamesSize = 11;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.RegNames = "dwc3\0dart0\0dart1\0extra"; P.RegNamesSize = 23;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);

  /* duplicate name */
  P = Good ("host"); P.RegNames = "dwc3\0dart0\0dart0"; P.RegNamesSize = 17;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));

  /* unterminated names: the last NUL is cut off by the size */
  P = Good ("host"); P.RegNamesSize = 16;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED && Untouched (&N));
  P = Good ("host"); P.RegNamesSize = 1;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); P.RegNamesSize = 0;
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);

  /* no dwc3 window */
  P = Good ("host"); P.RegNames = "dart0\0dart1\0dartx"; P.RegNamesSize = 18;
  CHECK (WuplParseNode (&P, &N) == WUPL_NOT_FOUND && Untouched (&N));

  /* bad windows: length 0, wrap, dwc3 length > 32 bits */
  P = Good ("host"); Win (REG3, 0, 0x382280000ULL, 0);
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); Win (REG3, 0, 0xFFFFFFFFFFFFF000ULL, 0x10000);
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host"); Win (REG3, 0, 0x382280000ULL, 0x100000000ULL);
  CHECK (WuplParseNode (&P, &N) == WUPL_UNSUPPORTED);
  P = Good ("host");
  CHECK (WuplParseNode (&P, &N) == WUPL_SUCCESS);                      /* Good() restores the table */
}

static void test_status_words (void)
{
  CHECK (!strcmp (WuplStatusWord (WUPL_SUCCESS), "ok"));
  CHECK (!strcmp (WuplStatusWord (WUPL_NOT_FOUND), "no-node"));
  CHECK (!strcmp (WuplStatusWord (WUPL_UNSUPPORTED), "unsupported"));
  CHECK (!strcmp (WuplStatusWord (WUPL_ACCESS_DENIED), "locked"));
  CHECK (!strcmp (WuplStatusWord (WUPL_NOT_READY), "not-ready"));
  CHECK (!strcmp (WuplStatusWord (WUPL_TIMEOUT), "timeout"));
  CHECK (!strcmp (WuplStatusWord (WUPL_DEVICE_ERROR), "devfault"));
  CHECK (!strcmp (WuplStatusWord (WUPL_INVALID_PARAMETER), "badparam"));
  /* outside the closed set: the fixed fallback, no crash */
  CHECK (!strcmp (WuplStatusWord (WUPL_ERR (9)), "badparam"));
  CHECK (!strcmp (WuplStatusWord (5), "badparam"));
  CHECK (!strcmp (WuplStatusWord ((WUPL_STATUS)-1), "badparam"));
  CHECK (WuplStatusIsKnown (WUPL_SUCCESS) && WuplStatusIsKnown (WUPL_TIMEOUT) && WuplStatusIsKnown (WUPL_INVALID_PARAMETER));
  CHECK (!WuplStatusIsKnown (WUPL_ERR (9)) && !WuplStatusIsKnown (5));
  /* the numeric values agree with the UEFI ones (error bit + code) */
  CHECK (WUPL_NOT_FOUND == (((WUPL_STATUS)1 << 63) | 14) && WUPL_TIMEOUT == (((WUPL_STATUS)1 << 63) | 18));
}

static void test_format (void)
{
  char      B[200];
  WUPL_U32  N;

  N = WuplFormatLine (B, sizeof B, "dwc3", "reset", WUPL_SUCCESS, 0, 0);
  CHECK (N == strlen (B) && !strcmp (B, "USB: dwc3 reset ok"));
  N = WuplFormatLine (B, sizeof B, "dwc3", "hci", WUPL_SUCCESS, "ignored", "ports=2");
  CHECK (!strcmp (B, "USB: dwc3 hci ok ports=2"));
  WuplFormatLine (B, sizeof B, "dwc3", "ready", WUPL_TIMEOUT, "USBSTS.HCH", 0);
  CHECK (!strcmp (B, "USB: dwc3 ready FAIL timeout USBSTS.HCH"));
  WuplFormatLine (B, sizeof B, "dwc3", "id", WUPL_DEVICE_ERROR, "gsnpsid=0x12345678", "ctl=0");
  CHECK (!strcmp (B, "USB: dwc3 id FAIL devfault gsnpsid=0x12345678 ctl=0"));
  WuplFormatLine (B, sizeof B, "node", "get", WUPL_NOT_FOUND, "", "");
  CHECK (!strcmp (B, "USB: node get FAIL no-node"));
  WuplFormatLine (B, sizeof B, "dart", "cfg", WUPL_ACCESS_DENIED, "mode-too-low", 0);
  CHECK (!strcmp (B, "USB: dart cfg FAIL locked mode-too-low"));
  WuplFormatLine (B, sizeof B, "a", "b", WUPL_NOT_READY, 0, 0);
  CHECK (!strcmp (B, "USB: a b FAIL not-ready"));
  WuplFormatLine (B, sizeof B, "a", "b", WUPL_UNSUPPORTED, 0, 0);
  CHECK (!strcmp (B, "USB: a b FAIL unsupported"));
  WuplFormatLine (B, sizeof B, "a", "b", WUPL_INVALID_PARAMETER, 0, 0);
  CHECK (!strcmp (B, "USB: a b FAIL badparam"));
  WuplFormatLine (B, sizeof B, "a", "b", WUPL_ERR (77), 0, 0);       /* outside the set -> badparam */
  CHECK (!strcmp (B, "USB: a b FAIL badparam"));
  WuplFormatLine (B, sizeof B, 0, "", WUPL_SUCCESS, 0, 0);
  CHECK (!strcmp (B, "USB: ? ? ok"));

  /* truncation at 80 characters, NUL after */
  {
    char  Long[200];

    memset (Long, 'x', 150);
    Long[150] = 0;
    N = WuplFormatLine (B, sizeof B, "m", "s", WUPL_DEVICE_ERROR, Long, 0);
    CHECK (N == 80 && strlen (B) == 80 && B[80] == 0);
    CHECK (!strncmp (B, "USB: m s FAIL devfault xxx", 26));
    /* a line of exactly 80 is not cut; one of 81 is */
    memset (Long, 'y', 80 - strlen ("USB: m s ok "));
    Long[80 - strlen ("USB: m s ok ")] = 0;
    N = WuplFormatLine (B, sizeof B, "m", "s", WUPL_SUCCESS, 0, Long);
    CHECK (N == 80 && strlen (B) == 80);
    Long[strlen (Long)] = 'y'; Long[strlen (Long) + 1] = 0;
    N = WuplFormatLine (B, sizeof B, "m", "s", WUPL_SUCCESS, 0, Long);
    CHECK (N == 80 && strlen (B) == 80 && B[79] == 'y' && B[80] == 0);
  }

  /* small buffers: Size - 1 characters at most, always NUL-terminated */
  {
    char  S[8];

    memset (S, 'Z', sizeof S);
    N = WuplFormatLine (S, 8, "dwc3", "reset", WUPL_SUCCESS, 0, 0);
    CHECK (N == 7 && !strcmp (S, "USB: dw"));
    memset (S, 'Z', sizeof S);
    N = WuplFormatLine (S, 1, "dwc3", "reset", WUPL_SUCCESS, 0, 0);
    CHECK (N == 0 && S[0] == 0 && S[1] == 'Z');
    memset (S, 'Z', sizeof S);
    N = WuplFormatLine (S, 0, "dwc3", "reset", WUPL_SUCCESS, 0, 0);
    CHECK (N == 0 && S[0] == 'Z');
    N = WuplFormatLine (0, 8, "dwc3", "reset", WUPL_SUCCESS, 0, 0);
    CHECK (N == 0);
  }

  /* an 80-byte buffer (the drivers' LINE_SIZE) holds 79 characters */
  {
    char  L[80];
    char  Long[100];

    memset (Long, 'k', 99);
    Long[99] = 0;
    N = WuplFormatLine (L, 80, "m", "s", WUPL_SUCCESS, 0, Long);
    CHECK (N == 79 && L[79] == 0);
  }
}

static void test_fake_ops (void)
{
  const WATARI_MMIO_OPS  *Ops = &FakeOps;

  FakeReset ();
  FakeSet (0x1000, 0xdeadbeef);
  CHECK (Ops->Read32 (0x1000) == 0xdeadbeef);
  CHECK (Ops->Read32 (0x2000) == 0 && FakeUnmappedReads () == 1 && FakeReadCount () == 2);
  Ops->Write32 (0x1000, 1);
  Ops->Write32 (0x2000, 2);
  Ops->Write32 (0x1000, 3);
  CHECK (FakeWriteCount () == 3 && !FakeLogOverflow ());
  CHECK (FakeLogAt (0)->Addr == 0x1000 && FakeLogAt (0)->Val == 1);
  CHECK (FakeLogAt (1)->Addr == 0x2000 && FakeLogAt (1)->Val == 2);
  CHECK (FakeLogAt (2)->Addr == 0x1000 && FakeLogAt (2)->Val == 3);
  CHECK (FakeLogAt (3) == 0);
  CHECK (Ops->Read32 (0x1000) == 3 && Ops->Read32 (0x2000) == 2);       /* writes are stored */
  Ops->DelayUs (100);
  Ops->DelayUs (50);
  CHECK (FakeDelayTotalUs () == 150);

  /* log overflow: the extra writes are counted, applied, and flagged; the log keeps the first FAKE_LOG_SIZE in order */
  FakeReset ();
  for (unsigned I = 0; I < FAKE_LOG_SIZE + 3; I++) {
    Ops->Write32 (0x100 + 4 * I, I);
  }

  CHECK (FakeWriteCount () == FAKE_LOG_SIZE + 3 && FakeLogOverflow ());
  CHECK (FakeLogAt (FAKE_LOG_SIZE - 1) != 0 && FakeLogAt (FAKE_LOG_SIZE - 1)->Val == FAKE_LOG_SIZE - 1);
  CHECK (FakeLogAt (FAKE_LOG_SIZE) == 0);
  CHECK (Ops->Read32 (0x100) == 0 && Ops->Read32 (0x104) == 1);

  /* cell table full: the write is logged, flagged, not stored */
  FakeReset ();
  for (unsigned I = 0; I < FAKE_CELLS; I++) {
    FakeSet (0x4000 + 4 * I, I + 1);
  }

  CHECK (!FakeCellsFull ());
  Ops->Write32 (0x9000, 5);
  CHECK (FakeCellsFull () && Ops->Read32 (0x9000) == 0 && FakeWriteCount () == 1);
  Ops->Write32 (0x4000, 77);                                              /* an existing cell still updates */
  CHECK (Ops->Read32 (0x4000) == 77);

  /* a reset clears everything */
  FakeReset ();
  CHECK (FakeWriteCount () == 0 && FakeReadCount () == 0 && !FakeCellsFull () && Ops->Read32 (0x4000) == 0);
}

int main (void)
{
  test_parse_good ();
  test_parse_modes ();
  test_parse_errors ();
  test_status_words ();
  test_format ();
  test_fake_ops ();
  printf ("%d checks, %d failed\n", t_checks, t_fail);
  return t_fail ? 1 : 0;
}
