/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: the AML builder of WatariSpiKbdSsdtDxe. First test (TDD): a node the OS must not use (mode probe) builds nothing.
 * The bytes are decoded by hand here (header, checksum, descriptors, strings); iasl decodes them in test_aml.py. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "WatariSpiKbdSsdtCore.h"

/* test values only: not measured, not defaults */
static const WSSK_CLOCKS CLK = { 120000000u, 8000000u };

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define SPI3_PA  0x23510c000ULL
#define AP_PA    0x23c100000ULL
#define NUB_PA   0x23d1f0000ULL

static WATARI_SPIKBD_NODE MkNode (unsigned Mode, unsigned NGsiv, int Layout)
{
  WATARI_SPIKBD_NODE  N;

  memset (&N, 0, sizeof N);
  N.Mode = Mode;
  N.NumWindows = 3;
  N.Window[0].Role = WATARI_SPIKBD_ROLE_SPI3;    N.Window[0].Base = SPI3_PA; N.Window[0].Size = 0x4000;
  N.Window[1].Role = WATARI_SPIKBD_ROLE_PIN_AP;  N.Window[1].Base = AP_PA;   N.Window[1].Size = 0x4000;
  N.Window[2].Role = WATARI_SPIKBD_ROLE_PIN_NUB; N.Window[2].Base = NUB_PA;  N.Window[2].Size = 0x4000;
  for (unsigned i = 0; i < 3; i++) N.Window[i].Rw = WskpRoleRw (Mode, N.Window[i].Role);
  N.EnablePin = 195; N.ReadyPin = 13;
  N.EnableRole = WATARI_SPIKBD_ROLE_PIN_AP; N.ReadyRole = WATARI_SPIKBD_ROLE_PIN_NUB;
  N.NumGsiv = NGsiv;
  N.Gsiv[0] = 649; N.Gsiv[1] = 650;
  N.PoweredMask = 0xf;
  N.HasLayout = Layout; N.Layout = 0x2a;
  strcpy (N.Regmap, "v1");
  return N;
}

static uint64_t Le (const uint8_t *p, unsigned n) { uint64_t v = 0; for (unsigned i = 0; i < n; i++) v |= (uint64_t)p[i] << (8 * i); return v; }

/* Find a byte string in the table; returns its offset or -1. */
static long Find (const uint8_t *t, size_t n, const void *pat, size_t m)
{
  for (size_t i = 0; i + m <= n; i++)
    if (!memcmp (t + i, pat, m))
      return (long)i;
  return -1;
}

static int Sum0 (const uint8_t *t, size_t n) { unsigned s = 0; for (size_t i = 0; i < n; i++) s += t[i]; return (s & 0xff) == 0; }

static void t_probe_builds_nothing (void)
{
  WATARI_SPIKBD_NODE  N = MkNode (WATARI_SPIKBD_MODE_PROBE, 0, 0);
  uint8_t             buf[WSSK_SSDT_MAX];
  size_t              len = 77;

  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  CHECK (len == 77);
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0);
  CHECK (WsskBuildSsdt (NULL, &CLK, buf, sizeof buf, &len) == WSKP_INVALID_PARAMETER);
  CHECK (WsskBuildSsdt (&N, &CLK, NULL, sizeof buf, &len) == WSKP_INVALID_PARAMETER);
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, NULL) == WSKP_INVALID_PARAMETER);
}

static void t_irq_and_bad_inputs_refused (void)
{
  uint8_t             buf[WSSK_SSDT_MAX];
  size_t              len = 77;
  WATARI_SPIKBD_NODE  N = MkNode (WATARI_SPIKBD_MODE_IRQ, 0, 0);
  WSSK_CLOCKS         C = CLK;

  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0);
  CHECK (WsskBuildSsdt (&N, NULL, buf, sizeof buf, &len) == WSKP_INVALID_PARAMETER);
  C.RefClkHz = 0;
  CHECK (WsskBuildSsdt (&N, &C, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  C = CLK; C.BusHz = 0;
  CHECK (WsskBuildSsdt (&N, &C, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  /* the driver takes memory resource 1 or 2 for a pin, and not the same one twice */
  N.EnableRole = WATARI_SPIKBD_ROLE_SPI3;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.ReadyRole = N.EnableRole;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.ReadyRole = 3;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED);
  CHECK (len == 77);
}

static void t_header_and_checksum (void)
{
  uint8_t  buf[WSSK_SSDT_MAX];
  size_t   len = 0;

  for (unsigned g = 0; g <= 2; g++)
      for (int l = 0; l <= 1; l++) {
        WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, g, l);

        memset (buf, 0xEE, sizeof buf);
        CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS);
        CHECK (len > 100 && len < WSSK_SSDT_MAX);
        CHECK (!memcmp (buf, "SSDT", 4) && Le (buf + 4, 4) == len && buf[8] == 2);
        CHECK (Sum0 (buf, len));
        CHECK (!memcmp (buf + 10, "WATARI", 6) && !memcmp (buf + 16, "WTRISKBD", 8) && Le (buf + 24, 4) == 1);
        CHECK (!memcmp (buf + 28, "WTRI", 4) && Le (buf + 32, 4) == 1);
        CHECK (Find (buf, len, "\x08_HID\x0d" "WBHI0001\x00", 15) > 0);
        CHECK (Find (buf, len, "\x08_UID\x00", 6) > 0);
        CHECK (Find (buf, len, "_STA\x00\xa4\x0a\x0f", 8) > 0);
      }
}

static void t_resources (void)
{
  WATARI_SPIKBD_NODE  N = MkNode (WATARI_SPIKBD_MODE_POLL, 2, 1);
  uint8_t             buf[WSSK_SSDT_MAX];
  size_t              len = 0;
  long                crs;
  const uint8_t       *r;
  const uint64_t      base[3] = { SPI3_PA, AP_PA, NUB_PA };

  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS);
  crs = Find (buf, len, "_CRS", 4);
  CHECK (crs > 0 && buf[crs - 1] == 0x08 && buf[crs + 4] == 0x11);
  /* "_CRS" 0x11 PkgLength(1 or 2 bytes) BufferSize(0x0A n) data: the PkgLength here is two bytes (content above 63) */
  CHECK ((buf[crs + 5] & 0xC0) == 0x40);
  r = buf + crs + 7;
  CHECK (r[0] == 0x0A && r[1] == 3 * 46 + 2 * 9 + 2);
  r += 2;
  for (unsigned i = 0; i < 3; i++, r += 46) {
    CHECK (r[0] == 0x8A && Le (r + 1, 2) == 43 && r[3] == 0 && r[4] == 0x0D && r[5] == 0x01);
    CHECK (Le (r + 6, 8) == 0 && Le (r + 14, 8) == base[i] && Le (r + 22, 8) == base[i] + 0x3fff && Le (r + 30, 8) == 0 && Le (r + 38, 8) == 0x4000);
  }
  CHECK (r[0] == 0x89 && Le (r + 1, 2) == 6 && r[3] == 0x01 && r[4] == 1 && Le (r + 5, 4) == 649);
  r += 9;
  CHECK (r[0] == 0x89 && Le (r + 1, 2) == 6 && r[3] == 0x01 && r[4] == 1 && Le (r + 5, 4) == 650);
  r += 9;
  CHECK (r[0] == 0x79 && r[1] == 0x00);
  /* the buffer's PkgLength (two bytes) counts itself, the BufferSize integer (2 bytes) and the data */
  CHECK (((buf[crs + 5] & 0xF) | (buf[crs + 6] << 4)) == 2 + 2 + (3 * 46 + 2 * 9 + 2));
  CHECK (r + 2 <= buf + len);
}

static void t_interrupt_counts (void)
{
  uint8_t  buf[WSSK_SSDT_MAX], buf2[WSSK_SSDT_MAX];
  size_t   len0 = 0, len1 = 0, len2 = 0;

  WATARI_SPIKBD_NODE N0 = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0), N1 = MkNode (WATARI_SPIKBD_MODE_POLL, 1, 0), N2 = MkNode (WATARI_SPIKBD_MODE_POLL, 2, 0);

  CHECK (WsskBuildSsdt (&N0, &CLK, buf, sizeof buf, &len0) == WSKP_SUCCESS);
  CHECK (WsskBuildSsdt (&N1, &CLK, buf, sizeof buf, &len1) == WSKP_SUCCESS);
  CHECK (WsskBuildSsdt (&N2, &CLK, buf2, sizeof buf2, &len2) == WSKP_SUCCESS);
  CHECK (len1 == len0 + 9 && len2 == len0 + 18);
  /* poll with the same node but a stale gsiv in the struct: the builder trusts NumGsiv, which the parser keeps at 0 outside irq */
  {
    WATARI_SPIKBD_NODE P = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0);
    P.Gsiv[0] = 649;
    CHECK (WsskBuildSsdt (&P, &CLK, buf, sizeof buf, &len0) == WSKP_SUCCESS && Find (buf, len0, "\x89\x06\x00", 3) < 0);
  }
  { WATARI_SPIKBD_NODE B = MkNode (WATARI_SPIKBD_MODE_POLL, 3, 0); CHECK (WsskBuildSsdt (&B, &CLK, buf, sizeof buf, &len0) == WSKP_UNSUPPORTED); }
}

static void t_dsd (void)
{
  uint8_t  buf[WSSK_SSDT_MAX];
  size_t   len = 0;
  static const uint8_t uuid[16] = { 0x14, 0xd8, 0xff, 0xda, 0xba, 0x6e, 0x8c, 0x4d, 0x8a, 0x91, 0xbc, 0x9b, 0xbf, 0x4a, 0xa3, 0x01 };

  WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 1);
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS);
  CHECK (Find (buf, len, "_DSD", 4) > 0 && Find (buf, len, uuid, 16) > 0);
  CHECK (Find (buf, len, "\x0d" "wsh,regmap\x00\x0d" "v1\x00", 16) > 0);
  CHECK (Find (buf, len, "\x0d" "wsh,enable-pin\x00\x0a\xc3", 18) > 0);       /* 195 */
  CHECK (Find (buf, len, "\x0d" "wsh,ready-pin\x00\x0a\x0d", 17) > 0);        /* 13 */
  CHECK (Find (buf, len, "\x0d" "wsh,layout\x00\x0a\x2a", 14) > 0);
  CHECK (Find (buf, len, "\x0d" "wsh,mode\x00\x0d" "poll\x00", 16) > 0);
  CHECK (Find (buf, len, "wsh,ref-clk-hz\x00\x0c\x00\x0e\x27\x07", 20) > 0);   /* 120000000 */
  CHECK (Find (buf, len, "wsh,bus-hz\x00\x0c\x00\x12\x7a\x00", 16) > 0);       /* 8000000 */
  CHECK (Find (buf, len, "wsh,enable-res\x00\x01", 16) > 0);
  CHECK (Find (buf, len, "wsh,ready-res\x00\x0a\x02", 16) > 0);
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0);
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS && Find (buf, len, "wsh,layout", 10) < 0);
  /* integer encodings: 0, 1, byte, word, dword */
  N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 1);
  N.ReadyPin = 0;  N.Layout = 0x1234;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS);
  CHECK (Find (buf, len, "wsh,ready-pin\x00\x00", 15) > 0 && Find (buf, len, "wsh,layout\x00\x0b\x34\x12", 14) > 0);
  N.ReadyPin = 1; N.Layout = 0x12345678;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS);
  CHECK (Find (buf, len, "wsh,ready-pin\x00\x01", 15) > 0 && Find (buf, len, "wsh,layout\x00\x0c\x78\x56\x34\x12", 16) > 0);
  N.Layout = 0;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_SUCCESS && Find (buf, len, "wsh,layout\x00\x00", 12) > 0);
}

static void t_refusals (void)
{
  uint8_t  buf[WSSK_SSDT_MAX];
  size_t   len = 5;

  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.Regmap[0] = 0;              CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); strcpy (N.Regmap, "v\"1");    CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); strcpy (N.Regmap, "v\\1");    CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); strcpy (N.Regmap, "v\x01");   CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); memset (N.Regmap, 'a', WSKP_REGMAP_MAX); CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.EnablePin = 512;            CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.ReadyPin = 9999;            CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.NumWindows = 2;             CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.Window[1].Rw = 0;          CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.Window[0].Size = 0;        CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  { WATARI_SPIKBD_NODE N = MkNode (WATARI_SPIKBD_MODE_POLL, 0, 0); N.Window[2].Base = 0xffffffffffffc000ULL; N.Window[2].Size = 0x8000; CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) == WSKP_UNSUPPORTED); }
  CHECK (len == 5);
}

static void t_buffer_too_small (void)
{
  WATARI_SPIKBD_NODE  N = MkNode (WATARI_SPIKBD_MODE_POLL, 2, 1);
  uint8_t             buf[WSSK_SSDT_MAX];
  size_t              len = 0, full = 0;

  CHECK (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &full) == WSKP_SUCCESS);
  len = 9;
  CHECK (WsskBuildSsdt (&N, &CLK, buf, full - 1, &len) == WSKP_BUFFER_TOO_SMALL && len == 9);
  CHECK (WsskBuildSsdt (&N, &CLK, buf, 0, &len) == WSKP_BUFFER_TOO_SMALL);
  /* the builder reserves 3 bytes per open package while it writes: a Cap a few bytes above the final size is enough */
  CHECK (WsskBuildSsdt (&N, &CLK, buf, full + 16, &len) == WSKP_SUCCESS && len == full);
  /* the largest table is well below the bound */
  CHECK (full < WSSK_SSDT_MAX / 2);
}

/* Same node, built from the layer's mode "poll" or "irq" through the library's parser: the full path from properties to bytes. */
/* The PkgLength encoding at its boundaries (ACPI 20.2.4): the value counts its own length bytes, so the 1-byte form ends at content 0x3E
 * (value 0x3F) and the 2-byte form at content 0xFFD (value 0xFFF). */
static void t_pkglength_boundaries (void)
{
  static const struct { size_t content; unsigned n; uint8_t b[3]; } c[] = {
    { 0x00, 1, { 0x01 } }, { 0x3D, 1, { 0x3E } }, { 0x3E, 1, { 0x3F } },
    { 0x3F, 2, { 0x41, 0x04 } }, { 0x40, 2, { 0x42, 0x04 } },
    { 0xFFC, 2, { 0x4E, 0xFF } }, { 0xFFD, 2, { 0x4F, 0xFF } },
    { 0xFFE, 3, { 0x81, 0x00, 0x01 } }, { 0xFFFF, 3, { 0x82, 0x00, 0x10 } },
  };
  uint8_t out[3];

  for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
    memset (out, 0xEE, sizeof out);
    CHECK (WsskPkgLength (c[i].content, out) == c[i].n);
    CHECK (!memcmp (out, c[i].b, c[i].n));
  }
  CHECK (WsskPkgLength (0xFFFFF, out) == 0);
}

static void t_deterministic (void)
{
  WATARI_SPIKBD_NODE  N = MkNode (WATARI_SPIKBD_MODE_POLL, 1, 1);
  uint8_t             a[WSSK_SSDT_MAX], b[WSSK_SSDT_MAX];
  size_t              la = 0, lb = 0;

  memset (a, 1, sizeof a); memset (b, 2, sizeof b);
  CHECK (WsskBuildSsdt (&N, &CLK, a, sizeof a, &la) == WSKP_SUCCESS && WsskBuildSsdt (&N, &CLK, b, sizeof b, &lb) == WSKP_SUCCESS);
  CHECK (la == lb && !memcmp (a, b, la));
}

static void Dump (const char *dir)
{
  static const struct { const char *name; unsigned mode, gsiv; int layout; } c[] = {
    { "poll", WATARI_SPIKBD_MODE_POLL, 0, 0 }, { "poll-layout", WATARI_SPIKBD_MODE_POLL, 0, 1 },
    { "gsiv1-layout", WATARI_SPIKBD_MODE_POLL, 1, 1 }, { "gsiv2", WATARI_SPIKBD_MODE_POLL, 2, 0 },
  };

  for (unsigned i = 0; i < sizeof c / sizeof c[0]; i++) {
    WATARI_SPIKBD_NODE N = MkNode (c[i].mode, c[i].gsiv, c[i].layout);
    uint8_t buf[WSSK_SSDT_MAX];
    size_t len = 0;
    char path[256];
    FILE *f;

    if (WsskBuildSsdt (&N, &CLK, buf, sizeof buf, &len) != WSKP_SUCCESS) { printf ("dump: build failed for %s\n", c[i].name); exit (1); }
    snprintf (path, sizeof path, "%s/%s.aml", dir, c[i].name);
    f = fopen (path, "wb");
    if (!f || fwrite (buf, 1, len, f) != len) { printf ("dump: cannot write %s\n", path); exit (1); }
    fclose (f);
  }
}

#define RUN(t) do { int before = t_fail; t (); printf ("%s  %s\n", t_fail == before ? "ok  " : "FAIL", #t); } while (0)

int main (int argc, char **argv)
{
  if (argc == 3 && !strcmp (argv[1], "--dump")) { Dump (argv[2]); return 0; }
  RUN (t_probe_builds_nothing);
  RUN (t_irq_and_bad_inputs_refused);
  RUN (t_header_and_checksum);
  RUN (t_resources);
  RUN (t_interrupt_counts);
  RUN (t_dsd);
  RUN (t_refusals);
  RUN (t_buffer_too_small);
  RUN (t_deterministic);
  RUN (t_pkglength_boundaries);
  printf ("%d checks, %d failed\n", t_checks, t_fail);
  return t_fail ? 1 : 0;
}
