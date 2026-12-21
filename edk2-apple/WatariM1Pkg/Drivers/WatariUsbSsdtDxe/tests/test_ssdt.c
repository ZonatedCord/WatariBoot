/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests of WatariUsbSsdtCore (U-40). Usage: test_ssdt <outdir>; writes <outdir>/D1x_c.aml for the four (CID, CCA) pairs. */
#include <stdio.h>
#include <string.h>
#include "WatariUsbSsdtCore.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

int main (int argc, char **argv)
{
  unsigned char  b[256];
  unsigned long  len = 7;
  unsigned       cids[2] = { WUS_CID_PNP0D10, WUS_CID_PNP0D15 };
  int            i, c;
  unsigned       s, k;

  /* decision table: approved / denied (no protocol) / absent guard (same: no protocol) / revoked */
  CHECK (WusDecide (1, 1) == WusInstall);
  CHECK (WusDecide (0, 0) == WusSkipNoApproval);
  CHECK (WusDecide (0, 1) == WusSkipNoApproval);      /* a stale "yes" without a protocol is still no table */
  CHECK (WusDecide (1, 0) == WusSkipRevoked);

  /* build inputs are validated */
  CHECK (WusBuildSsdt (0x11, 1, b, sizeof b, &len) == 1 && len == 7);
  CHECK (WusBuildSsdt (0x00, 1, b, sizeof b, &len) == 1);
  CHECK (WusBuildSsdt (0x10, 2, b, sizeof b, &len) == 1);
  CHECK (WusBuildSsdt (0x10, 1, NULL, sizeof b, &len) == 1);
  CHECK (WusBuildSsdt (0x10, 1, b, sizeof b, NULL) == 1);
  CHECK (WusBuildSsdt (0x10, 1, b, WUS_SSDT_LEN - 1, &len) == 2 && len == 7);

  for (i = 0; i < 2; i++) {
    for (c = 0; c < 2; c++) {
      char  path[512];
      FILE  *f;

      memset (b, 0xEE, sizeof b);
      CHECK (WusBuildSsdt (cids[i], (unsigned)c, b, sizeof b, &len) == 0 && len == WUS_SSDT_LEN);
      CHECK (memcmp (b, "SSDT", 4) == 0 && b[4] == WUS_SSDT_LEN);
      CHECK (b[WUS_SSDT_LEN] == 0xEE);                 /* nothing written past the table */
      for (s = 0, k = 0; k < WUS_SSDT_LEN; k++) { s += b[k]; }
      CHECK ((s & 0xFF) == 0);                          /* ACPI checksum */
      if (argc > 1) {
        snprintf (path, sizeof path, "%s/%x_%d.aml", argv[1], cids[i], c);
        f = fopen (path, "wb");
        CHECK (f != NULL);
        if (f) { fwrite (b, 1, len, f); fclose (f); }
      }
    }
  }

  if (fails) { printf ("%d FAILED\n", fails); return 1; }
  printf ("test_ssdt: all passed\n");
  return 0;
}
