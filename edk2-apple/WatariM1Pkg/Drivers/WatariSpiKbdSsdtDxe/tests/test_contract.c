/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Contract test between the SSDT builder and WatariSpiHid.sys: the _DSD the firmware emits is walked with the rules of
 * drivers/windows/WatariSpiHid/Acpi.c (a property is a package of exactly two elements, a string name shorter than
 * WSH_DSD_NAME_MAX and a string or integer value) and fed to the driver's own wshdrv_props_set / wshdrv_check_props.
 * Acpi.c itself needs the WDK and is not compiled here.
 */
#include <stdio.h>
#include <string.h>
#include "WatariSpiKbdSsdtCore.h"
#include "wshdrv_glue.h"

static int t_fail;
#define CHECK(c) do { if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

/* One AML string or integer at *p; returns 0 if it is neither. */
static int Value (const uint8_t **p, const char **str, uint64_t *num)
{
  const uint8_t  *q = *p;
  unsigned       n = 0;

  *str = NULL;
  *num = 0;
  if (*q == 0x0D) {
    *str = (const char *)q + 1;
    *p   = q + 2 + strlen (*str);
    return 1;
  }

  if (*q == 0x00 || *q == 0x01) {
    *num = *q;
    *p   = q + 1;
    return 1;
  }

  n = (*q == 0x0A) ? 1 : (*q == 0x0B) ? 2 : (*q == 0x0C) ? 4 : 0;
  for (unsigned i = 0; i < n; i++) {
    *num |= (uint64_t)q[1 + i] << (8 * i);
  }

  *p = q + 1 + n;
  return n != 0;
}

/* Skip a PkgLength. */
static const uint8_t *SkipLen (const uint8_t *p) { return p + 1 + (*p >> 6); }

/* Feed every property of the table's _DSD to the driver's store; returns the number of properties. */
static unsigned Feed (const uint8_t *t, size_t len, wshdrv_props *P)
{
  const uint8_t  *p = NULL;
  unsigned       n;

  for (size_t i = 0; i + 5 < len; i++) {
    if (!memcmp (t + i, "\x08_DSD\x12", 6)) {
      p = SkipLen (t + i + 6);
      break;
    }
  }

  CHECK (p != NULL);
  if (p == NULL) {
    return 0;
  }

  CHECK (*p++ == 2);                      /* UUID, property list */
  CHECK (*p++ == 0x11);
  CHECK (*p < 0x40);                      /* one-byte PkgLength: it counts itself */
  p += *p;                                /* the whole UUID buffer */
  CHECK (*p++ == 0x12);
  p = SkipLen (p);
  n = *p++;
  for (unsigned i = 0; i < n; i++) {
    const char  *name, *str;
    uint64_t    num;

    CHECK (*p++ == 0x12);
    p = SkipLen (p);
    CHECK (*p++ == 2);
    CHECK (Value (&p, &name, &num) && name != NULL);
    if (name == NULL) {
      return i;
    }

    CHECK (strlen (name) + 1 < ACPI_NAME_MAX);
    CHECK (Value (&p, &str, &num));
    CHECK (wshdrv_props_set (P, name, str, num) == 1);      /* a name the driver knows, a value it accepts */
  }

  return n;
}

int main (void)
{
  static const WSSK_CLOCKS  Clk = { 120000000u, 6000000u };      /* test values, not the driver's defaults */

  for (int layout = 0; layout <= 1; layout++) {
    WATARI_SPIKBD_NODE  N;
    uint8_t             buf[WSSK_SSDT_MAX];
    size_t              len = 0;
    wshdrv_props        P;
    enum wsh_mode       mode = WSH_MODE_OFF;

    memset (&N, 0, sizeof N);
    N.Mode = WATARI_SPIKBD_MODE_POLL;
    N.NumWindows = 3;
    for (unsigned i = 0; i < 3; i++) {
      N.Window[i].Role = i; N.Window[i].Base = 0x200000000ULL + 0x10000 * i; N.Window[i].Size = 0x4000;
      N.Window[i].Rw = WskpRoleRw (N.Mode, i);
    }

    N.EnablePin = 195; N.ReadyPin = 13;
    /* the non-default assignment: the driver must take it from the table, not from its own default */
    N.EnableRole = layout ? WATARI_SPIKBD_ROLE_PIN_AP : WATARI_SPIKBD_ROLE_PIN_NUB;
    N.ReadyRole  = layout ? WATARI_SPIKBD_ROLE_PIN_NUB : WATARI_SPIKBD_ROLE_PIN_AP;
    N.Window[2].Rw = 1;                   /* so that the enable pin may live on the nub controller */
    N.PoweredMask = 0xf;
    N.HasLayout = layout; N.Layout = 0x2a;
    strcpy (N.Regmap, "v1");

    CHECK (WsskBuildSsdt (&N, &Clk, buf, sizeof buf, &len) == WSKP_SUCCESS);
    wshdrv_props_init (&P);
    CHECK (Feed (buf, len, &P) == (layout ? 9u : 8u));
    CHECK (P.seen == (layout ? 0x1FFu : (0x1FFu & ~(unsigned)WSHDRV_P_LAYOUT)));   /* every property the driver reads */
    /* the builder passes any assignment through; the driver accepts only the one measured on the machine */
    if (layout) {
      CHECK (wshdrv_check_props (&P, &mode) == WSHDRV_OK && mode == WSH_MODE_POLL);
    } else {
      CHECK (wshdrv_check_props (&P, &mode) == WSHDRV_E_PINS);
    }
    CHECK (P.enable_pin == 195 && P.ready_pin == 13 && P.ref_clk_hz == Clk.RefClkHz && P.bus_hz == Clk.BusHz);
    CHECK (P.enable_res == N.EnableRole && P.ready_res == N.ReadyRole);
    CHECK (!strcmp (P.regmap, "v1") && (!layout || P.layout == 0x2a));
  }

  printf ("%s  contract with WatariSpiHid.sys\n", t_fail ? "FAIL" : "ok  ");
  return t_fail ? 1 : 0;
}
