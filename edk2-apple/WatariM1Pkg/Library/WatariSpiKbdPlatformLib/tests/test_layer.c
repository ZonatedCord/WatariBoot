/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host test: the parser against the guest FDT that the LAYER'S OWN builder produces (el2/vgic/fdt_build.c, el2/boot/spi_windows.c,
 * linked from the el2 host build objects). Nothing here is hand-copied from the layer's output: the cmdline goes through the layer's parser, the
 * node through its builder, the properties are read back with the layer's blob walker and handed to WskpParseNode. If the layer changes
 * the node (cell sizes, names, forms), this test fails. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <Library/WatariSpiKbdPlatformLib.h>
#include "fdt.h"
#include "wel2_spi.h"
#include "wel2_maps.h"
#include "wel2_fdt_build.h"

static int t_checks, t_fail;
#define CHECK(c) do { t_checks++; if (!(c)) { t_fail++; printf("    FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char NODE[64];     /* the node name carries the first window's base, so it depends on the powered mask */

struct pr { char node[64], name[48]; uint8_t val[128]; uint32_t len; };
struct col { struct pr p[256]; unsigned n; };

static bool collect_cb (void *ctx, unsigned depth, const char *node, const char *prop, uint8_t *val, uint32_t len)
{
  struct col *c = ctx;
  struct pr  *p = &c->p[c->n++];

  (void)depth;
  strncpy (p->node, node, sizeof (p->node) - 1);
  strncpy (p->name, prop, sizeof (p->name) - 1);
  p->len = len;
  memcpy (p->val, val, len < sizeof (p->val) ? len : sizeof (p->val));
  return false;
}

static const struct pr *Find (const struct col *c, const char *node, const char *name)
{
  for (unsigned i = 0; i < c->n; i++)
    if (!strcmp (c->p[i].node, node) && !strcmp (c->p[i].name, name))
      return &c->p[i];
  return NULL;
}

static uint8_t BLOB[WEL2_GFDT_MAX + 64];
static struct col COL;

/* Build the guest FDT for a boot-argument string, read the node's properties back. Returns 1 if the node exists. */
static int Layer (const char *cmdline, WSKP_NODE_PROPS *P, struct wel2_spi_win *tab)
{
  static const struct wel2_range ranges[] = { { 0x802000000ULL, 0x100000000ULL }, { 0x980000000ULL, 0x40000000ULL } };
  struct wel2_gfdt_in   in;
  struct wel2_spi_cfg   cfg;
  uint32_t              size = 0;
  const struct pr       *p;

  memset (&in, 0, sizeof (in));
  in.platform = "t8103"; in.ranges = ranges; in.nranges = 2;
  in.gicd_base = 0xf00000000ULL; in.gicr_base = 0xf10000000ULL; in.gicr_stride = 0x20000;
  in.ncores = 2; in.mpidr[0] = 0x80000000ULL; in.mpidr[1] = 0x80000001ULL; in.fb_mode = "none";
  CHECK (spi_windows_parse (cmdline, &cfg) == NULL);
  for (unsigned i = 0; i < WEL2_SPI_NWIN; i++) tab[i] = *spi_windows_table (i);
  CHECK (spi_windows_gfdt_fill_rows (&in.spi, &cfg, tab, WEL2_SPI_NWIN) == 0);
  CHECK (guest_fdt_build (BLOB, sizeof (BLOB), &in, &size) == 0);
  CHECK (fdt_check (BLOB) == 0);
  memset (&COL, 0, sizeof (COL));
  CHECK (fdt_walk_props (BLOB, collect_cb, &COL) == 0);

  memset (P, 0, sizeof (*P));
  NODE[0] = 0;
  for (unsigned i = 0; i < COL.n; i++)
    if (!strncmp (COL.p[i].node, "watari-spi-kbd@", 15))
      strcpy (NODE, COL.p[i].node);
  if (!NODE[0])
    return 0;
  p = Find (&COL, NODE, "compatible");
  P->CompatFound = !strcmp ((const char *)p->val, "watari,spi-kbd");
  /* the parent cells: the layer writes them on the root node */
  p = Find (&COL, "", "#address-cells"); if (!p) p = Find (&COL, "/", "#address-cells");
  P->AddressCells = p && p->len == 4 ? ((uint32_t)p->val[0] << 24) | (p->val[1] << 16) | (p->val[2] << 8) | p->val[3] : 0;
  p = Find (&COL, "", "#size-cells"); if (!p) p = Find (&COL, "/", "#size-cells");
  P->SizeCells = p && p->len == 4 ? ((uint32_t)p->val[0] << 24) | (p->val[1] << 16) | (p->val[2] << 8) | p->val[3] : 0;
#define GET(field, size, prop) do { p = Find (&COL, NODE, prop); if (p) { P->field = (const void *)p->val; P->size = p->len; } } while (0)
  GET (Mode, ModeSize, "watari,mode");
  GET (Reg, RegSize, "reg");
  GET (RegNames, RegNamesSize, "reg-names");
  GET (Pins, PinsSize, "watari,pins");
  GET (PinCtrls, PinCtrlsSize, "watari,pin-ctrls");
  GET (Gsiv, GsivSize, "watari,gsiv");
  P->GsivPresent = Find (&COL, NODE, "watari,gsiv") != NULL;
  GET (Powered, PoweredSize, "watari,powered");
  GET (Layout, LayoutSize, "watari,layout");
  GET (Regmap, RegmapSize, "watari,regmap");
  return 1;
}

static void t_off_has_no_node (void)
{
  WSKP_NODE_PROPS     P;
  struct wel2_spi_win tab[WEL2_SPI_NWIN];
  WATARI_SPIKBD_NODE  N;

  CHECK (!Layer ("", &P, tab));
  CHECK (WskpParseNode (&P, &N) == WSKP_NOT_FOUND);
  CHECK (!Layer ("wel2.spi=off", &P, tab));
}

static void t_modes (void)
{
  static const struct { const char *cmd; WSKP_U32 mode; int rw[3]; int usable; } c[] = {
    { "wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf", WATARI_SPIKBD_MODE_PROBE, { 0, 0, 0 }, 0 },
    { "wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf",   WATARI_SPIKBD_MODE_POLL,  { 1, 1, 0 }, 1 },
    { "wel2.spi=irq wel2.spi.gate=G5 wel2.spi.powered=0xf",    WATARI_SPIKBD_MODE_IRQ,   { 1, 1, 1 }, 1 },
  };

  for (unsigned i = 0; i < 3; i++) {
    WSKP_NODE_PROPS     P;
    struct wel2_spi_win tab[WEL2_SPI_NWIN];
    WATARI_SPIKBD_NODE  N;

    CHECK (Layer (c[i].cmd, &P, tab));
    CHECK (WskpParseNode (&P, &N) == WSKP_SUCCESS);
    CHECK (N.Mode == c[i].mode && N.NumWindows == 3 && N.NumGsiv == 0 && N.PoweredMask == 0xf && !N.HasLayout);
    CHECK (!strcmp (N.Regmap, WEL2_SPI_REGMAP));
    CHECK (N.EnablePin == WEL2_SPI_PIN_ENABLE && N.ReadyPin == WEL2_SPI_PIN_READY);
    CHECK (!strcmp (WskpRoleName (N.EnableRole), WEL2_SPI_PIN_ENABLE_CTL) && !strcmp (WskpRoleName (N.ReadyRole), WEL2_SPI_PIN_READY_CTL));
    for (unsigned w = 0; w < 3; w++) {
      const struct wel2_spi_win *row = spi_windows_table (w);

      CHECK (N.Window[w].Base == row->base && N.Window[w].Size == row->size);
      CHECK (!strcmp (WskpRoleName (N.Window[w].Role), row->name));
      /* the library's read/write flag equals the layer's own decision for the same cfg */
      CHECK ((N.Window[w].Rw != 0) == c[i].rw[w]);
    }
    {
      struct wel2_spi_cfg cfg;

      CHECK (spi_windows_parse (c[i].cmd, &cfg) == NULL);
      for (unsigned w = 0; w < 3; w++)
        CHECK ((N.Window[w].Rw != 0) == spi_windows_is_rw (&cfg, spi_windows_table (w)));
    }
    CHECK ((WskpNodeOsUsable (&N) != 0) == c[i].usable);
  }
}

static void t_layout (void)
{
  WSKP_NODE_PROPS     P;
  struct wel2_spi_win tab[WEL2_SPI_NWIN];
  WATARI_SPIKBD_NODE  N;

  CHECK (Layer ("wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf wel2.spi.layout=0x2a", &P, tab));
  CHECK (WskpParseNode (&P, &N) == WSKP_SUCCESS && N.HasLayout && N.Layout == 0x2a);
}

static void t_probe_partial (void)
{
  WSKP_NODE_PROPS     P;
  struct wel2_spi_win tab[WEL2_SPI_NWIN];
  WATARI_SPIKBD_NODE  N;

  /* spi3, sio and spi_p powered (0x7), pinctrl not: the layer maps one window; the library accepts and says "not usable by the OS" */
  CHECK (Layer ("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x7", &P, tab));
  CHECK (WskpParseNode (&P, &N) == WSKP_SUCCESS && N.NumWindows == 1 && !WskpNodeOsUsable (&N));
  /* pinctrl only (bit 3): the two pin controllers without spi3: the library refuses the node */
  CHECK (Layer ("wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0x8", &P, tab));
  CHECK (WskpParseNode (&P, &N) == WSKP_UNSUPPORTED);
}

#define RUN(t) do { int before = t_fail; t (); printf ("%s  %s\n", t_fail == before ? "ok  " : "FAIL", #t); } while (0)

int main (void)
{
  RUN (t_off_has_no_node);
  RUN (t_modes);
  RUN (t_layout);
  RUN (t_probe_partial);
  printf ("%d checks, %d failed\n", t_checks, t_fail);
  return t_fail ? 1 : 0;
}
