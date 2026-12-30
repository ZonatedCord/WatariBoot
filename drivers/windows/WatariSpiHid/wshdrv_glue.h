/* SPDX-License-Identifier: MIT */
/*
 * Portable glue of WatariSpiHid.sys: everything the Windows driver does that is not a Windows call.
 * No WDK header is included here, so the host build can compile and test it (Makefile in this folder).
 * Design: docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md section 2.6 and ARCHITECTURE.md 5.2.
 * The libraries in drivers/spi-hid are not edited: this file only calls them.
 */
#ifndef WSHDRV_GLUE_H
#define WSHDRV_GLUE_H

#include <stddef.h>

#include "wsh_common.h"
#include "wsh_core.h"
#include "wsh_ctrl.h"
#include "wsh_hid.h"
#include "wsh_pin.h"

/* ---- the _DSD properties of the ACPI node (ARCHITECTURE.md section 6, DESIGN-IN-THE-SMALL.md 2.7) ---- */
#define WSHDRV_STR_MAX 16u

typedef struct wshdrv_props {
    char     mode[WSHDRV_STR_MAX];     /* wsh,mode: "probe" | "poll" | "irq" (driver-defined, see README) */
    char     regmap[WSHDRV_STR_MAX];   /* wsh,regmap */
    uint32_t enable_pin, ready_pin;    /* wsh,enable-pin, wsh,ready-pin */
    uint32_t layout;                   /* wsh,layout (kept, not used in poll mode) */
    uint32_t ref_clk_hz;               /* wsh,ref-clk-hz [hypothesis H-2: the SSDT must supply it] */
    uint32_t bus_hz;                   /* wsh,bus-hz, optional, default WSHDRV_BUS_HZ_DEFAULT */
    uint32_t enable_res, ready_res;    /* wsh,enable-res, wsh,ready-res: index of the memory resource that holds the pin
                                          (default 1 and 2; swaps the roles without a rebuild if G1 shows H-5) */
    uint32_t seen;                     /* bit mask of WSHDRV_P_* set so far */
} wshdrv_props;

enum {
    WSHDRV_P_MODE = 1u << 0, WSHDRV_P_REGMAP = 1u << 1, WSHDRV_P_EN_PIN = 1u << 2, WSHDRV_P_RDY_PIN = 1u << 3,
    WSHDRV_P_LAYOUT = 1u << 4, WSHDRV_P_REF_CLK = 1u << 5, WSHDRV_P_BUS = 1u << 6, WSHDRV_P_EN_RES = 1u << 7,
    WSHDRV_P_RDY_RES = 1u << 8,
    /* a node without these is refused (fail closed); layout, bus-hz and the two res indexes are optional */
    WSHDRV_P_REQUIRED = WSHDRV_P_MODE | WSHDRV_P_REGMAP | WSHDRV_P_EN_PIN | WSHDRV_P_RDY_PIN | WSHDRV_P_REF_CLK
};

#define WSHDRV_BUS_HZ_DEFAULT 8000000u    /* [hypothesis H-2: about 8 MHz] */
#define WSHDRV_RES_ENABLE_DEFAULT 1u      /* memory resource order: 0 spi3, 1 pinctrl_ap, 2 pinctrl_nub (ARCHITECTURE 4) */
#define WSHDRV_RES_READY_DEFAULT  2u

void wshdrv_props_init(wshdrv_props *p);

/*
 * Store one property read from the _DSD. `str` is a NUL-terminated string value or NULL when the value is the
 * integer `num`. Returns 1 when stored, 0 for a name that is not ours (the caller ignores it), -1 for a name of ours with
 * a bad value (wrong type, string of WSHDRV_STR_MAX characters or more, integer over 32 bits): the WSHDRV_P_* bit stays
 * clear, so a required property with a bad value leaves the node refused as incomplete.
 */
int wshdrv_props_set(wshdrv_props *p, const char *name, const char *str, uint64_t num);

/* ---- driver-level verdicts, mapped to NTSTATUS by Driver.c ---- */
typedef enum wshdrv_verdict {
    WSHDRV_OK = 0,
    WSHDRV_E_PROPS,        /* _DSD incomplete or malformed -> STATUS_DEVICE_CONFIGURATION_ERROR */
    WSHDRV_E_MODE_OFF,     /* mode off/unknown -> STATUS_NOT_SUPPORTED */
    WSHDRV_E_MODE_PROBE,   /* probe is read-only; this driver drives the device -> STATUS_NOT_SUPPORTED */
    WSHDRV_E_MODE_IRQ,     /* irq is G5, not implemented -> STATUS_NOT_SUPPORTED */
    WSHDRV_E_REGMAP_NAME,  /* unknown register map name -> STATUS_DEVICE_CONFIGURATION_ERROR */
    WSHDRV_E_NOKBD,        /* discovery ok but no keyboard interface -> STATUS_DEVICE_NOT_READY */
    WSHDRV_E_PINS          /* pin or pin-controller role other than the measured ones -> STATUS_DEVICE_CONFIGURATION_ERROR */
} wshdrv_verdict;

const char *wshdrv_verdict_str(wshdrv_verdict v);  /* panel string, printed as "SPIKBD: <string>" */

/* Parse the mode string; returns WSH_MODE_OFF for anything unknown and sets *known = false. */
enum wsh_mode wshdrv_mode_parse(const char *s, bool *known);

/*
 * The mode gate. Only `poll` lets the driver start: probe is the read-only mode of the layer (this driver writes), irq is
 * G5 (later). Called before any resource is mapped. Missing mode property -> WSHDRV_E_PROPS.
 */
wshdrv_verdict wshdrv_check_props(const wshdrv_props *p, enum wsh_mode *mode_out);

/*
 * The pins the v1 tables were measured with on the j293 (G2, 2026-12-27): enable on pin 195 of pinctrl_ap (memory
 * resource 1), ready on pin 13 of pinctrl_nub (resource 2). The tables are usable for these only; check_props refuses others.
 */
#define WSHDRV_PIN_ENABLE 195u
#define WSHDRV_PIN_READY  13u

/*
 * The function select of the SPI3 pins, read only, in the window that holds them (pinctrl_ap). WSH_OK only when every
 * one is as the pin table says; WSH_E_UNSUPPORTED when one is not. Call before the first register write.
 */
wsh_err wshdrv_check_pinfunc(const wsh_io *io, const wsh_pinmap *pm);

/*
 * Length of `desc` up to and including the End Collection of its first top-level collection, 0 when there is none. The
 * HID child gets only the keyboard collection: further collections (consumer, vendor) are not wanted for the first test.
 */
uint32_t wshdrv_first_collection_len(const uint8_t *desc, uint32_t len);

/* The regmap table by the name of `wsh,regmap`; NULL for an unknown name. */
const wsh_regmap *wshdrv_regmap_by_name(const char *name);

/* ---- library error -> what the driver reports ---- */
typedef enum wshdrv_nt {
    WSHDRV_NT_SUCCESS = 0,
    WSHDRV_NT_INVALID_PARAMETER,
    WSHDRV_NT_CONFIG_ERROR,       /* STATUS_DEVICE_CONFIGURATION_ERROR */
    WSHDRV_NT_IO_TIMEOUT,         /* STATUS_IO_TIMEOUT */
    WSHDRV_NT_DATA_ERROR,         /* STATUS_DEVICE_DATA_ERROR */
    WSHDRV_NT_CRC_ERROR,          /* STATUS_CRC_ERROR */
    WSHDRV_NT_PROTOCOL_ERROR,     /* STATUS_DEVICE_PROTOCOL_ERROR */
    WSHDRV_NT_NOT_SUPPORTED,      /* STATUS_NOT_SUPPORTED */
    WSHDRV_NT_NOT_READY           /* STATUS_DEVICE_NOT_READY */
} wshdrv_nt;

wshdrv_nt wshdrv_nt_of(wsh_err e);

/* ---- platform side: what the glue needs from the host OS (Io.c in the driver, a fake in the test) ---- */
typedef struct wshdrv_ops {
    void *ctx;
    wsh_err  (*enable)(void *ctx, bool level);             /* the enable pin through spihid-pin */
    wsh_err  (*ready_level)(void *ctx, bool *level);       /* the ready pin level through spihid-pin */
    wsh_err  (*cs)(void *ctx, bool active);                /* spihid-ctrl */
    wsh_err  (*xfer)(void *ctx, const uint8_t *tx, uint8_t *rx, uint32_t len, uint32_t timeout_us);
    uint64_t (*now_us)(void *ctx);
    void     (*stall_us)(void *ctx, uint32_t us);          /* may sleep for long waits (passive level only) */
} wshdrv_ops;

typedef struct wshdrv_link {
    const wshdrv_ops *ops;
    const wsh_wire   *w;
    bool              ready_active_low;   /* [hypothesis H-6: the ready line is level-low active] */
    bool              cs_released;        /* a release has happened: cs_release_us is valid */
    uint64_t          cs_release_us;
    uint32_t          bus_errors;         /* counters for the debug print */
    uint32_t          idle_polls;
} wshdrv_link;

wsh_err wshdrv_link_init(wshdrv_link *l, const wshdrv_ops *ops, const wsh_wire *w, bool ready_active_low);

/* Power-on sequence of the enable pin: the table rows of wsh_wire.timing.pwr, each wait with the minimum margin. */
wsh_err wshdrv_reset_pulse(wshdrv_link *l);

/* One whole packet out (and the status word in), one whole packet in; chip select timing from the table. */
wsh_err wshdrv_send_packet(wshdrv_link *l, const uint8_t pkt[WSH_PKT_SIZE], uint8_t *status, uint32_t status_len);
wsh_err wshdrv_recv_packet(wshdrv_link *l, uint8_t pkt[WSH_PKT_SIZE]);

/* Wait until the ready line is asserted; WSH_E_TIMEOUT after timeout_us. */
wsh_err wshdrv_wait_ready(wshdrv_link *l, uint32_t timeout_us, bool *seen);

/*
 * Run wsh_disc from START to DONE. On WSH_OK `*res` is valid until the next call. On error `*step` is the row name
 * ("idle" when the failure was before any row). A request without a usable reply is sent again (wsh_disc_resend,
 * WSH_DISC_RESENDS) with the device still powered; the whole discovery is not restarted: a failed one fails D0 entry.
 * A damaged or missing boot
 * packet does not stop it. Longest run with the m1 script, from the waits: about 8 s; a dead device fails after 2.5 s.
 */
wsh_err wshdrv_discover(wshdrv_link *l, wsh_disc *d, const wsh_disc_script *s,
                        const wsh_disc_result **res, const char **step);

/*
 * The first keyboard interface of a discovery result: its index in res->iface, or -1. A keyboard is an interface
 * whose first top-level collection is Generic Desktop / Keyboard; its descriptor was already checked by discovery
 * (wsh_hid_desc_check) and is checked again by the caller before VhfCreate.
 */
int wshdrv_find_keyboard(const wsh_disc_result *res);

/*
 * The trackpad: the interface whose number is the trackpad's device code, with a descriptor that passed discovery and
 * whose first top-level collection is Generic Desktop / Mouse; -1 otherwise. The summary does not say whether X and Y
 * are relative, so that is not checked [hypothesis: before multitouch is enabled they are].
 */
int wshdrv_find_pointer(const wsh_disc_result *res);

/*
 * One poll step: ready line, one packet, the pump. *got is true when a packet was clocked in. rep and len are set when a
 * keyboard input report is ready (valid until the next call). A bus error counts and is returned; the caller keeps polling.
 */
wsh_err wshdrv_poll_step(wshdrv_link *l, wsh_input *in, bool *got, const uint8_t **rep, uint32_t *len);

/*
 * The report as VHF takes it: unchanged, and refused when it is longer than the descriptor's largest input report
 * (plus the Report ID byte). `id` is the Report ID the packet carries (0 without Report IDs).
 */
wsh_err wshdrv_frame_report(const wsh_hid_summary *s, const uint8_t *rep, uint32_t len,
                            uint8_t *out, uint32_t cap, uint32_t *out_len, uint8_t *report_id);

/*
 * The poll tick: the burst of poll steps, what goes to the HID host, and what happens when something is lost.
 * Two sinks, the keyboard and the optional pointer (trackpad), each with its own release bookkeeping, frame check, counters
 * and submit callback. A bus or packet error loses a packet of unknown device: both release. What goes wrong with a
 * packet that is known to be the pointer's stays with the pointer: no error count, no backoff, no keyboard release.
 * Keyboard reports carry the whole key state [verified: HID 1.11, array items], so:
 *  - after anything that may have lost a report (bus or packet error, report dropped, submit refused) an all-keys-released
 *    report is sent for every Report ID given to the host so far, and retried every tick until the host takes it;
 *  - until then no key report is passed on; the first one read afterwards is passed, and resynchronises the state.
 * A mouse report that is all zero (but its ID) is "no button, no movement", so the same release serves the pointer.
 * A failing bus: after WSHDRV_FAIL_FREE consecutive failed ticks' errors, ticks are skipped (1, 2, 4 .. WSHDRV_SKIP_MAX).
 * The poll never gives up: a fault can end (a stuck ready line did, on the bench), so it retries at the longest pause for as
 * long as the device runs. A good packet clears the count at once. So do WSHDRV_IDLE_CLEAR polled ticks in a row with the
 * line idle and no error: the fault is over and nothing is waiting, so a single bad packet later must not cost the longest
 * pause. One idle tick is not enough, or a flapping line would never back off.
 */
#define WSHDRV_XFER_TIMEOUT_US 20000u  /* one 256-byte transfer (about 0.3 ms at 8 MHz); bounds the busy wait of a failing bus */
/*
 * Packets taken in one tick. A moving trackpad sends about 125 reports per second or more [hypothesis], and the 8 ms tick may
 * be rounded up to 15.6 ms: 2 to 3 packets per tick plus the keyboard. 8 leaves room to drain a backlog, so a key report
 * does not queue behind pointer reports; worst case about 6 ms of work per tick at 8 MHz [hypothesis]. Bad packets keep the
 * old bound per tick, so that noise costs no more time than before.
 */
#define WSHDRV_POLL_BURST      8u
#define WSHDRV_BAD_BURST       4u
#define WSHDRV_FAIL_FREE       3u
/*
 * The longest pause, in ticks: about 256 ms at 8 ms per tick, 0.5 s if the tick is rounded to 15.6 ms. It is the longest a key
 * waits once the fault ends. A failing attempt busy-waits at most WSHDRV_XFER_TIMEOUT_US, so a fault that never ends costs
 * under 8 % of one core [hypothesis: computed, not measured].
 */
#define WSHDRV_SKIP_MAX        32u
#define WSHDRV_IDLE_CLEAR      4u
#define WSHDRV_REL_IDS         4u

typedef wsh_err (*wshdrv_submit_fn)(void *ctx, uint8_t *buf, uint32_t len, uint8_t report_id);

typedef struct wshdrv_sink {
    struct { uint32_t len; uint8_t id; bool due; } sent[WSHDRV_REL_IDS];  /* len 0: slot free */
    uint32_t submitted, submit_failed, dropped, discarded;
    uint32_t bad_msg;                  /* pointer only: messages the pump refused */
    uint32_t ignored;                  /* pointer only: reports with an ID the child's descriptor does not declare */
} wshdrv_sink;

typedef struct wshdrv_poll {
    wshdrv_sink kbd, ptr;
    /* the pointer, all NULL when there is none (wshdrv_poll_pointer) */
    wsh_input             *ptr_in;
    const wsh_hid_summary *ptr_summary;
    wshdrv_submit_fn       ptr_submit;
    void                  *ptr_ctx;
    uint32_t fails, skip;              /* fails saturates at UINT32_MAX */
    uint32_t idle;                     /* polled ticks in a row with an idle line, while fails is not 0 */
    wsh_err  last_error;
    uint8_t  release[WSH_MSG_MAX];
} wshdrv_poll;

void wshdrv_poll_init(wshdrv_poll *p);

/*
 * Attach the pointer sink after wshdrv_poll_init; `in` was set up for WSH_DEV_TRACKPAD and outlives the poll state. A NULL
 * argument other than `ctx` detaches it: trackpad packets are then ignored.
 */
void wshdrv_poll_pointer(wshdrv_poll *p, wsh_input *in, const wsh_hid_summary *s, wshdrv_submit_fn submit, void *ctx);

/* One tick. `frame` is the caller's buffer for one report. false only for a NULL argument. */
bool wshdrv_poll_tick(wshdrv_poll *p, wshdrv_link *l, wsh_input *in, const wsh_hid_summary *s,
                      uint8_t *frame, uint32_t cap, wshdrv_submit_fn submit, void *ctx);

/* All keys released now, and the pointer's buttons when one is attached (D0 exit). `submit` is the keyboard's. */
void wshdrv_poll_release(wshdrv_poll *p, wshdrv_submit_fn submit, void *ctx);

#endif
