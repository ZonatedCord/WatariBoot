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
    /* order of enum wsh_flag_kind: READ (device to host, input reports), WRITE (host to device
     * and the replies to it) [verified: S1 spihid_process_message: a reply to a write keeps 0x40] */
    .flag = { 0x20, 0x40 },
    /* order of enum wsh_dev_kind: MGMT, KEYBOARD, TRACKPAD, INFO [verified: S1 SPIHID_DEVICE_ID_*] */
    .dev = { 0x00, 0x01, 0x02, 0xD0 },
    /* [verified: S1, S3: 8-byte header, length at byte 6, 2-byte CRC over header + payload] */
    .msg_hdr_size = 8, .msg_len_off = 6, .msg_crc_size = 2,
    .msg_input = 0x10,                                    /* [verified: S1 process_input_report] */
    .boot = { 0xA0, 0x80, 0x00, 0x00 },                   /* [verified: S1 spihid_process_read] */
    .status_ok = { 0xAC, 0x27, 0x68, 0xD5 },              /* [verified: S1, S3] */
    .crc = { .poly = 0x8005, .init = 0x0000, .xorout = 0x0000,
             .refin = true, .refout = true },             /* CRC-16/ARC, see wsh_crc_arc */
    .timing = {
        .cmd_timeout_us = 1000000,                        /* [verified: S1 SPIHID_DEF_WAIT] */
        .change_delay_us = 200,                           /* [verified: S1; applespi uses 100] */
        /* [verified: Asahi t8103-j293.dts spi3 hid-transport@0: spi-cs-setup-delay-ns 65000, -hold- 65000, -inactive- 250000] */
        .cs_setup_us = 65, .cs_hold_us = 65, .cs_inactive_us = 250,
        .n_pwr = 3,                                       /* [verified: S2 spi-hid-apple-of.c] */
        .pwr = { { 1, 5000 }, { 0, 5000 }, { 1, 50000 } },/* high 5 ms, low 5 ms, high 50 ms */
    },
    /* [hypothesis] SPI mode, speed and bits per word: the note has no value (S2 does not set them) */
};

/*
 * Discovery script, in the order of spihid_apple_core_probe [verified: S1]:
 *   1. wait for the boot packet: a full 256-byte packet, packet CRC valid, length 4, data
 *      A0 80 00 00; the flags and device of that packet are not looked at (spihid_process_read)
 *   2. device info: request to packet device 0xD0, flag 0x40, message type bytes
 *      (0x20, 0x01, 0xD0), empty payload, rsplen 0; the reply has the same type bytes and
 *      carries the device count as LE16 at payload offset 4 (spihid_process_device_info; the
 *      structure is 24 bytes, a shorter payload is ignored). Linux's limit is 4 and it rejects fewer than 4; we accept 3 or more
 *      and use at most 3 (management, keyboard, trackpad) [verified: re/m1-spikbd-compare.md]
 *   3. interface info for interfaces 0 .. count-1: (0x20, 0x02, <iface>), empty payload,
 *      rsplen 512 (SPIHID_DESC_MAX)
 *   4. HID report descriptor for interfaces 1 .. count-1 (interface 0 is management, it gets
 *      none): (0x20, 0x10, <iface>), empty payload, rsplen 512
 * Mandatory: the boot packet, device info, the keyboard's descriptor (interface 1). The interface info rows and the other
 * descriptors are OPTIONAL: Linux goes on without them [verified: re/m1-spikbd-compare.md row 3].
 * Replies to a write have packet flag 0x40; input reports have 0x20. The packet device of a
 * reply is NOT checked by the source for these types; the engine does not check it either.
 * Still [hypothesis]: that the real device keeps this order of replies without a different
 * handshake; what the packet device of a reply is (not needed); the 512 cap is a design choice.
 */
static const wsh_disc_row m1_rows[] = {
    { .name = "boot", .opts = WSH_ROW_RECV | WSH_ROW_BOOT,
      .dev = WSH_DEV_MGMT, .rx_flag = WSH_FLAG_READ, .iface_off = WSH_IFACE_NONE },
    { .name = "device-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_WRITE,
      .take = WSH_TAKE_IFACE_COUNT, .take_off = 4, .take_len = 24, .take_min = 3,
      .iface_off = WSH_IFACE_NONE, .msg = { 0x20, 0x01, 0xD0 }, .rsplen = 0, .req_len = 0 },
    { .name = "iface-info", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE
                                    | WSH_ROW_IFACE_T2 | WSH_ROW_OPTIONAL,
      .must_iface = WSH_IFACE_NONE,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_WRITE,
      .iface_first = 0, .iface_off = WSH_IFACE_NONE,
      .msg = { 0x20, 0x02, 0x00 }, .rsplen = 512, .req_len = 0 },
    { .name = "report-desc", .opts = WSH_ROW_SEND | WSH_ROW_RECV | WSH_ROW_PER_IFACE
                                     | WSH_ROW_IFACE_T2 | WSH_ROW_OPTIONAL,
      .must_iface = 1,
      .dev = WSH_DEV_INFO, .tx_flag = WSH_FLAG_WRITE, .rx_flag = WSH_FLAG_WRITE,
      .take = WSH_TAKE_DESCRIPTOR,
      .iface_first = 1, .iface_off = WSH_IFACE_NONE,
      .msg = { 0x20, 0x10, 0x00 }, .rsplen = 512, .req_len = 0 },
};

const wsh_disc_script wsh_disc_script_m1 = {
    .name = "m1-probe-order-v1", .n = sizeof m1_rows / sizeof m1_rows[0], .rows = m1_rows,
};
