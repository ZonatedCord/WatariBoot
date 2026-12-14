/* SPDX-License-Identifier: MIT */
/*
 * ASM: every value in this file is assumed, not measured.
 *
 * The SPI transport is described by no public specification. The shape (256-byte packets,
 * 246-byte data area, 8-byte message header, 16-bit check, flag values, device codes,
 * fragments with offset/remaining) is hypothesis H-3; the request order, the three
 * interfaces of at most 512 bytes are H-4 (DESIGN-STATUS.md). Where the design gives no
 * value (flag values, device codes, header layout, CRC parameters, request bytes,
 * timeouts) the number here is an ARBITRARY PLACEHOLDER, to be replaced after G2.
 */
#include "wsh_core.h"

/* Three common CRC-16 parameter sets, stand-ins for the unknown variant (H-3). */
const wsh_crc16 wsh_crc_asm_a = { .poly = 0x8005, .init = 0x0000, .xorout = 0x0000,
                                  .refin = true,  .refout = true };
const wsh_crc16 wsh_crc_asm_b = { .poly = 0x1021, .init = 0xFFFF, .xorout = 0x0000,
                                  .refin = false, .refout = false };
const wsh_crc16 wsh_crc_asm_c = { .poly = 0x8005, .init = 0xFFFF, .xorout = 0x0000,
                                  .refin = true,  .refout = true };

const wsh_wire wsh_wire_asm = {
    .name = "asm-v1",
    .pkt_size = 256, .data_off = 8, .data_size = 246, .crc_off = 254,          /* H-3 */
    .flags_off = 0, .dev_off = 1,                                              /* ASM */
    .offset_off = 2, .remaining_off = 4, .length_off = 6,                      /* ASM */
    .big_endian = false,                                                       /* ASM */
    .flag = { [WSH_FLAG_READ] = 0x01, [WSH_FLAG_WRITE] = 0x02 },               /* ASM */
    .dev = { [WSH_DEV_MGMT] = 0x10, [WSH_DEV_KEYBOARD] = 0x11,
             [WSH_DEV_TRACKPAD] = 0x12, [WSH_DEV_INFO] = 0x13 },               /* ASM */
    .msg_hdr_size = 8,                                                         /* H-3 */
    .crc = { .poly = 0x8005, .init = 0x0000, .xorout = 0x0000,
             .refin = true, .refout = true },           /* variant A, ASM */
};

/* The six steps of H-4. The request bytes are placeholders with no meaning. */
static const wsh_disc_row asm_rows[] = {
    { .name = "boot", .opts = WSH_ROW_RECV,
      .dev = WSH_DEV_MGMT, .rx_flag = WSH_FLAG_READ,
      .iface_off = WSH_IFACE_NONE, .timeout_us = 1000000 },
    { .name = "cs-timing", .opts = WSH_ROW_SEND,
      .dev = WSH_DEV_MGMT, .tx_flag = WSH_FLAG_WRITE,
      .iface_off = WSH_IFACE_NONE, .req_len = 8, .req = { 0xA2 }, .timeout_us = 100000 },
    { .name = "write-status", .opts = WSH_ROW_RECV,
      .dev = WSH_DEV_MGMT, .rx_flag = WSH_FLAG_WRITE,
      .iface_off = WSH_IFACE_NONE, .timeout_us = 100000 },
    { .name = "device-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .take = WSH_TAKE_IFACE_COUNT, .take_off = 0,
      .iface_off = WSH_IFACE_NONE, .req_len = 8, .req = { 0xA4 }, .timeout_us = 100000 },
    { .name = "iface-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .iface_off = 1, .req_len = 8, .req = { 0xA5 }, .timeout_us = 100000 },
    { .name = "report-desc", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .take = WSH_TAKE_DESCRIPTOR,
      .iface_off = 1, .req_len = 8, .req = { 0xA6 }, .timeout_us = 100000 },
};

const wsh_disc_script wsh_disc_script_asm = {
    .name = "asm-v1", .n = sizeof asm_rows / sizeof asm_rows[0], .rows = asm_rows,
};
