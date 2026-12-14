/* SPDX-License-Identifier: MIT */
/* Shared types of the SPI HID libraries (docs/design/watari-spi-kbd/DESIGN-IN-THE-SMALL.md section 1). */
#ifndef WSH_COMMON_H
#define WSH_COMMON_H

#include <stdbool.h>
#include <stdint.h>

typedef enum wsh_err {
    WSH_OK = 0,
    WSH_E_PARAM,        /* caller bug: null, length 0, misaligned */
    WSH_E_REGMAP,       /* offset not in the active table, or table not usable */
    WSH_E_TIMEOUT,
    WSH_E_FIFO,
    WSH_E_CRC,
    WSH_E_FRAME,
    WSH_E_PROTO,
    WSH_E_UNSUPPORTED,
    WSH_E_DESC,
    WSH_E_NOTREADY,
} wsh_err;

/* Panel string for an error, printed by the caller as "SPIKBD: <string>". */
static inline const char *wsh_err_str(wsh_err e)
{
    switch (e) {
    case WSH_OK:            return "ok";
    case WSH_E_PARAM:       return "badparam";
    case WSH_E_REGMAP:      return "regmap";
    case WSH_E_TIMEOUT:     return "timeout";
    case WSH_E_FIFO:        return "fifo";
    case WSH_E_CRC:         return "crc";
    case WSH_E_FRAME:       return "frame";
    case WSH_E_PROTO:       return "proto";
    case WSH_E_UNSUPPORTED: return "unsupported";
    case WSH_E_DESC:        return "desc";
    case WSH_E_NOTREADY:    return "notready";
    }
    return "unknown";
}

/* Shared by layer, loader and EDK2: a function that writes checks the mode first. */
enum wsh_mode { WSH_MODE_OFF = 0, WSH_MODE_PROBE, WSH_MODE_POLL, WSH_MODE_IRQ };

typedef struct wsh_io {
    void     *ctx;
    uint32_t (*rd32)(void *ctx, uint64_t off);                /* off relative to the window */
    void     (*wr32)(void *ctx, uint64_t off, uint32_t v);    /* adds a DSB after the store */
    uint64_t (*now_us)(void *ctx);
    void     (*stall_us)(void *ctx, uint32_t us);
} wsh_io;

#endif
