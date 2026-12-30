/* SPDX-License-Identifier: MIT */
/*
 * HID report descriptor check (DESIGN-IN-THE-SMALL.md section 2.4).
 *
 * Sources: USB-IF "Device Class Definition for Human Interface Devices (HID)" 1.11,
 * section 6.2.2 (report descriptor items); USB-IF "HID Usage Tables" (usage pages and
 * usages). The 512-byte cap is not from a specification: ASM, hypothesis H-4.
 */
#ifndef WSH_HID_H
#define WSH_HID_H

#include "wsh_common.h"

#define WSH_DESC_MAX      512u   /* ASM H-4: largest descriptor of one interface */
#define WSH_HID_TOP_MAX   8u     /* top-level collections kept in the summary */
#define WSH_HID_DEPTH_MAX 16u    /* collection nesting accepted */
#define WSH_HID_PUSH_MAX  4u     /* Push items that may be outstanding */
#define WSH_HID_IDS_MAX   16u    /* distinct Report IDs accepted */
#define WSH_HID_REPORT_BITS_MAX (4096u * 8u) /* one report of one kind */

/* HID Usage Tables, Generic Desktop page. */
#define WSH_HID_PAGE_GENERIC_DESKTOP 0x01u
#define WSH_HID_USAGE_MOUSE          0x02u
#define WSH_HID_USAGE_KEYBOARD       0x06u

typedef struct wsh_hid_usage {
    uint16_t page, usage;
} wsh_hid_usage;

typedef struct wsh_hid_summary {
    bool          uses_report_ids;
    uint32_t      max_input_bytes;       /* largest input report, Report ID byte not counted */
    uint32_t      n_top;
    wsh_hid_usage top[WSH_HID_TOP_MAX];  /* usage of each top-level collection, in order */
    uint32_t      n_input_ids;           /* Report IDs that have an Input item; 0 without Report IDs */
    uint8_t       input_ids[WSH_HID_IDS_MAX];
} wsh_hid_summary;

/*
 * WSH_OK: the item stream is well formed and `out` is filled.
 * WSH_E_PARAM: null pointer. WSH_E_DESC: empty, too large or malformed (`out` is zeroed).
 */
wsh_err wsh_hid_desc_check(const uint8_t *d, uint32_t len, wsh_hid_summary *out);

/*
 * Keyboard input layout of one report descriptor. All offsets are in bits from the first byte of the
 * report AS RECEIVED: when `report_id` is not 0, byte 0 is the Report ID and the fields start after it.
 * mod: the modifier bitmap, usages E0..E7 of page 7 (1 bit each, `mod_count` = 8).
 * key: the key array, usage page 7, `key_size` = 8 bits each, `key_count` entries.
 * `report_len`: total bytes of the input report with that ID, the ID byte included when there is one.
 */
typedef struct wsh_hid_kbd_layout {
    uint8_t  report_id;                  /* 0: the descriptor uses no Report ID */
    uint32_t mod_off, mod_count;
    uint32_t key_off, key_size, key_count;
    uint32_t report_len;
} wsh_hid_kbd_layout;

/*
 * Extract the keyboard input layout: exactly one modifier bitmap (page 7, usage range E0..E7, 8 x 1
 * bit) and exactly one key array (page 7, array item, 8-bit elements, usage range covering 04..1D, logical
 * minimum equal to the usage minimum), both in the input report of the same Report ID, both byte aligned
 * and inside the report. HID 1.11, 6.2.2.4 (Input item flags), 6.2.2.7, 6.2.2.8; Appendix B.1.
 * WSH_OK: `out` is filled. WSH_E_PARAM: null pointer. WSH_E_DESC: the descriptor is malformed
 * (wsh_hid_desc_check fails). WSH_E_UNSUPPORTED: well formed but no unique layout as above (fail closed).
 * On any error `out` is zeroed.
 */
wsh_err wsh_hid_kbd_layout_find(const uint8_t *d, uint32_t len, wsh_hid_kbd_layout *out);

/*
 * Copy an input report for the virtual HID child. The report is unchanged; the byte `id` is
 * put in front when and only when the descriptor uses no Report IDs and the child needs one.
 * WSH_E_PARAM: null pointer, empty report, or `cap` too small (nothing written).
 */
wsh_err wsh_hid_frame_for_vhf(const wsh_hid_summary *s, bool child_needs_id, uint8_t id,
                              const uint8_t *report, uint32_t len,
                              uint8_t *out, uint32_t cap, uint32_t *out_len);

#endif
