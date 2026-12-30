<!-- SPDX-License-Identifier: MIT -->
# DESIGN-IN-THE-SMALL: internal keyboard (watari-spi-kbd)

- Project: Watari Boot, subsystem `watari-spi-kbd` · Date: 2026-12-14 · Version: 0.1 · Status: draft
- Linked documents: [PRD](PRD.md) · [ARCHITECTURE](ARCHITECTURE.md) · [TEST-STRATEGY](TEST-STRATEGY.md) · [RISKS](RISKS.md) · [TASKS](TASKS.md) · [DESIGN-STATUS](DESIGN-STATUS.md)
- Marking as in the PRD. Everything below that depends on a measured value is shown as a **table row with a status** (`ASM` = assumed, to be measured; `HW` = measured); the code reads the table, never a literal. Names are ours; no name or layout is taken from another project's source.
- Rules that apply to every function here: C11, freestanding, no libc, no dynamic allocation, no global state, no function loops forever or retries more than once, no `assert` on a hardware value (checked with `if`), errors returned as a `WSH_E_*` code and printed once by the caller.

## 1. Conventions

**Naming.** Portable libraries: prefix `wsh_` (Watari SPI HID), types `wsh_<name>_t`, constants `WSH_<NAME>`. Layer: `spi_windows_*`. EDK2: `WatariSpiKbd*`. Windows: `WatariSpiHid*`. One header per library under `drivers/spi-hid/include/`.

**Errors (closed set).** One enum, one panel string each (printed as `SPIKBD: <string>`):

| Code | Meaning | Panel string |
|---|---|---|
| `WSH_OK` | success | `ok` |
| `WSH_E_PARAM` | caller bug (null, length 0, misaligned) | `badparam` |
| `WSH_E_REGMAP` | register offset not in the active table, or table not marked usable | `regmap` |
| `WSH_E_TIMEOUT` | controller or device did not complete in the allowed time | `timeout <step>` |
| `WSH_E_FIFO` | fill level inconsistent (underrun/overflow flags are only counted) | `fifo` |
| `WSH_E_CRC` | packet check failed | `crc` |
| `WSH_E_FRAME` | length, flags, offset/remaining fields inconsistent | `frame` |
| `WSH_E_PROTO` | a well-formed packet that the state does not accept | `proto <state>` |
| `WSH_E_UNSUPPORTED` | device or interface kind not handled | `unsupported` |
| `WSH_E_DESC` | report descriptor malformed or too large | `desc` |
| `WSH_E_NOTREADY` | prerequisite not done (e.g. regmap `ASM` and mode below G2) | `notready` |

**Modes** (shared by layer, loader and EDK2): `0 off, 1 probe (reads), 2 poll (writes: enable pin, SPI3), 3 irq (adds the interrupt route and nub pin writes)`. A function that writes checks the mode first and returns `WSH_E_NOTREADY` if too low (a second check behind the stage-2 permission).

**Register map as data.**
```c
typedef struct wsh_regmap {
    const char *name;        /* "v1"; the FDT property watari,regmap names it */
    bool        usable;      /* false while every row is ASM: writes refused */
    uint32_t    ctrl, cfg, pin, tx, rx, clkdiv, rx_cnt, tx_cnt, fifo_stat;
    uint32_t    xfer_ie, xfer_if, fifo_ie, fifo_if, shift_cfg, pin_cfg, dly_pre, dly_post;
    /* bit positions as named fields, each with provenance in the .c comment: HW|ASM */
    uint32_t    pop_regs[2];  /* offsets whose read pops a FIFO: never read by the probe (H-11) */
} wsh_regmap;
```
The first table (`v1`) is filled from hypothesis H-1 with every row `ASM`; G1b/G2 results turn rows into `HW` one by one (a row is `HW` only when a measured value or an observed effect confirms it). `usable` becomes true only by a code change in a commit that cites the measurement.

**I/O callbacks (one struct for all libraries).**
```c
typedef struct wsh_io {
    void     *ctx;
    uint32_t (*rd32)(void *ctx, uint64_t off);          /* off relative to the window */
    void     (*wr32)(void *ctx, uint64_t off, uint32_t v);   /* adds a DSB after the store */
    uint64_t (*now_us)(void *ctx);
    void     (*stall_us)(void *ctx, uint32_t us);
} wsh_io;
```
Host tests, the bench, the EDK2 driver and the KMDF driver each supply their own implementation.

## 2. Interfaces

### 2.1 `spihid-ctrl`
```c
typedef struct wsh_ctrl wsh_ctrl;          /* opaque, caller-owned storage of WSH_CTRL_SIZE bytes */

wsh_err wsh_ctrl_init(wsh_ctrl *c, const wsh_io *io, const wsh_regmap *rm,
                      uint32_t ref_clk_hz, uint32_t bus_hz, enum wsh_mode mode);
wsh_err wsh_ctrl_cs(wsh_ctrl *c, bool active);
wsh_err wsh_ctrl_xfer(wsh_ctrl *c, const uint8_t *tx /*may be null: idle bytes*/,
                      uint8_t *rx /*may be null: discard*/, uint32_t len, uint32_t timeout_us);
wsh_err wsh_ctrl_peek(const wsh_io *io, const wsh_regmap *rm, uint32_t off,
                      enum wsh_mode mode, uint32_t *val);   /* one read, never a write */
```
- `peek` (probe use): reads one word of the list in section 5. `WSH_E_PARAM` for a null or a mode above `irq`; `WSH_E_NOTREADY` in mode `off`; `WSH_E_REGMAP` for any other offset, for a `pop_regs` offset or `rx`, for a table that does not give the popping port, and, with `usable = false`, in any mode but `probe`.
- Pre: `rm->usable` or mode < poll for reads only; `ref_clk_hz > 0`; `bus_hz > 0`; `len > 0`; buffers valid for `len`.
- Post: `init` releases chip select first, then leaves the controller in PIO mode: the config word is written whole with the table's `cfg_value` and its mode field read back (mismatch -> `WSH_E_REGMAP`), FIFOs reset, both interrupt-enable words zero. In `v1` the mode field is 1 ("IRQ"), not 0: that is what the Linux driver writes for its polled transfers too, and no interrupt is enabled; 2 (DMA) is never written [verified: Linux `drivers/spi/spi-apple.c`, `apple_spi_init`, `apple_spi_wait`; hypothesis on our machine]. A transfer programs both word counts, ends when all `len` bytes are received (so all were queued and shifted), and writes the control word to zero. The completion flags and the FIFO underrun/overflow flags do not decide: they are counted in `wsh_ctrl` (`n_no_done`, `n_fifo_err`); a lost byte ends in the timeout [hypothesis on our machine; 2026-12-27, `re/m1-spikbd-compare.md` row 5]. `xfer` returns after `len` bytes moved both ways or an error; on error the FIFOs are reset and chip select is **not** changed (the caller releases it).
- Errors: `WSH_E_PARAM`, `WSH_E_REGMAP` (table not usable, divider out of range), `WSH_E_TIMEOUT`, `WSH_E_FIFO`, `WSH_E_NOTREADY`.
- Decision recorded: the clock divider is computed from the **measured** reference clock (ADT clock gate / G1), rounded up so the bus never exceeds `bus_hz`; no literal frequency appears in code [hypothesis H-2 for the first value].
- Example: `wsh_ctrl_cs(&c, true); wsh_ctrl_xfer(&c, tx, rx, 256, 200000); wsh_ctrl_cs(&c, false);`

### 2.2 `spihid-pin`
```c
typedef struct wsh_pinmap {
    const uint32_t *allowed_pins; uint32_t n_allowed;   /* exactly 1: this window's pin of the FDT node */
    enum wsh_mode mode;                                 /* in >= probe, out >= poll, irq_* irq */
    bool usable;                                        /* false while the rows are ASM: writes refused */
    uint32_t win_len;                                   /* no access past the mapped window */
    uint32_t base_off, stride;                          /* per-pin register at base_off + stride * pin */
    uint32_t out_bit, in_bit, irq_mode_shift, irq_mode_mask;  /* ASM until measured */
    uint32_t out_cfg_mask, out_cfg_val;                 /* forced when driving; 0/0 = none */
    uint32_t irq_off_code, trig_code[WSH_TRIG_COUNT], settle_us;
    uint32_t irq_cfg_mask, irq_cfg_val;                 /* irq_enable also forces group 0, mux 0, input enable */
    uint32_t irq_stat_base, irq_group_stride, irq_group_shift, irq_group_mask;
} wsh_pinmap;

wsh_err wsh_pin_out(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool level);
wsh_err wsh_pin_in (const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, bool *level);
wsh_err wsh_pin_irq_enable(const wsh_io *io, const wsh_pinmap *pm, uint32_t pin, enum wsh_trig t);
wsh_err wsh_pin_irq_mask  (const wsh_io *io, const wsh_pinmap *pm, uint32_t pin);
wsh_err wsh_pin_irq_ack   (const wsh_io *io, const wsh_pinmap *pm, uint32_t pin);
```
- Pre: one map per controller window; `pin` equals the single allowed pin of `pm`, taken from the FDT node (any other pin, or `n_allowed != 1` -> `WSH_E_PARAM`, no access). Writes need mode >= poll (`out`) or irq (`irq_*`).
- Post: `out` and `irq_enable`/`irq_mask` read-modify-write the pin's own register only; read-back must show the new level, else `WSH_E_TIMEOUT` after one bounded wait. A register reading all ones (unpowered block) is `WSH_E_TIMEOUT`, with no write if it is seen before one. `irq_ack` writes one bit (`pin % 32`) to the status word `irq_stat_base + irq_group_stride * group + 4 * (pin / 32)`, group read from the pin register; the word of the highest group must fit in `win_len`, and `irq_stat_base` must lie past the 512 pin registers.
- The `v1` layout (4 bytes per pin, data b0, mode b3:1, mux b6:5, input enable b9, group b18:16, status words from 0x800) is taken as hardware facts from Linux `drivers/pinctrl/pinctrl-apple-gpio.c` (`REG_GPIO`, `REG_GPIOx_*`, `REG_IRQ`); it is **unmeasured** on the machine: every row stays `ASM` and `usable` false until a measurement (G1b reads a pin whose level is known).

### 2.3 `spihid-core` (protocol, sans-I/O)
```c
wsh_err wsh_pkt_encode(const wsh_wire *w, const wsh_pkt_hdr *h, const uint8_t *data, uint8_t out[WSH_PKT_SIZE]);
wsh_err wsh_pkt_decode(const wsh_wire *w, const uint8_t in[WSH_PKT_SIZE], wsh_pkt_hdr *h, const uint8_t **data);

typedef struct wsh_msg wsh_msg;                      /* reassembly state, caller-owned */
wsh_err wsh_msg_feed(wsh_msg *m, const wsh_pkt_hdr *h, const uint8_t *data, bool *complete);

typedef struct wsh_disc wsh_disc;                    /* discovery state machine */
wsh_err wsh_disc_step(wsh_disc *d, const wsh_event *ev, wsh_action *out);
```
- `wsh_wire` is the **wire profile**: packet size, data size, header layout, flag values, device codes and the CRC variant (polynomial, initial value, reflection, final xor) as a table with `ASM` rows (H-3). Nothing about the wire is a literal in the functions.
- `wsh_disc_step` is a pure function: given an event (`READY_SEEN`, `PACKET_RX{...}`, `TIMEOUT`, `START`) it fills `out` with one action (`SEND_PACKET{...}`, `WAIT_READY{timeout}`, `DONE{descriptors}`, `FAIL{err}`) and moves the state. The order of the requests is a **table** (`wsh_disc_script`), `ASM` rows from H-4, so a different order is data.
- Pre (`decode`): `in` is exactly one packet; Post: the CRC and every length/offset relation have been checked; `data` points inside `in` (no copy). Errors: `WSH_E_CRC`, `WSH_E_FRAME`, `WSH_E_PARAM`.
- Input after discovery: `wsh_input_report(w, flags, device, msg, total, &rep, &len)` is the pure function (keyboard device, flag 0x20, type0 0x10, payload > 0, bounds-checked; anything else `WSH_E_UNSUPPORTED`, to be ignored); `wsh_input_feed(&in, w, pkt, &rep, &len)` is the pump (decode, reassemble keyboard fragments only, report). The report is forwarded unchanged (FR-7); there is no keyboard report decoder in `spihid-core`.
- Pre (`feed`): headers arrive in order; Post: `complete` is true exactly when the declared total has arrived; a message larger than the caller's buffer -> `WSH_E_FRAME` and the state resets. An out-of-order fragment -> `WSH_E_PROTO`; a new first fragment (offset 0) drops the unfinished message and starts again.
- Invariant (property tested): `decode(encode(x)) == x` for every valid header; flipping any one bit of an encoded packet makes `decode` fail with `WSH_E_CRC` or `WSH_E_FRAME`, never succeed with different content.
- Example (host test): feed the script's events from a fixture trace; the expected action list is a golden file.

### 2.4 Report descriptor check
```c
wsh_err wsh_hid_desc_check(const uint8_t *d, uint32_t len, struct wsh_hid_summary *out);
```
Pre: `len <= WSH_DESC_MAX`. Post: the item stream is well-formed (balanced collections, no item past `len`), `out` says whether the descriptor uses Report IDs, the largest input report size, and the top-level usages. Errors: `WSH_E_DESC`. The driver creates a VHF child only for a descriptor that passes. A keyboard report is forwarded **unchanged**, with the Report ID prefix added by the driver when and only when `out.uses_report_ids` is false and the VHF child needs one (decided by a unit-tested function, `wsh_hid_frame_for_vhf`).

### 2.5 Layer: `spi-windows` (mirrors `usb_windows.c`)
```c
enum wel2_spi_mode { WEL2_SPI_OFF, WEL2_SPI_PROBE, WEL2_SPI_POLL, WEL2_SPI_IRQ };
const char *spi_windows_parse(const char *cmdline, struct wel2_spi_cfg *cfg);   /* NULL = ok, else a refusal text */
int spi_windows_map(struct wel2_pt *pt, const struct wel2_spi_cfg *cfg, unsigned *used_before, unsigned *used_after);
int spi_windows_gfdt_fill(struct wel2_gfdt_spi *out, const struct wel2_spi_cfg *cfg);
```
- Tokens: `wel2.spi=off|probe|poll|irq`, `wel2.spi.gate=G1b|G2|G5`, `wel2.spi.powered=<hex mask: bit0 spi3, bit1 sio, bit2 spi_p, bit3 pinctrl>`, `wel2.spi.layout=<hex>` (ADT value passed by the loader). Refusals follow the USB parser: duplicate token, unknown option, `probe` without `G1b`, `poll` without `G2`, `irq` without `G5`, `powered` missing or incomplete for the mode, any token with mode `off`.
- Pre (`map`): `pt` initialised; Post: each selected window Device-nGnRnE, 16 KB aligned, read-only in `probe`, read-write per the table of ARCHITECTURE 4; returns 0 or a negative `WEL2_SPI_E_*` (`E_MODE`, `E_ALIGN`, `E_POOL`, `E_MAP`).
- Pool: the stage-2 pool has 19 of 24 tables used on the M1 map; the USB windows may take up to 2 more per controller [verified: R: `docs/design/watari-usb/TASKS.md` U-5]; three more granules for SPI can need up to 3 new level-3 tables, so the pool is checked and, if short, grown in the same change (task K-5).

### 2.6 Windows driver glue `WatariSpiHid.sys` (KMDF)
Callbacks and what each does (nothing else): `EvtDriverDeviceAdd` (create device, context, timer, work item, interrupts if present), `EvtDevicePrepareHardware` (map the three memory resources, read the `_DSD` pins and regmap name, refuse a missing one with `STATUS_DEVICE_CONFIGURATION_ERROR`), `EvtDeviceD0Entry` (pin pulse, `wsh_disc` loop with polled controller, `VhfCreate`/`VhfStart` for each accepted interface, start timer or interrupt), `EvtDeviceD0Exit` (stop timer, mask ready line, `VhfDelete`), `EvtTimer`/DPC (one poll step), `EvtInterruptIsr/Dpc` (mode `irq`), VHF async callbacks (`GetFeature`/`SetFeature` forwarded to the device through the library; `WriteReport` refused with `STATUS_NOT_SUPPORTED` for now) [verified: MS-VHF for the callback set and the `vhf` lower filter registry value in the INF].
- Errors: a failed discovery at D0 entry fails `D0Entry` with the mapped NTSTATUS (Windows shows a problem code) and prints the panel string through the debug transport. Inside one power cycle a request with a damaged or missing reply is sent again at most twice, and a damaged or missing boot packet does not stop the first request (F-63, Windows driver only); there is no loop around the whole discovery.
- Locking: the device context has one passive-level lock (a `WDFWAITLOCK`) for controller access, taken by the timer work item and by feature-report callbacks; the DPC never touches the controller.
- INF: `ACPI\<our _HID>`, `vhf` in `LowerFilters`, service start manual, catalog file for test signing.

### 2.7 SSDT template
ASL fields: `_HID` (placeholder `WBHI0001`, final ID is Q-6), `_UID` 0, `_STA` 0x0F, `_CRS` = three `QWordMemory (... ResourceConsumer ...)` and zero to two `Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive)`, `_DSD` with the device-properties UUID and string/integer properties (`wsh,regmap`, `wsh,enable-pin`, `wsh,ready-pin`, `wsh,mode` = `poll`, `wsh,ref-clk-hz`, `wsh,bus-hz`, `wsh,enable-res`, `wsh,ready-res`, optional `wsh,layout`; the two clock values are build inputs, `tools/build-edk2-m1.sh`). `tools/check-dsdt-spikbd.py` (a copy of the USB checker's approach) rejects `Memory32Fixed` above 4 GB, a missing `_HID`, a second device, and any resource not in the FDT node.

### 2.8 `ehw4` (host)
`ehw4.py --step A0..A5 [--dry-run]`: A0 PMGR base and trust guard; A1 PMGR state of `sio`, `sio_cpu`, `spi_p`, `spi3` (and the pin-controller domains); A2 ADT `/arm-io/spi3` and children: `reg`, `interrupts`, `clock-gates`, `compatible`, all properties as a raw table; A3 ADT pin-controller nodes: `reg`, `interrupts` (all, with their order), `compatible`, GPIO phandle properties of `spi3/ipd`; A4 existence of `dockchannel-mtp` and `/options`; A5 reference clock from the ADT: the node's `clock-ids`, each taken as an index `id - 0x100` into `/arm-io` `clock-frequencies` [hypothesis: the rule is unverified; the value is printed as a candidate, never `[HW]`, and G1b checks it against the divider word]. The class has a `read32` primitive and **no write primitive**; a unit test greps the module for write calls.

## 3. Examples of use
1. **Host test of discovery.** `wsh_disc_step` is driven from `tests/fixtures/disc-ok.trace` (lines `dir hex-bytes`, a header naming where the bytes came from: bench model or, after G2, the real device); the test asserts the action list equals `disc-ok.actions`.
2. **EDK2 test driver.** `WatariSpiKbdProbeDxe` builds `wsh_io` from `WATARI_MMIO_OPS`, calls `wsh_pin_out(enable, 0)`, stall, `wsh_pin_out(enable, 1)`, then loops `wsh_disc_step`; prints `SPIKBD: desc kbd 0x<len> ok` per accepted interface; then echoes `key <usage>` lines.
3. **Windows.** `EvtDeviceD0Entry` runs the same loop with `wsh_io` over `READ_REGISTER_ULONG`/`WRITE_REGISTER_ULONG` on the mapped resources and a `KeQueryPerformanceCounter`-based `now_us`.

## 4. Timing and polling (decisions with their reason)
- Poll period: at most 10 ms (NFR-8); a WDF periodic timer with a tolerable delay; the timer resolution of Windows may round it up [hypothesis: measured at G4; if it is too coarse the driver requests a finer resolution or the `irq` mode becomes necessary].
- Each controller wait is bounded (`timeout_us` argument); the worst case of one poll step is `len x 8 / bus_hz` plus delays, well under the period [hypothesis: 256 bytes at several MHz is below 1 ms].
- Idle packets: when the ready pin is not asserted the driver does not clock the bus (default); a `poll-always` fallback exists as a driver option if H-6 shows the ready pin cannot be read in `poll` mode.

## 5. Probe rules for the G1b guest read (ARCHITECTURE reference)
`WatariSpiKbdProbeDxe` in mode `probe` reads only the offsets of a **whitelist** `probe_words[]`: control 0x000, config 0x004, pin 0x00c, clock divider 0x030, FIFO status 0x10c, transfer and FIFO interrupt enable/flag words 0x130/0x134/0x138/0x13c, shift config 0x150, pin config 0x154, delays 0x160/0x168 (the `v1` rows, all `ASM`, source Linux `drivers/spi/spi-apple.c`; `wsh_ctrl_peek` enforces this list). It **never** reads the offsets in `wsh_regmap.pop_regs`: in `v1` the RX data port 0x020, the only known read with a side effect [hypothesis H-11]. The whitelist can only shrink what is read: it uses hypothesis H-1 and the Linux-derived offsets as an exclusion list, not as proof of anything. Each value is printed as `offset=value`; unexpected values (all ones, all zeros everywhere) are printed too: they are a measurement.
