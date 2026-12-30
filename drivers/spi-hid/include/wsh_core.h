/* SPDX-License-Identifier: MIT */
/*
 * SPI HID protocol, sans-I/O (DESIGN-IN-THE-SMALL.md section 2.3).
 *
 * The transport is described by no public specification. The wire facts (packet layout, CRC,
 * flags, device codes, reassembly rule, message framing, boot/status words, timing) are
 * sourced from the facts note [verified: Asahi spi-hid-apple-core.c, facts note 2026-12-14]
 * and live in the table src/core_tables.c; what the note leaves unconfirmed stays
 * [hypothesis] there. The functions read the tables, never literals.
 */
#ifndef WSH_CORE_H
#define WSH_CORE_H

#include "wsh_common.h"
#include "wsh_hid.h"

#define WSH_PKT_SIZE    256u  /* buffer capacity; wsh_wire.pkt_size may be smaller */
#define WSH_IFACE_MAX   3u    /* ours: management, keyboard, trackpad. Linux allows 4 [verified: re/m1-spikbd-compare.md] */
#define WSH_MSG_HDR_MAX 16u   /* capacity; the real size is wsh_wire.msg_hdr_size */
#define WSH_MSG_TRL_MAX 2u    /* capacity of the message CRC; real size wsh_wire.msg_crc_size */
#define WSH_PWR_STEPS   4u    /* capacity of the power-on GPIO sequence */
#define WSH_REQ_MAX     16u   /* capacity of one request in the discovery script */
#define WSH_SCRIPT_MAX  16u   /* rows in a discovery script */
#define WSH_MSG_MAX     (WSH_MSG_HDR_MAX + WSH_DESC_MAX + WSH_MSG_TRL_MAX)

/* ---- wire profile ------------------------------------------------------------------- */

typedef struct wsh_crc16 {
    uint16_t poly, init, xorout;
    bool     refin, refout;
} wsh_crc16;

enum wsh_flag_kind { WSH_FLAG_READ = 0, WSH_FLAG_WRITE, WSH_FLAG_COUNT };
enum wsh_dev_kind {
    WSH_DEV_MGMT = 0, WSH_DEV_KEYBOARD, WSH_DEV_TRACKPAD, WSH_DEV_INFO, WSH_DEV_COUNT
};

/*
 * Margin on every MINIMUM duration of the table below (enable high/low/high, chip select setup/hold/inactive, write-to-status delay).
 * The table values stay the sourced minimum; a driver waits wsh_wait_min_us(value). A clock that runs fast (the bench clock was measured
 * 1.6 % fast, 2026-12-16: a 5 ms low pulse measured 4947 us) would otherwise leave the device less than its minimum. Not applied to
 * timeouts. [hypothesis: 10 % covers the clock error of the bench and of the SoC timers; the 1 us floor covers tiny values; a zero minimum stays zero]
 */
#define WSH_TIMING_MARGIN_PERCENT 10u
#define WSH_TIMING_MARGIN_MIN_US  1u

static inline uint32_t wsh_wait_min_us(uint32_t us)
{
    uint64_t m = ((uint64_t)us * WSH_TIMING_MARGIN_PERCENT + 99u) / 100u;   /* rounded up */

    if (us == 0)
        return 0;                                  /* no minimum, nothing to wait */
    if (m < WSH_TIMING_MARGIN_MIN_US)
        m = WSH_TIMING_MARGIN_MIN_US;
    return (uint32_t)((uint64_t)us + m > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint64_t)us + m);
}

typedef struct wsh_pwr_step {
    uint8_t  level;              /* enable GPIO level */
    uint32_t wait_us;            /* wait after setting it */
} wsh_pwr_step;

typedef struct wsh_timing {
    uint32_t     cmd_timeout_us;  /* a command or get-report must answer within this */
    uint32_t     change_delay_us; /* SPI delay between the write and the status read */
    /* Chip-select timing of the keyboard's SPI node. Shorter values are unreliable: every assertion of CS waits cs_setup_us before the first
     * clock, every release waits cs_hold_us after the last, and CS stays inactive at least cs_inactive_us between two transactions
     * (measured from the last release). [verified: Asahi arch/arm64/boot/dts/apple/t8103-j293.dts, &spi3 hid-transport@0:
     * spi-cs-setup-delay-ns 65000, spi-cs-hold-delay-ns 65000, spi-cs-inactive-delay-ns 250000; its comment: Apple's ADT says 20 us, the
     * HID interface metadata 45 us, "either seems not to be reliable, but adding both works"; facts only] */
    uint32_t     cs_setup_us, cs_hold_us, cs_inactive_us;
    uint32_t     n_pwr;
    wsh_pwr_step pwr[WSH_PWR_STEPS]; /* power-on sequence of the enable GPIO */
} wsh_timing;

typedef struct wsh_wire {
    const char *name;
    uint16_t    pkt_size, data_off, data_size;
    uint16_t    crc_off;                 /* the CRC covers bytes [0, crc_off) */
    uint16_t    flags_off, dev_off;      /* one byte each */
    uint16_t    offset_off, remaining_off, length_off; /* two bytes each */
    bool        big_endian;              /* two-byte fields, CRC included */
    uint8_t     flag[WSH_FLAG_COUNT];
    uint8_t     dev[WSH_DEV_COUNT];
    uint16_t    msg_hdr_size;            /* header at the start of every message */
    uint16_t    msg_len_off;             /* two-byte payload length inside the header */
    uint16_t    msg_crc_size;            /* message CRC after the payload: 0 or 2 */
    uint8_t     msg_input;               /* type0 of an input report (device to host) */
    uint8_t     boot[4];                 /* boot word: the data of a 4-byte boot packet */
    uint8_t     status_ok[4];            /* status clocked in after every write */
    wsh_crc16   crc;                     /* packet CRC and message CRC */
    wsh_timing  timing;
} wsh_wire;

extern const wsh_wire wsh_wire_apple;
/* CRC-16/ARC: the variant of the profile [verified: S4 + S1/S3 seed 0; name = inference]. */
extern const wsh_crc16 wsh_crc_arc;
/* Two other parameter sets, test-only: they prove the code is table-driven. */
extern const wsh_crc16 wsh_crc_asm_b, wsh_crc_asm_c;

uint16_t wsh_crc16_calc(const wsh_crc16 *c, const uint8_t *p, uint32_t len);

/* Internal helpers shared by the core sources: profile byte order, profile sanity check. */
uint16_t wsh_get16(const wsh_wire *w, const uint8_t *p);
void     wsh_put16(const wsh_wire *w, uint8_t *p, uint16_t v);
bool     wsh_wire_ok(const wsh_wire *w);

/* ---- packets ------------------------------------------------------------------------ */

/*
 * `offset` is the position of this fragment inside the message and `remaining` the number of
 * message bytes still to come after it, so a single packet has offset 0 and remaining 0
 * and the whole message is offset + length + remaining bytes
 * [verified: Asahi spi-hid-apple-core.c, facts note 2026-12-14, section 2].
 */
typedef struct wsh_pkt_hdr {
    uint8_t  flags, device;
    uint16_t offset, remaining, length;
} wsh_pkt_hdr;

/*
 * WSH_E_PARAM: null pointer (data may be null when length is 0) or an inconsistent profile.
 * WSH_E_FRAME: unknown flags, length over the data area, offset + length + remaining over
 * 0xFFFF, or an empty fragment of an unfinished message. `out` is written only on WSH_OK.
 */
wsh_err wsh_pkt_encode(const wsh_wire *w, const wsh_pkt_hdr *h, const uint8_t *data,
                       uint8_t out[WSH_PKT_SIZE]);
/*
 * Checks the CRC first (WSH_E_CRC), then the header (WSH_E_FRAME). On WSH_OK `*data` points
 * inside `in`. `h` and `data` are written only on WSH_OK.
 */
wsh_err wsh_pkt_decode(const wsh_wire *w, const uint8_t in[WSH_PKT_SIZE], wsh_pkt_hdr *h,
                       const uint8_t **data);

/* ---- messages ----------------------------------------------------------------------- */

/* The 8-byte header [verified: S1; field names of S1 are its own placeholders]. */
typedef struct wsh_msg_hdr {
    uint8_t  type0, type1, type2; /* unknown0, unknown1, unknown2 */
    uint8_t  id;                  /* message counter, wraps at 255 */
    uint16_t rsplen;              /* response length hint */
    uint16_t length;              /* payload length; the message is at least length + 10 bytes */
} wsh_msg_hdr;

/*
 * Header, payload, then the message CRC over both. WSH_E_PARAM: null pointer, `cap` too small
 * or an unusable profile; WSH_E_FRAME: payload does not fit 16 bits. `*total` = bytes written.
 */
wsh_err wsh_msg_build(const wsh_wire *w, const wsh_msg_hdr *h, const uint8_t *payload,
                      uint8_t *out, uint32_t cap, uint32_t *total);
/*
 * Checks a reassembled message of `total` bytes: WSH_E_FRAME when header + length + CRC size
 * is over `total` (a longer message is accepted, as in the source), WSH_E_CRC when the message
 * CRC fails. The CRC is the last two bytes of the message and covers every byte before them,
 * so a message longer than length + 10 carries its CRC after the padding. Length 0 parses; it
 * is the caller's rule that a message without payload is nothing to process. On WSH_OK
 * `*payload` points inside `msg` and the payload is h->length bytes.
 */
wsh_err wsh_msg_parse(const wsh_wire *w, const uint8_t *msg, uint32_t total, wsh_msg_hdr *h,
                      const uint8_t **payload);

/* ---- reassembly --------------------------------------------------------------------- */

typedef struct wsh_msg {
    uint8_t *buf;               /* caller's storage */
    uint32_t cap;
    uint32_t got, total;        /* after complete: total is the message length */
    uint8_t  flags, device;
    bool     active;            /* a message is partly received */
} wsh_msg;

wsh_err wsh_msg_init(wsh_msg *m, uint8_t *buf, uint32_t cap);
/*
 * The first fragment (offset 0, also while a message is unfinished: that one is dropped)
 * fixes total = length + remaining. WSH_E_FRAME: message larger than the
 * buffer or than 0xFFFF, or a fragment that makes no progress. WSH_E_PROTO: first fragment
 * with offset over 0, repeated or out-of-order fragment, or flags/device/total changed.
 * Every error drops the partial message.
 */
wsh_err wsh_msg_feed(wsh_msg *m, const wsh_pkt_hdr *h, const uint8_t *data, bool *complete);

/* ---- input reports ------------------------------------------------------------------ */

/*
 * The HID input report inside a complete message from the keyboard, after discovery
 * [verified: Asahi spihid_process_message + spihid_process_input_report: packet flag 0x20,
 * message type0 0x10, a payload of at least one byte, the payload is the HID report].
 * `pkt_flags` and `pkt_device` are those of the packet(s) that carried the message.
 * WSH_OK: `*rep` points inside `msg`, `*len` > 0 bytes, both bounds-checked against `total`.
 * WSH_E_UNSUPPORTED: not a keyboard input report (another flag, device or type0, a status
 * message, or no payload) - a caller ignores it. WSH_E_FRAME / WSH_E_CRC: the message is
 * malformed (see wsh_msg_parse). WSH_E_PARAM: null pointer. On every error `*rep` is NULL and
 * `*len` 0 (once the pointers are known to be usable).
 */
wsh_err wsh_input_report(const wsh_wire *w, uint8_t pkt_flags, uint8_t pkt_device,
                         const uint8_t *msg, uint32_t total, const uint8_t **rep, uint32_t *len);

/* Caller-owned pump state: reassembly of one device's message that spans several packets. */
typedef struct wsh_input {
    wsh_msg msg;
    uint8_t dev;                /* enum wsh_dev_kind served by this instance */
    uint8_t buf[WSH_MSG_MAX];
} wsh_input;

/* The keyboard pump. */
wsh_err wsh_input_init(wsh_input *in);
/* A pump for `dev`: WSH_DEV_KEYBOARD or WSH_DEV_TRACKPAD, anything else is WSH_E_PARAM. One instance per device. */
wsh_err wsh_input_init_dev(wsh_input *in, enum wsh_dev_kind dev);
/*
 * One received packet in, at most one report of the instance's device out. WSH_OK with `*rep` NULL: nothing
 * to deliver (another device, a reply, a status or boot packet, a fragment that is not the
 * last). WSH_OK with `*rep` set: a report of `*len` bytes inside `pkt` or `in->buf`, valid
 * until the next call. Errors: WSH_E_CRC / WSH_E_FRAME (packet or message), WSH_E_PROTO
 * (reassembly; the partial message is dropped), WSH_E_PARAM; the pump stays usable.
 * Only fragments of the instance's device are reassembled; packets of any other device are
 * ignored and never touch a partial message.
 */
wsh_err wsh_input_feed(wsh_input *in, const wsh_wire *w, const uint8_t pkt[WSH_PKT_SIZE],
                       const uint8_t **rep, uint32_t *len);

/* ---- discovery ---------------------------------------------------------------------- */

#define WSH_ROW_SEND      0x01u   /* send the request */
#define WSH_ROW_RECV      0x02u   /* wait for the ready line and read one message */
#define WSH_ROW_PER_IFACE 0x04u   /* run the row once per interface */
#define WSH_ROW_BOOT      0x08u   /* the read is the boot packet (length 4, the boot word), RECV only */
#define WSH_ROW_IFACE_T2  0x10u   /* the interface number goes into the request's type2 byte */
#define WSH_ROW_OPTIONAL  0x20u   /* no answer or a bad answer is recorded and the script goes on (see must_iface) */
#define WSH_IFACE_NONE    0xffu   /* iface_off: the request carries no interface number */
/* A row waits at most its time limit, whatever arrives. Packets that are not the awaited reply (bad CRC, blank, input reports,
 * late replies) are dropped; re-reads are spaced by WSH_DISC_REREAD_US. SKIP_MAX is only the backstop for a clock that does
 * not advance. Design values, not wire facts. */
#define WSH_DISC_SKIP_MAX  4096u
#define WSH_DISC_REREAD_US 1000u
#define WSH_LOST_MAX       8u     /* optional steps recorded as lost */
/*
 * Sending a request again (wsh_disc_resend; off unless the caller asks, so a row then behaves as the table says). Each copy
 * but the last waits WSH_DISC_ATTEMPT_US for the reply: 25 times the 10 ms of the slow device of the bench. The last copy of
 * a row whose answer is used waits the row's whole limit, so a slow device is tolerated as before. 2 is what a driver asks
 * for: one bad reply is what was seen, the second is margin, and the time of a mute device stays small.
 */
#define WSH_DISC_ATTEMPT_US 250000u
#define WSH_DISC_RESENDS    2u

enum wsh_take { WSH_TAKE_NONE = 0, WSH_TAKE_IFACE_COUNT, WSH_TAKE_DESCRIPTOR };

typedef struct wsh_disc_row {
    const char *name;            /* printed on failure */
    uint8_t     opts;            /* WSH_ROW_* */
    uint8_t     dev;             /* enum wsh_dev_kind */
    uint8_t     tx_flag, rx_flag;/* enum wsh_flag_kind */
    uint8_t     take;            /* enum wsh_take */
    uint8_t     take_off;        /* IFACE_COUNT: offset of the LE16 device count in the payload */
    uint8_t     take_len;        /* IFACE_COUNT: shortest payload that is read at all */
    uint8_t     take_min;        /* IFACE_COUNT: fewest devices accepted (more are clamped) */
    uint8_t     iface_first;     /* PER_IFACE: the first interface the row runs for */
    uint8_t     iface_off;       /* byte of req that receives the interface number */
    uint8_t     msg[3];          /* header type0..type2 of the request message */
    uint16_t    rsplen;          /* header rsplen of the request message */
    uint8_t     req_len;         /* payload bytes of the request message */
    uint8_t     req[WSH_REQ_MAX];
    uint32_t    timeout_us;      /* limit of the whole row (per interface); 0 = the profile's command timeout */
    uint8_t     must_iface;      /* OPTIONAL and PER_IFACE: still mandatory for this interface; WSH_IFACE_NONE none */
} wsh_disc_row;

typedef struct wsh_disc_script {
    const char         *name;
    uint32_t            n;
    const wsh_disc_row *rows;
} wsh_disc_script;

extern const wsh_disc_script wsh_disc_script_m1;

typedef struct wsh_disc_iface {
    uint32_t        desc_len;
    wsh_hid_summary summary;
    uint8_t         desc[WSH_DESC_MAX];
} wsh_disc_iface;

typedef struct wsh_disc_lost {   /* an optional step that gave nothing usable */
    const char *name;            /* row name */
    uint32_t    iface;
    wsh_err     err;
} wsh_disc_lost;

typedef struct wsh_disc_result {
    uint32_t       n_iface;
    uint32_t       status_bad;  /* writes whose status word was not status_ok (a warning only) */
    uint32_t       bad_crc;     /* packets dropped for their CRC */
    uint32_t       dropped;     /* every packet dropped while waiting, the bad CRC ones included */
    uint32_t       n_lost;
    uint32_t       resent;      /* requests sent again */
    uint32_t       no_boot;     /* 1: went on without a good boot packet (wsh_disc_resend only) */
    wsh_disc_lost  lost[WSH_LOST_MAX];
    wsh_disc_iface iface[WSH_IFACE_MAX];
} wsh_disc_result;

enum wsh_ev_type {
    WSH_EV_START = 0,   /* (re)start from the first row */
    WSH_EV_SENT,        /* the packet of SEND_PACKET has been clocked out */
    WSH_EV_READY_SEEN,
    WSH_EV_PACKET_RX,   /* pkt: WSH_PKT_SIZE raw bytes */
    WSH_EV_TIMEOUT,
};

typedef struct wsh_event {
    enum wsh_ev_type type;
    const uint8_t   *pkt;     /* PACKET_RX: action.rx_len bytes at least */
    const uint8_t   *status;  /* SENT: the 4 status bytes clocked in after the write, or NULL */
    uint64_t         now_us;  /* every event: the caller's clock; a clock that stays put leaves only WSH_DISC_SKIP_MAX */
} wsh_event;

enum wsh_act_type {
    WSH_ACT_SEND_PACKET = 0, /* send pkt (4 status bytes follow in the same transaction), then SENT */
    WSH_ACT_WAIT_READY,      /* report READY_SEEN, or TIMEOUT after timeout_us */
    WSH_ACT_READ_PACKET,     /* clock one packet in, report PACKET_RX */
    WSH_ACT_DONE,            /* result is valid until the next START */
    WSH_ACT_FAIL,            /* err, at row `step`; only START leaves this state */
};

typedef struct wsh_action {
    enum wsh_act_type      type;
    wsh_err                err;
    const char            *step;       /* row name, or "idle"/"done" */
    uint32_t               iface;
    uint32_t               timeout_us; /* WAIT_READY: what is left of the row's limit */
    uint32_t               pause_us;   /* WAIT_READY: stall this long first (a re-read after a dropped packet) */
    uint32_t               status_len; /* SEND_PACKET: status bytes clocked in after the write */
    uint32_t               rx_len;     /* READ_PACKET: bytes to clock in (a whole packet) */
    const wsh_disc_result *result;     /* DONE */
    uint8_t                pkt[WSH_PKT_SIZE]; /* SEND_PACKET */
} wsh_action;

/* Caller-owned storage; the fields are private to the library. */
typedef struct wsh_disc {
    const wsh_wire        *w;
    const wsh_disc_script *s;
    uint32_t               phase, row, iface;
    uint32_t               resends, attempt; /* copies allowed after the first; copies sent so far for this request, less one */
    wsh_msg                msg;
    uint8_t                id;           /* message counter of the next request */
    uint8_t                exp[3];       /* type bytes the awaited reply must carry */
    bool                   match;        /* exp is valid (the row sent a request) */
    uint32_t               skips;        /* packets dropped in this row, at most WSH_DISC_SKIP_MAX */
    uint64_t               now, t_wait;  /* time of the last event; start of this row's wait */
    bool                   t_set;
    wsh_disc_result        res;
    uint8_t                buf[WSH_MSG_MAX];
} wsh_disc;

/* WSH_E_PARAM: null pointer or a profile/script the engine cannot run. */
wsh_err wsh_disc_init(wsh_disc *d, const wsh_wire *w, const wsh_disc_script *s);
/*
 * After wsh_disc_init: a request whose reply does not come in time, or comes damaged (packet or message CRC, lengths,
 * missing fragment), is sent again up to `resends` times before the row fails or is lost. Only requests of the script are

 * repeated; the boot row sends nothing. With resends the boot packet is also not required: a packet with a bad checksum
 * during that row (the device is alive), or the row's time limit (the packet may be lost; the first request shows whether
 * the device is there), goes on to the first request, and result.no_boot is set. A boot packet that arrives later is not a
 * reply (its flag is that of input) and is dropped. A late reply to an earlier copy is the same reply and is taken; one that
 * arrives in a later row carries other type bytes and is dropped. No-op for a null pointer.
 */
void wsh_disc_resend(wsh_disc *d, uint32_t resends);
/*
 * Takes one event, fills one action. Returns WSH_OK, or the error of a FAIL action.
 * WSH_E_PARAM (null pointer, PACKET_RX without pkt) leaves state and `out` untouched.
 * No restart inside: the caller decides whether to START again.
 */
wsh_err wsh_disc_step(wsh_disc *d, const wsh_event *ev, wsh_action *out);

#endif
