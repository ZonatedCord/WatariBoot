/** @file
  Watari Boot, watari-spi-kbd K-8: the pure core of WatariSpiKbdProbeDxe (G1b read-only probe, G2 reset + discovery, G3 key echo).
  C11, no libc, no EDK2: built into the driver and into the host tests (tests/). It runs over the SAME libraries as the Windows
  driver (drivers/spi-hid: wsh_ctrl, wsh_pin, wsh_core, wsh_hid) and adds only orchestration, panel lines and a key decoder.

  Safety shape [verified: DESIGN-IN-THE-SMALL 1, 2.1, 2.2, 5]:
    - probe: every access goes through a guard whose write callback counts and REFUSES; only wsh_ctrl_peek words and the pin register of the
      two keyboard pins are read; the data port (pop_regs) is never read.
    - probe and poll: the function select of the SPI3 pins (the pin table's func_pins) is read and judged; never written. A wrong
      one stops poll before its first write.
    - discovery that fails for a protocol or timeout reason falls back to a raw read that sends nothing; never a discovery pass.
    - poll: needs the tables marked usable. The shipped tables are usable=false (rows ASM); this core never changes that. The driver makes a
      local usable copy only in a build with -D WATARI_M1_SPIKBD_G2 ("deliberate, unmeasured rows, Marco's G2 scope decision").
  Panel strings follow DESIGN-IN-THE-SMALL 1: `SPIKBD: <string>`, `timeout <step>`, `proto <step>`, `<wsh_err_str> <step>`.

  Copyright (c) 2026, the Watari Boot authors. All rights reserved.<BR>
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/
#ifndef WATARI_SPIKBD_PROBE_CORE_H_
#define WATARI_SPIKBD_PROBE_CORE_H_

#include <stdbool.h>
#include <stdint.h>

#include "wsh_common.h"
#include "wsh_core.h"
#include "wsh_hid.h"
#include "wsh_ctrl.h"
#include "wsh_pin.h"

#define SPK_LINE_SIZE        80u
#define SPK_LINES            24u
#define SPK_ECHO_US_DEFAULT  60000000u    /* the key echo window: 60 s, or until Esc */
#define SPK_READY_POLL_US    100u         /* ready-pin poll step while waiting */
#define SPK_ECHO_IDLE_US     1000u        /* pause between ready checks in the echo loop */
#define SPK_DISC_ITER_MAX    65536u       /* bound on discovery events (rows times their re-read backstop) */
#define SPK_ECHO_ITER_MAX    2000000u     /* bound on echo loop passes, whatever the clock does */
#define SPK_KEYS_MAX         6u           /* key array entries the echo follows (the boot report has 6) */
#define SPK_RAW_PKT_MAX      16u          /* packets printed raw */
#define SPK_RAW_BYTES        12u          /* bytes of each */
#define SPK_KEY_LINES_MAX    200u
#define SPK_XFER_TIMEOUT_US  200000u
#define SPK_TICK_US          100000u      /* repaint rate of the screen block during the echo */
#define SPK_USAGE_ESC        0x29u
#define SPK_ECHO_STUCK_US    2000000u     /* only bad or empty packets this long with ready asserted: the echo ends with a failure */
#define SPK_ECHO_BAD_MAX     4096u        /* the same by count, for a clock that does not advance */
#define SPK_FB_INTERVAL_US   10000u       /* fallback: pause between reads */
#define SPK_FB_LOG_MAX       6u           /* fallback: non-blank packets printed */
#define SPK_FB_BYTES         16u          /* bytes of each */
#define SPK_FB_REPORT_ID     1u           /* id, modifiers, reserved, 6 keys [, Fn] */
#define SPK_PIN_LINES        10u          /* G2/G3 screen: the lines at the top that never scroll */

/* The word list of the G1b probe (DESIGN-IN-THE-SMALL 5): the rows wsh_ctrl_peek accepts. */
#define SPK_PROBE_WORDS 13u

typedef void (*spk_sink)(void *ctx, const char *line);

/* A window, as the driver mapped it. io == NULL: the window is absent. */
typedef struct spk_win {
    const wsh_io *io;
    uint32_t      len;
    const char   *name;      /* "spi3", "pinctrl_ap", "pinctrl_nub" */
    bool          rw;        /* the layer maps this window read/write in this mode; writes to any other window are refused by a guard */
} spk_win;

typedef struct spk_hw {
    spk_win  spi, en, rd;    /* controller; window of the enable pin; window of the ready pin */
    uint32_t enable_pin, ready_pin;
    uint32_t ref_clk_hz, bus_hz;   /* G2 only; G1 A5 value, never a literal in this code */
} spk_hw;

/* Write guard: wraps a real io. Reads, time and stalls pass; the write callback counts, and forwards only if allowed. */
typedef struct spk_guard {
    const wsh_io *real;
    bool          allow;
    uint32_t      writes;    /* writes forwarded */
    uint32_t      refused;   /* writes refused */
    wsh_io        io;
} spk_guard;
void spk_guard_init(spk_guard *g, const wsh_io *real, bool allow_writes);

/* The bus the session runs on. spk_real_open builds one over wsh_ctrl and wsh_pin; the tests supply a fake. */
typedef struct spk_bus {
    void    *ctx;
    wsh_err (*enable)(void *ctx, bool level);               /* enable pin */
    wsh_err (*ready)(void *ctx, bool *asserted);            /* ready line asserted? */
    wsh_err (*cs)(void *ctx, bool active);
    wsh_err (*xfer)(void *ctx, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t timeout_us);
    uint64_t (*now_us)(void *ctx);
    void    (*stall_us)(void *ctx, uint32_t us);
} spk_bus;

/* The real bus over the libraries. Tables are LOCAL copies; usable is set from `usable`, and only then. */
typedef struct spk_real {
    wsh_regmap  rm;
    wsh_pinmap  pm_en, pm_rd;
    wsh_ctrl    ctrl;
    spk_guard   guard[3];            /* spi, enable window, ready window: a write goes through only if that window is rw */
    spk_hw      hwg;                 /* the hw description with the guarded io */
    const spk_hw *hw;
    bool        ready_active_low;   /* [hypothesis H-6] */
    bool        up;
    spk_bus     bus;
} spk_real;

/* What the pinned block shows. A NULL status: the step was not reached. All strings are static. */
typedef struct spk_sum {
    bool             on;                 /* poll/session screen: pinned block, then the scrolling lines */
    const spk_real  *real;               /* writes; NULL on a fake bus */
    const wsh_ctrl  *ctrl;               /* transfer counters; NULL on a fake bus */
    unsigned         n_func;
    uint32_t         func_pin[WSH_PIN_FUNC_MAX], func_raw[WSH_PIN_FUNC_MAX];
    bool             func_ok[WSH_PIN_FUNC_MAX];
    uint32_t         ref_hz, bus_hz;
    const char      *init, *reset, *boot, *devinfo, *kbd_desc;
    const char      *echo;               /* "NORMAL" or "FALLBACK" */
    uint32_t         fb_reads, fb_data, fb_badcrc;
    const char      *fail_step;          /* the first failure */
    const char      *fail_err;
    bool             done;               /* the verdict is final */
    wsh_err          err;
} spk_sum;

typedef struct spk_run {
    spk_sink    sink;
    void       *sink_ctx;
    void      (*tick)(void *ctx);       /* called about every SPK_TICK_US during the echo; may be NULL */
    void       *tick_ctx;
    char        line[SPK_LINES][SPK_LINE_SIZE];
    unsigned    nline;                  /* lines kept (the last SPK_LINES) */
    unsigned    total;                  /* lines said */
    char        typed[48];              /* decoded text so far */
    char        rep[48];                /* last report, hex */
    unsigned    nreports, nkeys, nraw, nkeylines;
    uint32_t    probe_writes, probe_refused;   /* of the last spk_probe */
    const spk_bus *bus;                 /* set by the session; used by quiesce */
    bool        idle;                   /* quiesce done */
    uint64_t    cs_off_at;              /* time of the last chip-select release (for the inactive time) */
    bool        cs_off_valid;
    bool        kbd_layout;             /* the keyboard descriptor gave a usable layout (kl), at most SPK_KEYS_MAX keys */
    wsh_hid_kbd_layout kl;
    wsh_disc    disc;
    wsh_input   in;
    spk_sum     sum;
} spk_run;

void spk_run_init(spk_run *r, spk_sink sink, void *sink_ctx);

/* What the panel shows now, at most SPK_LINES lines; returns how many. Probe: the lines said. Poll: the pinned block, the last lines
 * said and, while keys are read, the last report and the typed text. The sink still gets every line. */
unsigned spk_screen(const spk_run *r, char out[SPK_LINES][SPK_LINE_SIZE]);

/* One line "SPIKBD: <text>" to the table and the sink. text is plain. */
void spk_say(spk_run *r, const char *text);

/* G1b. Reads only. words_all: the 13 wsh_ctrl_peek words; otherwise the pin levels only (first run). Returns WSH_OK or the first error. */
wsh_err spk_probe(spk_run *r, const spk_hw *hw, bool words_all);

/* G2/G3 over the real libraries. !g2: prints that the rows are unmeasured, touches NOTHING. g2: local usable tables, then spk_session. */
wsh_err spk_poll(spk_run *r, spk_real *real, const spk_hw *hw, bool g2, uint32_t echo_us);

/* The session over a bus: reset pulse, discovery, key echo (echo_us, or Esc), safe idle. Returns the discovery error even when the
 * fallback read keys afterwards. Never loops forever. */
wsh_err spk_session(spk_run *r, const spk_bus *bus, uint32_t echo_us);

/* Chip select inactive on the bus of the last session; idempotent (a second call does nothing). Called at the end and at ExitBootServices. */
void spk_quiesce(spk_run *r);

/* Writes attempted through the guards of a real bus: forwarded + refused (refused ones are a bug of the caller). */
uint32_t spk_real_writes(const spk_real *real, uint32_t *refused);

/* Builds the real bus into *real (local table copies). Returns WSH_E_PARAM for missing windows. */
wsh_err spk_real_open(spk_real *real, const spk_hw *hw, bool usable);

/* ---- key decoding (USB-IF HID 1.11 Appendix B.1 boot keyboard report, HID Usage Tables keyboard page, US layout) ---- */
/* Character of a keyboard usage; 0 for a usage with no printable form. */
char spk_usage_char(uint8_t usage, bool shift);   /* Enter '\n', Tab '\t', Backspace '\b', shifted comma '<' is a plain '<' */
/* New keys of an 8-byte boot report against the previous one: writes up to 6 usages to out, returns how many. prev is updated. */
unsigned spk_new_keys(uint8_t prev[6], const uint8_t *rep, uint32_t len, uint8_t out[6]);

/* Modifier byte and key array of a report with the layout of wsh_hid_kbd_layout_find. Returns false (and writes nothing) when the report
 * is not a keyboard input report of that layout: wrong length, or a Report ID other than the layout's. keys[] is zero filled to
 * SPK_KEYS_MAX. Needs kl->key_count <= SPK_KEYS_MAX. */
bool spk_split_report(const wsh_hid_kbd_layout *kl, const uint8_t *rep, uint32_t len, uint8_t *mods, uint8_t keys[6]);

#endif
