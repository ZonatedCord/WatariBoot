/* SPDX-License-Identifier: MIT */
/*
 * SPI HID protocol, sans-I/O (DESIGN-IN-THE-SMALL.md section 2.3).
 *
 * The transport is described by no public specification. Every wire and device fact used
 * here is [hypothesis] H-3 or H-4 of DESIGN-STATUS.md and lives in a table marked ASM
 * (src/core_tables.c); the functions read the tables, never literals.
 */
#ifndef WSH_CORE_H
#define WSH_CORE_H

#include "wsh_common.h"
#include "wsh_hid.h"

#define WSH_PKT_SIZE    256u  /* ASM H-3: buffer capacity; wsh_wire.pkt_size may be smaller */
#define WSH_IFACE_MAX   3u    /* ASM H-4 */
#define WSH_MSG_HDR_MAX 16u   /* capacity; the real size is wsh_wire.msg_hdr_size */
#define WSH_REQ_MAX     16u   /* capacity of one request in the discovery script */
#define WSH_SCRIPT_MAX  16u   /* rows in a discovery script */
#define WSH_MSG_MAX     (WSH_MSG_HDR_MAX + WSH_DESC_MAX)

/* ---- wire profile ------------------------------------------------------------------- */

typedef struct wsh_crc16 {
    uint16_t poly, init, xorout;
    bool     refin, refout;
} wsh_crc16;

enum wsh_flag_kind { WSH_FLAG_READ = 0, WSH_FLAG_WRITE, WSH_FLAG_COUNT };
enum wsh_dev_kind {
    WSH_DEV_MGMT = 0, WSH_DEV_KEYBOARD, WSH_DEV_TRACKPAD, WSH_DEV_INFO, WSH_DEV_COUNT
};

typedef struct wsh_wire {
    const char *name;
    uint16_t    pkt_size, data_off, data_size;
    uint16_t    crc_off;                 /* the CRC covers bytes [0, crc_off) */
    uint16_t    flags_off, dev_off;      /* one byte each */
    uint16_t    offset_off, remaining_off, length_off; /* two bytes each */
    bool        big_endian;              /* two-byte fields, CRC included */
    uint8_t     flag[WSH_FLAG_COUNT];
    uint8_t     dev[WSH_DEV_COUNT];
    uint16_t    msg_hdr_size;            /* opaque header at the start of every message */
    wsh_crc16   crc;
} wsh_wire;

extern const wsh_wire wsh_wire_asm;
/* The three CRC variants of the bench (TEST-STRATEGY S6); wsh_wire_asm uses variant A. */
extern const wsh_crc16 wsh_crc_asm_a, wsh_crc_asm_b, wsh_crc_asm_c;

uint16_t wsh_crc16_calc(const wsh_crc16 *c, const uint8_t *p, uint32_t len);

/* ---- packets ------------------------------------------------------------------------ */

/*
 * `remaining` follows the rule of TEST-STRATEGY 4.1: offset + length <= remaining, so it is
 * the declared size of the whole message and is the same in every fragment (ASM H-3).
 */
typedef struct wsh_pkt_hdr {
    uint8_t  flags, device;
    uint16_t offset, remaining, length;
} wsh_pkt_hdr;

/*
 * WSH_E_PARAM: null pointer (data may be null when length is 0) or an inconsistent profile.
 * WSH_E_FRAME: unknown flags, length over the data area, offset + length over remaining, or
 * an empty fragment of an unfinished message. `out` is written only on WSH_OK.
 */
wsh_err wsh_pkt_encode(const wsh_wire *w, const wsh_pkt_hdr *h, const uint8_t *data,
                       uint8_t out[WSH_PKT_SIZE]);
/*
 * Checks the CRC first (WSH_E_CRC), then the header (WSH_E_FRAME). On WSH_OK `*data` points
 * inside `in`. `h` and `data` are written only on WSH_OK.
 */
wsh_err wsh_pkt_decode(const wsh_wire *w, const uint8_t in[WSH_PKT_SIZE], wsh_pkt_hdr *h,
                       const uint8_t **data);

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
 * WSH_E_FRAME: message larger than the buffer, or offset + length over the total.
 * WSH_E_PROTO: repeated or out-of-order fragment, or flags/device/total changed.
 * Every error drops the partial message.
 */
wsh_err wsh_msg_feed(wsh_msg *m, const wsh_pkt_hdr *h, const uint8_t *data, bool *complete);

/* ---- discovery ---------------------------------------------------------------------- */

#define WSH_ROW_SEND      0x01u   /* send the request */
#define WSH_ROW_RECV      0x02u   /* wait for the ready line and read one message */
#define WSH_ROW_PER_IFACE 0x04u   /* run the row once per interface */
#define WSH_IFACE_NONE    0xffu   /* iface_off: the request carries no interface number */

enum wsh_take { WSH_TAKE_NONE = 0, WSH_TAKE_IFACE_COUNT, WSH_TAKE_DESCRIPTOR };

typedef struct wsh_disc_row {
    const char *name;            /* printed on failure */
    uint8_t     opts;            /* WSH_ROW_* */
    uint8_t     dev;             /* enum wsh_dev_kind */
    uint8_t     tx_flag, rx_flag;/* enum wsh_flag_kind */
    uint8_t     take;            /* enum wsh_take */
    uint8_t     take_off;        /* IFACE_COUNT: byte offset after the message header */
    uint8_t     iface_off;       /* byte of req that receives the interface number */
    uint8_t     req_len;
    uint8_t     req[WSH_REQ_MAX];
    uint32_t    timeout_us;
} wsh_disc_row;

typedef struct wsh_disc_script {
    const char         *name;
    uint32_t            n;
    const wsh_disc_row *rows;
} wsh_disc_script;

extern const wsh_disc_script wsh_disc_script_asm;

typedef struct wsh_disc_iface {
    uint32_t        desc_len;
    wsh_hid_summary summary;
    uint8_t         desc[WSH_DESC_MAX];
} wsh_disc_iface;

typedef struct wsh_disc_result {
    uint32_t       n_iface;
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
    const uint8_t   *pkt;
} wsh_event;

enum wsh_act_type {
    WSH_ACT_SEND_PACKET = 0, /* send pkt, then report SENT */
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
    uint32_t               timeout_us; /* WAIT_READY */
    const wsh_disc_result *result;     /* DONE */
    uint8_t                pkt[WSH_PKT_SIZE]; /* SEND_PACKET */
} wsh_action;

/* Caller-owned storage; the fields are private to the library. */
typedef struct wsh_disc {
    const wsh_wire        *w;
    const wsh_disc_script *s;
    uint32_t               phase, row, iface;
    wsh_msg                msg;
    wsh_disc_result        res;
    uint8_t                buf[WSH_MSG_MAX];
} wsh_disc;

/* WSH_E_PARAM: null pointer or a profile/script the engine cannot run. */
wsh_err wsh_disc_init(wsh_disc *d, const wsh_wire *w, const wsh_disc_script *s);
/*
 * Takes one event, fills one action. Returns WSH_OK, or the error of a FAIL action.
 * WSH_E_PARAM (null pointer, PACKET_RX without pkt) leaves state and `out` untouched.
 * No retry inside: the caller decides whether to START again.
 */
wsh_err wsh_disc_step(wsh_disc *d, const wsh_event *ev, wsh_action *out);

#endif
