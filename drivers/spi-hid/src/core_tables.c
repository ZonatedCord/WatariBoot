/* SPDX-License-Identifier: MIT */
/*
 * Wire profile and discovery script of the Apple SPI HID transport (M1 MacBook, j293).
 *
 * Provenance. Facts marked [verified: S1] come from the facts note of 2026-12-14
 * (Asahi spi-hid-apple-core.c / spi-hid-apple-of.c, "S1"/"S2"; Linux applespi.c "S3";
 * Linux crc16.c "S4"), written as wire facts only, no code copied. Anything the note marks
 * unconfirmed is [hypothesis] here and is to be measured at G2. No value is invented as a fact.
 */
#include "wsh_core.h"

/* CRC-16/ARC: poly 0x8005 reflected, init 0, no final XOR; stored little-endian.
 * [verified: S4 poly and table form, S1/S3 seed 0, no final XOR; the name ARC is an inference] */
const wsh_crc16 wsh_crc_arc = { .poly = 0x8005, .init = 0x0000, .xorout = 0x0000,
                                .refin = true,  .refout = true };

/* Test-only alternatives (not part of the profile): they prove that the code reads the table. */
const wsh_crc16 wsh_crc_asm_b = { .poly = 0x1021, .init = 0xFFFF, .xorout = 0x0000,
                                  .refin = false, .refout = false };
const wsh_crc16 wsh_crc_asm_c = { .poly = 0x8005, .init = 0xFFFF, .xorout = 0x0000,
                                  .refin = true,  .refout = true };

const wsh_wire wsh_wire_apple = {
    .name = "apple-m1-v1",
    /* [verified: S1 + S3: 256-byte frame; flags, device, offset, remain, length, data, crc] */
    .pkt_size = 256, .data_off = 8, .data_size = 246, .crc_off = 254,
    .flags_off = 0, .dev_off = 1,
    .offset_off = 2, .remaining_off = 4, .length_off = 6,
    .big_endian = false,                                  /* [verified: S1 little-endian] */
    .flag = { [WSH_FLAG_READ] = 0x20, [WSH_FLAG_WRITE] = 0x40 },   /* [verified: S1, S3] */
    .dev = { [WSH_DEV_MGMT] = 0x00,                       /* [verified: S1 only] */
             [WSH_DEV_KEYBOARD] = 0x01, [WSH_DEV_TRACKPAD] = 0x02,   /* [verified: S1, S3] */
             [WSH_DEV_INFO] = 0xD0 },                     /* [verified: S1, S3] */
    /* [verified: S1, S3: 8-byte header, length at byte 6, 2-byte CRC over header + payload] */
    .msg_hdr_size = 8, .msg_len_off = 6, .msg_crc_size = 2,
    .boot = { 0xA0, 0x80, 0x00, 0x00 },                   /* [verified: S1] */
    .status_ok = { 0xAC, 0x27, 0x68, 0xD5 },              /* [verified: S1, S3] */
    .crc = { .poly = 0x8005, .init = 0x0000, .xorout = 0x0000,
             .refin = true, .refout = true },             /* CRC-16/ARC, see wsh_crc_arc */
    .timing = {
        .cmd_timeout_us = 1000000,                        /* [verified: S1 SPIHID_DEF_WAIT] */
        .change_delay_us = 200,                           /* [verified: S1; applespi uses 100] */
        .n_pwr = 3,                                       /* [verified: S2 spi-hid-apple-of.c] */
        .pwr = { { 1, 5000 }, { 0, 5000 }, { 1, 50000 } },/* high 5 ms, low 5 ms, high 50 ms */
    },
    /* [hypothesis] SPI mode, speed and bits per word: the note has no value (S2 does not set them) */
};

/*
 * Discovery script. [hypothesis] The ORDER of the steps and the REQUEST BYTES (message type
 * bytes, payload, device byte of each request, send timing of the boot word) are unconfirmed:
 * the note read only the response side of S1. What the note does give, and the rows use:
 *   - the boot word is a 4-byte short read (A0 80 00 00)                       [verified: S1]
 *   - responses have type (0x20,0x01) device info, (0x20,0x02) interface info,
 *     (0x20,0x10) HID report descriptor                                        [verified: S1]
 *   - the status word follows every write inside the same transaction, so there is no
 *     separate "write status" step                                              [verified: S1]
 * The request type bytes below copy the response types as a [hypothesis]; payload bytes are
 * zero except the interface number, also [hypothesis]. The count byte offset of the device-info
 * response (take_off) is [hypothesis] too (the note lists the fields, not their offsets).
 */
static const wsh_disc_row m1_rows[] = {
    /* [hypothesis: order] wait for the boot word first */
    { .name = "boot", .opts = WSH_ROW_RECV | WSH_ROW_BOOT,
      .dev = WSH_DEV_MGMT, .rx_flag = WSH_FLAG_READ, .iface_off = WSH_IFACE_NONE },
    /* [hypothesis: device, request bytes, count offset] */
    { .name = "device-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .take = WSH_TAKE_IFACE_COUNT, .take_off = 0, .iface_off = WSH_IFACE_NONE,
      .msg = { 0x20, 0x01, 0x00 }, .req_len = 1 },
    /* [hypothesis: device, request bytes, interface byte] */
    { .name = "iface-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .iface_off = 0, .msg = { 0x20, 0x02, 0x00 }, .req_len = 1 },
    /* [hypothesis: device, request bytes, interface byte] */
    { .name = "report-desc", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_READ,
      .take = WSH_TAKE_DESCRIPTOR,
      .iface_off = 0, .msg = { 0x20, 0x10, 0x00 }, .req_len = 1 },
};

const wsh_disc_script wsh_disc_script_m1 = {
    .name = "m1-hypothesis-v1", .n = sizeof m1_rows / sizeof m1_rows[0], .rows = m1_rows,
};
