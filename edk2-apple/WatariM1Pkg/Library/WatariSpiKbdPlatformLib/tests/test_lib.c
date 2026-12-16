/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests: WatariSpiKbdPlatformLib (node parser and policy). The properties are built by hand exactly as the layer writes them
 * (cell sizes and property forms of el2/vgic/fdt_build.c); test_layer.c repeats the golden cases on the layer's own blob. */
#include <stdio.h>
#include <string.h>
#include <Library/WatariSpiKbdPlatformLib.h>

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define SPI3_PA  0x23510c000ULL
#define AP_PA    0x23c100000ULL
#define NUB_PA   0x23d1f0000ULL

static void Put64 (unsigned char *P, uint64_t V) { for (int i = 0; i < 8; i++) P[i] = (unsigned char)(V >> (56 - 8 * i)); }
static void Put32 (unsigned char *P, uint32_t V) { for (int i = 0; i < 4; i++) P[i] = (unsigned char)(V >> (24 - 8 * i)); }

/* A fixture: all the property storage a case may edit, plus the WSKP_NODE_PROPS that points into it. */
typedef struct {
  unsigned char  Reg[48], Pins[8], Gsiv[8], Powered[4], Layout[4];
  char           Mode[8], Names[40], Ctrls[40], Regmap[24];
  WSKP_NODE_PROPS  P;
} FIX;

static void Win (FIX *F, unsigned I, uint64_t Base, uint64_t Len) { Put64 (F->Reg + 16 * I, Base); Put64 (F->Reg + 16 * I + 8, Len); }

/* The node of `wel2.spi=<mode>` as the layer writes it, all three windows, layout absent, gsiv empty. */
static void Good (FIX *F, const char *Mode)
{
  static const char NAMES[] = "spi3\0pinctrl_ap\0pinctrl_nub";       /* +NUL = 28 bytes */
  static const char CTRLS[] = "pinctrl_ap\0pinctrl_nub";            /* +NUL = 23 bytes */

  memset (F, 0, sizeof *F);
  Win (F, 0, SPI3_PA, 0x4000);
  Win (F, 1, AP_PA, 0x4000);
  Win (F, 2, NUB_PA, 0x4000);
  Put32 (F->Pins, 195); Put32 (F->Pins + 4, 13);
  Put32 (F->Powered, 0xf);
  strcpy (F->Mode, Mode);
  memcpy (F->Names, NAMES, sizeof NAMES);
  memcpy (F->Ctrls, CTRLS, sizeof CTRLS);
  strcpy (F->Regmap, "v1");
  F->P.CompatFound = 1;
  F->P.Mode = F->Mode;         F->P.ModeSize = (uint32_t)strlen (Mode) + 1;
  F->P.Reg = F->Reg;           F->P.RegSize = 48;
  F->P.RegNames = F->Names;    F->P.RegNamesSize = 28;
  F->P.Pins = F->Pins;         F->P.PinsSize = 8;
  F->P.PinCtrls = F->Ctrls;    F->P.PinCtrlsSize = 23;
  F->P.Gsiv = F->Gsiv;         F->P.GsivSize = 0;      F->P.GsivPresent = 1;
  F->P.Powered = F->Powered;   F->P.PoweredSize = 4;
  F->P.Regmap = F->Regmap;     F->P.RegmapSize = 3;
  F->P.AddressCells = 2;       F->P.SizeCells = 2;
}

static WATARI_SPIKBD_NODE Sentinel (void) { WATARI_SPIKBD_NODE N; memset (&N, 0xA5, sizeof N); return N; }
static int Untouched (const WATARI_SPIKBD_NODE *N) { WATARI_SPIKBD_NODE S = Sentinel (); return memcmp (N, &S, sizeof S) == 0; }

/* Parse and demand a given status, and that Node is untouched on failure. */
static int Refused (FIX *F, WSKP_STATUS Want)
{
  WATARI_SPIKBD_NODE  N = Sentinel ();
  WSKP_STATUS         S = WskpParseNode (&F->P, &N);

  return (S == Want) && Untouched (&N);
}

/* ---- the first test (TDD): nothing is accepted without the node ---- */
static void test_no_node_fails_closed (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N = Sentinel ();

  Good (&F, "poll");
  F.P.CompatFound = 0;
  CHECK (WskpParseNode (&F.P, &N) == WSKP_NOT_FOUND && Untouched (&N));
  CHECK (WskpParseNode (NULL, &N) == WSKP_INVALID_PARAMETER);
  Good (&F, "poll");
  CHECK (WskpParseNode (&F.P, NULL) == WSKP_INVALID_PARAMETER);
}

static void test_good_modes (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  Good (&F, "probe");
  memset (&N, 0xA5, sizeof N);
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS);
  CHECK (N.Mode == WATARI_SPIKBD_MODE_PROBE && N.NumWindows == 3);
  CHECK (N.Window[0].Role == WATARI_SPIKBD_ROLE_SPI3 && N.Window[0].Base == SPI3_PA && N.Window[0].Size == 0x4000);
  CHECK (N.Window[1].Role == WATARI_SPIKBD_ROLE_PIN_AP && N.Window[1].Base == AP_PA);
  CHECK (N.Window[2].Role == WATARI_SPIKBD_ROLE_PIN_NUB && N.Window[2].Base == NUB_PA);
  CHECK (!N.Window[0].Rw && !N.Window[1].Rw && !N.Window[2].Rw);               /* probe: everything read-only */
  CHECK (N.EnablePin == 195 && N.ReadyPin == 13 && N.EnableRole == WATARI_SPIKBD_ROLE_PIN_AP && N.ReadyRole == WATARI_SPIKBD_ROLE_PIN_NUB);
  CHECK (N.NumGsiv == 0 && N.PoweredMask == 0xf && !N.HasLayout && !strcmp (N.Regmap, "v1"));

  Good (&F, "poll");
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.Mode == WATARI_SPIKBD_MODE_POLL);
  CHECK (N.Window[0].Rw && N.Window[1].Rw && !N.Window[2].Rw);                 /* poll: spi3 + pinctrl_ap */

  Good (&F, "irq");
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.Mode == WATARI_SPIKBD_MODE_IRQ);
  CHECK (N.Window[0].Rw && N.Window[1].Rw && N.Window[2].Rw);                  /* irq: all three */
}

static void test_probe_partial_windows (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  /* probe with only spi3 powered: one window, pin-ctrls still name both controllers */
  Good (&F, "probe");
  F.P.RegSize = 16; F.P.RegNamesSize = 5;
  Put32 (F.Powered, 0x1);
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.NumWindows == 1 && N.Window[0].Role == WATARI_SPIKBD_ROLE_SPI3);
  CHECK (!WskpNodeOsUsable (&N));
  /* the controller alone is required: pinctrl_ap alone is refused */
  Good (&F, "probe");
  memmove (F.Reg, F.Reg + 16, 16); memmove (F.Names, F.Names + 5, 11);
  F.P.RegSize = 16; F.P.RegNamesSize = 11;
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_optional_layout_and_gsiv (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  Good (&F, "irq");
  Put32 (F.Layout, 0x2a);
  F.P.Layout = F.Layout; F.P.LayoutSize = 4;
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.HasLayout && N.Layout == 0x2a);
  F.P.LayoutSize = 3;
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  F.P.LayoutSize = 8;
  CHECK (Refused (&F, WSKP_UNSUPPORTED));

  Good (&F, "irq");
  Put32 (F.Gsiv, 649); Put32 (F.Gsiv + 4, 650);
  F.P.GsivSize = 4;
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.NumGsiv == 1 && N.Gsiv[0] == 649);
  F.P.GsivSize = 8;
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.NumGsiv == 2 && N.Gsiv[1] == 650);
  F.P.GsivSize = 12;                                        /* three: over the limit */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  F.P.GsivSize = 6;                                         /* not a multiple of 4 */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  F.P.GsivSize = 8; Put32 (F.Gsiv + 4, 649);                /* duplicate */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  F.P.GsivSize = 4; Put32 (F.Gsiv, 31);                     /* below the SPI range */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Put32 (F.Gsiv, 1020);                                     /* above it */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Put32 (F.Gsiv, 0);
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  F.P.Gsiv = NULL; Put32 (F.Gsiv, 649);                     /* size without a pointer */
  CHECK (Refused (&F, WSKP_UNSUPPORTED));

  /* interrupts outside mode irq: refused */
  Good (&F, "poll");
  Put32 (F.Gsiv, 649); F.P.GsivSize = 4;
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "probe");
  Put32 (F.Gsiv, 649); F.P.GsivSize = 4;
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_missing_properties (void)
{
  FIX  F;

  Good (&F, "poll"); F.P.Mode = NULL;     CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.Reg = NULL;      CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.RegNames = NULL; CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.Pins = NULL;     CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.PinCtrls = NULL; CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.GsivPresent = 0; CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.Powered = NULL;  CHECK (Refused (&F, WSKP_NOT_FOUND));
  Good (&F, "poll"); F.P.Regmap = NULL;   CHECK (Refused (&F, WSKP_NOT_FOUND));
}

static void test_duplicate_and_cells (void)
{
  FIX  F;

  Good (&F, "poll"); F.P.Duplicate = 1;    CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.AddressCells = 1; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.SizeCells = 1;    CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.AddressCells = 0; F.P.SizeCells = 0; CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_mode_parse (void)
{
  FIX         F;
  WSKP_U32    M = 99;

  CHECK (WskpParseMode ("probe", 6, &M) == WSKP_SUCCESS && M == WATARI_SPIKBD_MODE_PROBE);
  CHECK (WskpParseMode ("poll", 5, &M) == WSKP_SUCCESS && M == WATARI_SPIKBD_MODE_POLL);
  CHECK (WskpParseMode ("irq", 4, &M) == WSKP_SUCCESS && M == WATARI_SPIKBD_MODE_IRQ);
  M = 99;
  CHECK (WskpParseMode ("off", 4, &M) == WSKP_UNSUPPORTED && M == 99);
  CHECK (WskpParseMode ("dma", 4, &M) == WSKP_UNSUPPORTED);
  CHECK (WskpParseMode ("Poll", 5, &M) == WSKP_UNSUPPORTED);
  CHECK (WskpParseMode ("pollx", 6, &M) == WSKP_UNSUPPORTED);
  CHECK (WskpParseMode ("poll", 4, &M) == WSKP_UNSUPPORTED);          /* NUL outside the size */
  CHECK (WskpParseMode ("", 0, &M) == WSKP_UNSUPPORTED);
  CHECK (WskpParseMode (NULL, 4, &M) == WSKP_INVALID_PARAMETER);
  CHECK (WskpParseMode ("poll", 5, NULL) == WSKP_INVALID_PARAMETER);
  Good (&F, "off");    CHECK (Refused (&F, WSKP_UNSUPPORTED));        /* a node never says off */
  Good (&F, "poll");   F.P.ModeSize = 4; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "foo");    CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_windows_refused (void)
{
  FIX  F;

  /* reg size: empty, not a multiple of 16, more than three windows */
  Good (&F, "poll"); F.P.RegSize = 0;  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.RegSize = 47; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.RegSize = 64; F.P.RegNamesSize = 28; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  /* names: fewer or more than windows, unterminated, unknown, duplicate */
  Good (&F, "poll"); F.P.RegNamesSize = 22; CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* ends inside the third name's terminator */
  Good (&F, "poll"); F.P.RegNamesSize = 27; CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* third name unterminated */
  Good (&F, "poll"); F.P.RegNamesSize = 29; CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* trailing junk */
  Good (&F, "poll"); F.P.RegNamesSize = 16; CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* only two names for three windows */
  Good (&F, "poll"); memcpy (F.Names + 5, "pinctrl_xx", 10);  CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* unknown role name */
  Good (&F, "poll"); memcpy (F.Names + 5, "spi3\0", 5); CHECK (Refused (&F, WSKP_UNSUPPORTED));  /* duplicate role */
  Good (&F, "poll"); memcpy (F.Names, "dwc3", 4);  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  /* sizes */
  Good (&F, "poll"); Win (&F, 0, SPI3_PA, 0);       CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 1, AP_PA, 0x8000);    CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 1, AP_PA, 0x1000);    CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 2, NUB_PA, 0x10000);  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 0, SPI3_PA, 0x100000000ULL); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  /* alignment, zero base, wrap, overlap */
  Good (&F, "poll"); Win (&F, 0, SPI3_PA + 0x1000, 0x4000); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 1, 0, 0x4000);                CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 2, 0xffffffffffffc000ULL, 0x4000); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Win (&F, 1, SPI3_PA, 0x4000);          CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* same page as spi3 */
  /* the controller window must exist even in probe */
  Good (&F, "probe"); F.P.RegSize = 32; F.P.RegNamesSize = 22; memmove (F.Reg, F.Reg + 16, 32); memmove (F.Names, F.Names + 5, 23);
  CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_pins_refused (void)
{
  FIX  F;

  Good (&F, "poll"); F.P.PinsSize = 4;  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.PinsSize = 12; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Put32 (F.Pins, 512);  CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Put32 (F.Pins + 4, 0xffffffffu); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Put32 (F.Pins + 4, 195); CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* same pin twice */
  Good (&F, "poll"); Put32 (F.Pins, 511); Put32 (F.Pins + 4, 0);
  { WATARI_SPIKBD_NODE N; CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.EnablePin == 511 && N.ReadyPin == 0); }
  /* pin-ctrls */
  Good (&F, "poll"); F.P.PinCtrlsSize = 11; CHECK (Refused (&F, WSKP_UNSUPPORTED));    /* one name */
  Good (&F, "poll"); F.P.PinCtrlsSize = 22; CHECK (Refused (&F, WSKP_UNSUPPORTED));    /* unterminated */
  Good (&F, "poll"); F.P.PinCtrlsSize = 30; memcpy (F.Ctrls + 23, "pinctrl_ap\0", 11); CHECK (Refused (&F, WSKP_UNSUPPORTED));  /* three names */
  Good (&F, "poll"); memcpy (F.Ctrls + 11, "pinctrl_ap\0", 11); F.P.PinCtrlsSize = 22; CHECK (Refused (&F, WSKP_UNSUPPORTED));  /* both on one controller */
  Good (&F, "poll"); memcpy (F.Ctrls, "spi3\0\0\0\0\0\0\0", 11); CHECK (Refused (&F, WSKP_UNSUPPORTED));    /* a non pin controller */
  Good (&F, "poll"); memcpy (F.Ctrls, "gpio_ap___", 10); CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_powered_and_regmap (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  Good (&F, "poll"); Put32 (F.Powered, 0x7); CHECK (Refused (&F, WSKP_UNSUPPORTED));    /* poll needs all four blocks */
  Good (&F, "irq");  Put32 (F.Powered, 0xe); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); Put32 (F.Powered, 0x1f); CHECK (Refused (&F, WSKP_UNSUPPORTED));   /* bit outside the four */
  Good (&F, "probe"); Put32 (F.Powered, 0x3); CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && N.PoweredMask == 3);
  Good (&F, "probe"); Put32 (F.Powered, 0x10); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.PoweredSize = 8; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.PoweredSize = 0; CHECK (Refused (&F, WSKP_UNSUPPORTED));

  Good (&F, "poll"); strcpy (F.Regmap, "v2"); CHECK (Refused (&F, WSKP_UNSUPPORTED));        /* unknown table */
  Good (&F, "poll"); strcpy (F.Regmap, "V1"); CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); strcpy (F.Regmap, "");   F.P.RegmapSize = 1; CHECK (Refused (&F, WSKP_UNSUPPORTED));
  Good (&F, "poll"); F.P.RegmapSize = 2;      CHECK (Refused (&F, WSKP_UNSUPPORTED));        /* NUL outside the size */
  Good (&F, "poll"); strcpy (F.Regmap, "v1xxxxxxxxxxxxxxxxxxx"); F.P.RegmapSize = 22; CHECK (Refused (&F, WSKP_UNSUPPORTED));
}

static void test_policy (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  Good (&F, "probe"); CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && !WskpNodeOsUsable (&N));   /* all windows read-only */
  Good (&F, "poll");  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && WskpNodeOsUsable (&N));
  Good (&F, "irq");   CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && WskpNodeOsUsable (&N));
  CHECK (!WskpNodeOsUsable (NULL));

  Good (&F, "poll");
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS);
  { WATARI_SPIKBD_NODE M = N; M.Mode = WATARI_SPIKBD_MODE_PROBE;  CHECK (!WskpNodeOsUsable (&M)); }
  { WATARI_SPIKBD_NODE M = N; M.Mode = WATARI_SPIKBD_MODE_OFF;    CHECK (!WskpNodeOsUsable (&M)); }
  { WATARI_SPIKBD_NODE M = N; M.NumWindows = 2;                   CHECK (!WskpNodeOsUsable (&M)); }
  { WATARI_SPIKBD_NODE M = N; M.PoweredMask = 0x7;                CHECK (!WskpNodeOsUsable (&M)); }
  { WATARI_SPIKBD_NODE M = N; M.Window[0].Rw = 0;                 CHECK (!WskpNodeOsUsable (&M)); }   /* spi3 read-only */
  { WATARI_SPIKBD_NODE M = N; M.Window[1].Rw = 0;                 CHECK (!WskpNodeOsUsable (&M)); }   /* enable pin's controller read-only */
  /* roles swapped (H-5): the enable pin on the nub, which is read-only in poll */
  { WATARI_SPIKBD_NODE M = N; M.EnableRole = WATARI_SPIKBD_ROLE_PIN_NUB; M.ReadyRole = WATARI_SPIKBD_ROLE_PIN_AP; CHECK (!WskpNodeOsUsable (&M)); }
  /* irq needs the ready pin's controller writable too */
  { WATARI_SPIKBD_NODE M = N; M.Mode = WATARI_SPIKBD_MODE_IRQ; M.Window[2].Rw = 0; CHECK (!WskpNodeOsUsable (&M)); }
  { WATARI_SPIKBD_NODE M = N; M.Mode = WATARI_SPIKBD_MODE_IRQ; M.Window[2].Rw = 1; CHECK (WskpNodeOsUsable (&M)); }
}

static void test_rw_table (void)
{
  CHECK (!WskpRoleRw (WATARI_SPIKBD_MODE_PROBE, 0) && !WskpRoleRw (WATARI_SPIKBD_MODE_PROBE, 1) && !WskpRoleRw (WATARI_SPIKBD_MODE_PROBE, 2));
  CHECK (WskpRoleRw (WATARI_SPIKBD_MODE_POLL, 0) && WskpRoleRw (WATARI_SPIKBD_MODE_POLL, 1) && !WskpRoleRw (WATARI_SPIKBD_MODE_POLL, 2));
  CHECK (WskpRoleRw (WATARI_SPIKBD_MODE_IRQ, 0) && WskpRoleRw (WATARI_SPIKBD_MODE_IRQ, 1) && WskpRoleRw (WATARI_SPIKBD_MODE_IRQ, 2));
  CHECK (!WskpRoleRw (WATARI_SPIKBD_MODE_IRQ, 3) && !WskpRoleRw (WATARI_SPIKBD_MODE_OFF, 0) && !WskpRoleRw (9, 0));
  CHECK (!strcmp (WskpRoleName (0), "spi3") && !strcmp (WskpRoleName (1), "pinctrl_ap") && !strcmp (WskpRoleName (2), "pinctrl_nub"));
  CHECK (WskpRoleName (3) == NULL);
}

static void test_find_window (void)
{
  FIX                 F;
  WATARI_SPIKBD_NODE  N;

  Good (&F, "poll");
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS);
  CHECK (WskpFindWindow (&N, 2) && WskpFindWindow (&N, 2)->Base == NUB_PA);
  CHECK (WskpFindWindow (&N, 3) == NULL && WskpFindWindow (NULL, 0) == NULL);
  /* the order of reg is free: nub first */
  Good (&F, "poll");
  memcpy (F.Names, "pinctrl_nub\0pinctrl_ap\0spi3", 28);
  Win (&F, 0, NUB_PA, 0x4000); Win (&F, 1, AP_PA, 0x4000); Win (&F, 2, SPI3_PA, 0x4000);
  CHECK (WskpParseNode (&F.P, &N) == WSKP_SUCCESS && WskpFindWindow (&N, 0)->Base == SPI3_PA && N.Window[0].Role == 2 && WskpNodeOsUsable (&N));
}

#define RUN(t) do { int before = t_fail; t (); printf ("%s  %s\n", t_fail == before ? "ok  " : "FAIL", #t); } while (0)

int main (void)
{
  RUN (test_no_node_fails_closed);
  RUN (test_good_modes);
  RUN (test_probe_partial_windows);
  RUN (test_optional_layout_and_gsiv);
  RUN (test_missing_properties);
  RUN (test_duplicate_and_cells);
  RUN (test_mode_parse);
  RUN (test_windows_refused);
  RUN (test_pins_refused);
  RUN (test_powered_and_regmap);
  RUN (test_policy);
  RUN (test_rw_table);
  RUN (test_find_window);
  printf ("%d checks, %d failed\n", t_checks, t_fail);
  return t_fail ? 1 : 0;
}
