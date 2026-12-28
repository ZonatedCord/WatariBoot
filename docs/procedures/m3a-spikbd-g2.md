<!-- SPDX-License-Identifier: MIT -->
# G2 and G3 days: `wel2.spi=poll` on the M1 (enable-pin reset, discovery, key echo on the panel)

**Run once on the M1 on 2026-12-27 with Marco's D-4 of that evening: discovery and key echo work; the final `RESULT` line was not filmed, so G3 still wants a repeat (`docs/sessions/2026-12-27-marco-01.md`). A new run needs a new yes.** Text below: as written before that run.

Status: **prepared 2026-12-16, NEVER RUN ON HARDWARE, NOT APPROVED.** Gates **G2** and **G3** of `docs/design/watari-spi-kbd/` (TASKS section 1, K-18; TEST-STRATEGY section 5). Writing this approves nothing. **Running the G2 firmware on the M1 is Marco's scope decision, and it has not been taken** [verified: `ralph/PROGRESS-kbd.md` N-4 "Open"]: this firmware WRITES the enable pin and SPI3 registers using register rows nobody has measured. It also needs Marco's yes on the day, a backup confirmed that day, and G1 and G1b passed and graded. Facts are tagged **[verified: source]** or **[hypothesis]**. Repository text is English; talk to Marco in Italian.

G3 (key echo) is the same firmware and the same jump as G2: the driver does reset, discovery and the echo in one session [verified: `edk2-apple/WatariM1Pkg/Drivers/WatariSpiKbdProbeDxe/WatariSpiKbdProbeCore.c`, `spk_session`]. G2 is passed by the reset and discovery lines, G3 by the key lines of the same run (and a repeat of it). They are two gates, one procedure.

## What this step does and does not do
**It writes, on purpose** (both windows are mapped read/write by the layer only in `poll` mode [verified: TEST-STRATEGY S2, `docs/design/watari-spi-kbd/ARCHITECTURE.md` section 4]):
1. **The enable pin** (pin 195 on `pinctrl_ap`): read-modify-write of its pin register, the reset pulse high 5 ms, low 5 ms, high 50 ms [verified: `reset_pulse` and `wsh_wire_apple.timing`, same file; the pin number and the pulse are from the public Asahi DTS, rows still `ASM`].
2. **SPI3 registers** (window `spi3`, 0x23510c000): control, config, pin/chip-select, clock divider, shift config, pin config, delays, interrupt-enable (written zero) and flag clears, then TX data and RX reads for the transfers; chip select is driven through SPI3's own pin register, not a pin controller [verified: `drivers/spi-hid/src/ctrl.c`, `ctrl_regmap.c`; offsets 0x000, 0x004, 0x00c, 0x010, 0x020, 0x030, 0x04c, 0x034, 0x10c, 0x130..0x13c, 0x150, 0x154, 0x160, 0x168, all `ASM` rows from the public Asahi driver, **none measured by us** [hypothesis H-1]]. The one read with a side effect is RXDATA (0x020), a FIFO pop [hypothesis H-11].
3. The driver makes a **local usable copy** of the three unmeasured tables (`usable = true` only inside the G2 build); the library default stays `usable = false` [verified: `spk_real_open` / `spk_poll` call sites, `wsh_regmap_v1.usable = false`].

**It never writes:**
- the nub pin controller (`pinctrl_nub`, the ready pin 13): that window stays **read-only** in `poll`; the ready line is only read [verified: `wel2.spi=poll` window modes, loader `--help`, TEST-STRATEGY S2, S7].
- PMGR (no power-domain change: Q-4's gate is separate and not part of this), the DART, the AIC, any other block; no DMA: CFG is written with MODE 1 (the table's IRQ-mode value, see `ctrl_regmap.c`) and no interrupt-enable bit, MODE 2 (DMA) is never written [verified: the table rows; the rows themselves are `ASM`].
- anything outside `spi3` and `pinctrl_ap`: a guest write to a read-only window halts the layer with a panel dump instead of reaching the hardware.
- the firmware's write guard counts every write attempt per window and refuses one to a window the layer maps read-only; the line `poll done writes=<n>` shows the count (n is **not** 0 here: it is the number of writes of the session) [verified: `spk_poll`, `spk_real_writes`].
- The keyboard backlight, the trackpad, the Fn layer, Touch ID, the Touch Bar: not touched on purpose (only the keyboard interface is echoed; a trackpad reply is read and ignored) [hypothesis: the one HID device carries both, H-8].

**Risks that stay open [hypothesis, RISKS R-6, R-7, R-14]:** a 16 KB stage-2 granule around `pinctrl_ap` exposes **every pin of that bank** to the guest in `poll`; a wrong pin offset (H-5) could drive another pin (a rail, a display line). The enable-pulse may reset more than the keyboard, and the device may need seconds or may not come back. The keyboard may need a vendor step that is not in our table. None of these can be excluded before the day; each is a reason to stop at the first strange sign.

## Changed 2026-12-27 (rows 1-6 of `re/m1-spikbd-compare.md`)
Written and host-tested, **not run on the M1**; the 50 bench cases pass (QEMU, 2026-12-27). **Use only the `day7c-spikbd-g2` bundle.**
- **Before the first write** the firmware reads the SPI3 pin functions (pins 46-49). Any wrong one: `poll refused: SPI3 pin function WRONG; nothing written`, `poll done writes=0`. It never writes those pins; that needs Marco's decision.
- A packet that is not the awaited one (blank, bad CRC, input report, late reply) is dropped; each step ends only after **1 s**.
- Only the boot packet, device info and the keyboard descriptor are mandatory. A silent or bad interface-info step or trackpad descriptor is reported and passed over.
- If discovery fails on silence or answers (not on a transfer, a pin register or a pin function), a **FALLBACK** reads 256 bytes about every 10 ms, ready line or not, **sends no packet**, and decodes keys for 60 s or until Esc. It is **never a G2 or G3 discovery pass**; a key decoded there is a measurement to take to the written analysis. It still runs the enable-pin pulse and the SPI3 writes of a transfer.
- The XFER and FIFO flags no longer fail a transfer; they are counted and printed.

## Preconditions (all must be true, in order; stop at the first that is not)
| # | Precondition | Where it is checked |
|---|---|---|
| 1 | **Marco has decided the G2 scope** (this firmware, on the M1, writing with unmeasured rows) and says so in chat for the day | chat; write the sentence in the diary |
| 2 | Time Machine backup finished **today**, confirmed by Marco in chat; nothing is downloaded or installed on any Mac | `CLAUDE.md` rule; `python3 monday.py confirm backup ...` as in `m3a-day6.md` section 0.1 |
| 3 | **G1 passed and was graded**: window table, pin numbers and roles (A3), the nub address, the reference-clock candidate (A5), all four power states | `re/m3a-spikbd-measurements.md` (exists since 2026-12-22 with the day-6 and macOS values; **the 13 words are not in it yet**) |
| 4 | **G1b passed and was graded**, including the later run with the 13 words if Marco accepted it (Q-5): every value read compared with **each unmeasured register row** it can confirm: CTRL 0x000, CFG 0x004, PIN 0x00c, CLKDIV 0x030, FIFO status 0x10c, interrupt words 0x130..0x13c, SHIFT 0x150, PIN_CFG 0x154, delays 0x160/0x168, and the two pin registers read with their levels (H-1, H-5, H-7). A row a measured value contradicts is a **stop**, not a footnote | the graded table of the G1b day; rows are `HW` only when a measured value confirms them |
| 5 | **The reference clock and the bus clock are confirmed**: the G2 firmware has `WATARI_M1_SPIKBD_REFCLK_HZ` and `WATARI_M1_SPIKBD_BUS_HZ` compiled in; the earlier G2 bundles (and `day7c-spikbd-g2`, to be confirmed on its manifest) are built with **120000000** and **8000000**, both **[hypothesis: H-2, a round number of the 120 MHz class and about 8 MHz]**, not measurements. They stand only if G1 A5 and the G1b divider word (0x030) agree. If not, **rebuild the firmware with the measured values and make a new bundle**; never use a bundle whose manifest (`spikbd_refclk_hz=`, `spikbd_bus_hz=`) disagrees with the measurement | manifest in the bundle: `WATARI_M1_EFI.fd.build.txt` |
| 6 | The power state is ACTIVE for all four blocks **again on the day** (the loader checks it, exit 2 before anything is sent) | S1 of `m3a-spikbd-g1b.md` and the loader's `SPI power check` |
| 7 | The bundle is `day7c-spikbd-g2`, `shasum -a 256 -c SHA256SUMS` OK on the host, `monday.py preflight` PASS, firmware manifest `spikbd_g2=1`, `dirty=0`, no tag, and the bundle manifest's `commit=` contains `3eb2271` (on the Mac: `git merge-base --is-ancestor 3eb2271 <commit>` exits 0) | `m3a-day6-keyboard.md` bundle table |
| 8 | The photos and the host files of the previous step are listed on the host (`m3a-day6.md` section 0b) | host |
| 9 | **`probe pinfunc ok` was seen on the M1** (G1b, the same boot chain). A `WRONG` means stop: no G2 | the G1b photos and the diary |

## Rules (safety and abort)
1. **One step per power cycle.** S1 (power state), S2 (preview), then S3 (the jump) each on a **fresh m1n1 boot**, with power off (hold about 10 s) and one macOS boot in between, as in `m3a-spikbd-g1b.md`.
2. The data disk is never attached to the M1; macOS and recovery are never touched; no download or install; no `m1n1.setup`.
3. **The command shown below is the only one that runs.** No edit of a script, no extra `--args`, no bench switch, no retry with other options on the day.
4. **No retry on the same day** after a hang, a layer halt, an unexplained reset, a `WRONG` pin function, a `FALLBACK`, or any `FAIL` line. **A second run on another day needs Marco's new yes and a written reason.**
5. G2 shows garbage on both CRC variants and both request orders after two corrected tables: stop and report; **do not iterate on the hardware** [verified: `docs/design/watari-spi-kbd/RISKS.md` stop rule].
6. No RAM post-mortem (`m1-dram-not-retained`): the screen and the photos are the evidence. Never copy the serial device name or any serial number into notes or the repository.
7. Typing during the run: **only the fixed test phrase** (below), never a password or any private text: the echo prints every key on the panel and into the layer ticker.

## Commands (on the host; bundle folder `$HOSTDIR/work/day7c-spikbd-g2`)
```sh
cd "$HOSTDIR/work/day7c-spikbd-g2"
shasum -a 256 -c SHA256SUMS
# S1 (own power cycle): the PMGR state of the four blocks, reads only.
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw4.py --step A1 2>&1 | tee "$HOSTDIR/work/photos/ehw4-g2-pmgr-$(date +%H%M%S).txt"
echo "exit=${pipestatus[1]}"                       # zsh; in bash: set -o pipefail first. Go on only with exit=0 and a 0xf mask.
# S2 (own power cycle): no device, then the preview. The preview reads PMGR, writes RAM only, NEVER jumps.
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi poll --gate G2 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|SPI power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --spi poll --gate G2 --m1n1 "$HOSTDIR/work/m1n1-main"
# S3 (own power cycle, fresh m1n1 boot, stopwatch video, Marco's "go"): the jump. This is the first write to the machine.
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi poll --gate G2 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: options in `watari-load.py --help`; the dry-run line was produced on 2026-12-16 with the loader of this tree against a day-6 bundle.] The dry run must show, tail compared:
```text
boot arguments: "wel2.cpuif=trap wel2.guest=0x846000000 wel2.abi=fdt wel2.gfdt=build wel2.fb=band wel2.spi=poll wel2.spi.gate=G2 wel2.spi.powered=0xf wel2.hold=1"
```
`--spi poll` needs `--gate G2`, `--edk2`, is refused with `--usb`, and a hand-written `wel2.spi*` in `--args` is refused [verified: loader code and `test_spi_load.py`]. `--spi irq` and `--gate G5` are refused in this build.

**The typed test phrase (G3):** `watari boot` (lowercase letters and one space), typed slowly, once per attempt, with one Shift-letter and Esc at the end. The driver stops the echo on **Esc** or after 60 s [verified: `SPK_ECHO_US_DEFAULT`, `SPK_USAGE_ESC`]. Marco types it; the operator reads the screen. **Which physical keyboard types it is the M1's own keyboard, nothing is plugged in** [verified: goal of 2026-12-14].

## The screen (24 lines of 79 characters at most; it stays during the 20 s hold)
Two regions. The **pinned block**, the top 10 lines, never scrolls: photograph it, it holds the evidence. Below it the newest lines scroll (raw packets, discovery, keys), and while keys are read the last two lines are `SPIKBD: rep ...` and `SPIKBD: typed ...`. Every full line still goes to the layer log and ticker.

| Pinned line | Read it as |
|---|---|
| `G2 writes=<n> REFUSED=<n>` | write attempts; `REFUSED` must be 0 |
| `pinfunc 46=<8 hex> ok 47=... 48=... 49=...` | the raw pin words, each `ok` or `WRONG` |
| `ref=<Hz> bus=<Hz> ctrl-init=ok` | must equal the manifest's clocks |
| `reset=ok boot=ok devinfo=ok kbddesc=ok` | the mandatory steps: `ok`, an error name, `missing`, or `-` (not reached) |
| `skipped: none` | or the optional steps passed over, as `<step> <interface>` |
| `echo=NORMAL reports=<n> keys=<n>` | or `echo=FALLBACK reads=<n> data=<n> badcrc=<n> keys=<n>` |
| `xfers=<n> no-xfer-flags=<n> fifo-errors=<n> flags=0x<v>` | transfer counters |
| `dropped=<n> bad-crc=<n>` | packets dropped during discovery |
| `RESULT OK: ...` | or `RESULT FAIL: <error> <step>`, or `RESULT running`. `OK` alone is not a pass: read the lines above and `typed` |
| `----------------` | end of the pinned block |

**Known limit: a key pressed during discovery can be lost.** The key echo starts after discovery, and an input report that arrives before is dropped. A silent optional step (interface info, trackpad descriptor) lengthens that window by up to 1 s each. **Type only once a `key echo:` line is on the screen** (or the `FALLBACK:` line).

## Expected lines, in order (as in the layer log; the panel keeps the newest below the pinned block)
Each line starts with `SPIKBD: ` on the panel [verified: `emit`/`ln_init`]. Names in `<>` are values.

| Stage | Line | Meaning |
|---|---|---|
| start | `poll G2: unmeasured rows made usable on purpose, ref=<Hz> bus=<Hz>` | **must equal the manifest's `spikbd_refclk_hz` and `spikbd_bus_hz`**; any other value: stop |
| before any write | `pinfunc 46 0x0b8=0x<value> ok` (47, 48, 49 the same) and `pinfunc ok` | the SPI3 pins are on function 1; go on |
| before any write | `pinfunc ... WRONG`, `poll refused: SPI3 pin function WRONG; nothing written`, `poll done writes=0` | nothing was written. Photo the values, stop; Marco decides whether writing the pins is allowed (new firmware, new day) |
| start | `ctrl-init ok` | the SPI3 init sequence ran without a timeout or a table refusal (this is not evidence the device answered) |
| reset | `reset ok` | the enable-pin pulse was written and read back; it is **not** proof that the pin is the right one |
| discovery | raw packets, expected in this order [hypothesis: from the discovery script rows `boot`, `device-info`, `iface-info`, `report-desc` in `core_tables.c`]: `rx boot <12 bytes>` (the boot packet), then `tx device-info`, `rx device-info`, `tx iface-info`, `rx iface-info`, `tx report-desc`, `rx report-desc`, each followed by up to 12 hex bytes | only the first 16 packets are printed, 12 bytes of each, blank ones not at all [verified: `raw`, `SPK_RAW_PKT_MAX`, `SPK_RAW_BYTES`] |
| discovery | `disc boot ok`, `disc device-info ok`, `disc iface-info ok`, `disc report-desc ok` | each step done; the step named in a failure line is the first that did not finish. `disc iface-info ok` or `disc report-desc ok` is **missing** when an interface of that step was skipped |
| discovery | `desc kbd 0x<len> ok` (and `desc ptr 0x<len> ok` if the trackpad interface answers) | descriptors accepted: a keyboard interface exists. G2's pass line |
| discovery | `disc iface-info <n> skipped: no answer` (or `report-desc`; `skipped: bad data <err>`) | optional step lost: note it, **not a stop** |
| discovery | `disc dropped packets=<n> bad-crc=<n>` | a measurement: packets dropped while waiting. Many bad CRCs with a success point at the bus or clock |
| discovery | `status words unexpected: <n>` | **a measurement, not a stop**: the status word of some request differed from the expected value |
| echo | `key echo: layout from the descriptor: report id <n>, length <n>, modifiers at bit <n>, <n> keys at bit <n>` | the report layout read from the device's own descriptor; `key echo: layout not confirmed, raw bytes only` means no key text will be shown, only raw bytes |
| echo | up to 8 lines `report <hex bytes>` then `key <hex usage> <char>` per new key, 200 at most; two repainted lines `SPIKBD: rep <hex bytes>` and `SPIKBD: typed <text>` | the G3 evidence: `typed` must read the phrase. Key codes 0x01..0x03 are ignored by design |
| echo end | `echo done reports=<n> keys=<n>` | end of the echo (Esc or 60 s) |
| fallback | `<error> <step>` (or `no keyboard interface: discovery FAILED`), then `FALLBACK: discovery FAILED. No command is sent; reading raw reports.` | discovery did **not** pass. Do type the test phrase, slowly: it shows whether the keyboard talks |
| fallback | `fallback ready active=<0\|1>`; up to 6 lines `fb active=<0\|1> crc=<ok\|bad>  <16 bytes>` | the ready level and the first packets that are not blank. Photograph them |
| fallback | `key <usage> <char>`, `typed ...` | keys decoded from reports with good CRC, flags 0x20, device 1, id 1 |
| fallback | `FALLBACK end (discovery FAILED) reads=<n> data=<n> badcrc=<n>`, `FALLBACK reports=<n> keys=<n>` | `data=0`: the device said nothing (power, pins, or it waits for a command). `data>0` and `reports=0`: it talks in another shape; keep the `fb` lines |
| fallback | `fallback-read <error>` | a transfer failed in the controller: the fallback ended; stop |
| end | `xfers=<n> no-xfer-flags=<n> fifo-errors=<n> flags=0x<v>` | a measurement. `no-xfer-flags` above 0 confirms that the flags must not gate a transfer |
| end | `idle ok (chip select released)` | chip select was put back; **its absence is a stop** |
| end | `poll done writes=<n>` | **the number of write attempts**. `REFUSED=<n>` after it means the guard refused a write to a read-only window: a driver bug, **stop** |
| footer | `SPIKBD: RUNNING <s> S (ESC ENDS THE ECHO)` during the run; `SPIKBD: DONE, HOLDING <s> S` for 20 s; `SPIKBD: DONE` | |
| failure | `<error> <step>`, error one of `timeout fifo crc frame proto unsupported desc regmap notready badparam` | which step failed and how: this is a result; photograph it |
| nothing probed | `poll refused: node not usable (...)`, `poll refused: register rows unmeasured (ASM, usable=false); no access`, `poll refused: spi3 or the enable-pin window is not read/write in this mode; no access`, `badnode <status>`, `mode irq: ...` | the driver touched nothing; photo and stop |
| not reached | `SPIKBD: no node` (debug console only) | `wel2.spi` was off; no block, no hold |

The layer's own lines (from the ticker and the panel) before the guest starts: `SPI win spi3 ... RW`, `SPI win pinctrl_ap ... RW`, `SPI win pinctrl_nub ... RO`; **any other combination is a stop** (a wrong mode or a swapped role from G1) [verified: TEST-STRATEGY S2].

**G2 PASS** = `ctrl-init ok`, `reset ok`, all four `disc ... ok`, at least one `desc kbd 0x<len> ok`, `idle ok`, `RESULT OK` in the pinned block, no `REFUSED`, no layer halt, **no `FALLBACK` line**; `iface-info` / `report-desc ok` may be replaced by `skipped` lines for optional interfaces. **G3 PASS** = the typed phrase appears on the `typed` line **100 of 100** keystrokes on a documented attempt (one run is the first measurement; the 100-of-100 criterion needs repeated attempts, so a first G3 run is graded "first attempt" only) [verified: TASKS G3 criterion].

## Abort rules (stop, photograph, power off; no retry the same day)
- A hang or a reset with **no** `SPIKBD:` line: power off, record the last layer ticker line.
- A layer halt with `unhandled guest data abort` (record IPA, ESR, ELR): a write to a window mapped read-only, or a fault in the firmware's mapping code [hypothesis].
- Any `FATAL`, any `REFUSED=<n>`, a missing `idle ok`, any `ready stuck low: <n> bad or empty packets in a row` (now after 2 s of only bad or blank packets), or a display that goes black or garbled during the run (the pin write may have hit another pin, R-6).
- Two unexplained SoC resets on one step: stop; Marco decides (RISKS section 3).
- Any request for a command that is not in this file.

## Photo lines
1. The loader terminal: `SPI power check`, `boot arguments`, `handed over`, the host's `exit=`.
2. The layer ticker lines with `wel2.spi` and `SPI win` (three of them: `RW`, `RW`, `RO`).
3. At least **four sharp photos of the `SPIKBD:` block over the 60 s of the echo** (the footer second counter in frame), read each value on more than one photo.
4. A photo of the screen **while a key is held** and one after typing the phrase, `typed ...` readable.
5. The last screen of the hold (`SPIKBD: DONE`).

Name `HHMMSS-spikbd-g2-<what>.jpg` (or `-g3-`) in `$HOSTDIR/work/photos/`; list and hash on the host **before any power off** (`ls -l`, then `shasum -a 256 ... | tee -a "$HOSTDIR/work/photos-manifest.txt"`), store under `$WATARI_DATA/hw-photos/<date>-spikbd-g2/` [verified: `m3a-day6.md` section 0b].

## After the day
- Read every `.txt`, log and photo note **before** copying any of it into the repository: serial numbers, MAC addresses, the serial device name, any identifying value. Key-report content is the typed test phrase only.
- Grade the values against H-1, H-5, H-6, H-7 and R-1, R-2, R-7 (`docs/design/watari-spi-kbd/`): a register-map row becomes `HW` **only in a commit that cites the measured value**; raw packets become a fixture only after the day with a header line `hw-G2-<date>` (TEST-STRATEGY section 6). Show the table to Marco; **G4 needs its own yes and its own procedure.**
- Session diary, `docs/STATUS.md`, `docs/FAILURES.md` (F-NN) for any new failure.
- After a stop with unexplained behaviour: the next step is the written analysis, not a second run.

## Open questions for Marco (not decided in this text)
1. **Does the G2 firmware run on the M1 at all, and on which day?** (scope decision; this procedure is a draft until he says yes.)
2. Which clock values to compile in once G1 A5 and G1b are graded (macOS on the same Mac agrees with 120 MHz and 8 MHz, `re/m3a-spikbd-measurements.md`; the divider register on the M1 is not read yet).
3. Whether the later G1b run (13 words) happens before G2 (Q-5 says he accepted the risk on 2026-12-14; a day-of yes is still asked).
4. Whether a failure of the **ready** line (pin 13, nub) should be treated as a stop or as a result when `reset ok` and discovery otherwise succeed.
