<!-- SPDX-License-Identifier: MIT -->
# G1b day: `wel2.spi=probe` on the M1 (keyboard windows read-only)

> **Run on 2026-12-22 (pins only) and 2026-12-27 (13 words), both passed** (`docs/sessions/`). Kept for the record.

Status (as written before the run): **prepared 2026-12-14, commands completed 2026-12-16 (N-2, N-4, N-5 merged); NEVER RUN ON HARDWARE.** Gate **G1b** of `docs/design/watari-spi-kbd/` (TASKS section 1, K-16). Writing this approves nothing: **Marco's go of the day is required**, and the G1 day (`m3a-spikbd-g1-readonly.md`) must have passed. Facts are tagged **[verified: source]** or **[hypothesis]**. Talk to Marco in Italian.

## What exists now (checked 2026-12-16; re-check against the bundle on the day)
| Piece | State |
|---|---|
| Layer `spi-windows`: tokens `wel2.spi=probe`, `wel2.spi.gate=G1b`, `wel2.spi.powered=`, `wel2.spi.layout=` | **merged (N-2)**; the SPI window modes are host-tested and bench-tested on QEMU only [verified: `ralph/PROGRESS-kbd.md` N-2, N-5]; never on the M1 |
| Loader: `--spi probe --gate G1b`, the read-only PMGR power check (exit 2 before anything is sent), the tokens added by the loader, refusal of hand-written `wel2.spi*` in `--args` | **merged (N-4 / K-6)** [verified: `tools/m3a/watari-load.py --help`, `tools/m3a/test_spi_load.py`] |
| EDK2 test firmware with `WatariSpiKbdProbeDxe`, a result block that stays on the screen during a 20 s hold (lesson of F-46) | **built (N-4)**: `tools/build-edk2-m1.sh --bgr8 --spikbd` (pin levels only: the first run) or `--bgr8 --spikbd --spikbd-words` (the 13 words: the later run). Every `--spikbd` build also needs `WATARI_M1_SPIKBD_REFCLK_HZ` and `WATARI_M1_SPIKBD_BUS_HZ` (no default; `WATARI_M1_SPIKBD_INPUTS_MEASURED=1` only for measured values). The bundler takes it only with `WATARI_M1_SPIKBD_OK=1`. The bundle folders, firmware hashes and the bundle hashes are in `m3a-day6-keyboard.md` |
| `ehw4.py` in the bundle (S1) | **shipped by the bundler since 2026-12-16** (with `ehw3.py`, `ehw2.py`, `spi_power.py`, `usb_power.py`); preflight asks for them in a keyboard bundle |
| Window table: the nub pin controller address (0x23d1f0000, length 0x4000) is in the layer table | from the Linux device tree, facts only [verified: `docs/design/watari-spi-kbd/DESIGN-STATUS.md`, N-2 update]; **G1 must confirm it against the ADT first** |
| Pin numbers and roles | enable pin 195 on the AP controller, ready pin 13 on the nub controller (public DTS); **G1 A3 must confirm them** [hypothesis H-5] |
| Bench checks S1, S2, S3, S9 of TEST-STRATEGY | "bench-consistent" on the N-5 bench [verified: `ralph/PROGRESS-kbd.md` N-5]; this is not hardware evidence |

**Never work around a missing piece** by typing `wel2.spi...` tokens into `--args`: the loader refuses it, and doing it by any other route would skip the power check, and a read of an unpowered block can hang the SoC.

## What this step does and does not do
- The layer maps `spi3`, `pinctrl_ap` and `pinctrl_nub` into the guest **read-only** (Device-nGnRnE) and describes them in `/watari-spi-kbd` in the guest FDT. A guest write there halts the layer with a panel dump (ARCHITECTURE section 4).
- The EDK2 probe reads only the words compiled into its list, never the FIFO data ports (`pop_regs`), and prints `offset=value` (DESIGN-IN-THE-SMALL section 5).
- **It writes nothing** to SPI3 or to a pin. "Read-only" still rests on assumed offsets: a wrong offset could be a FIFO pop or a read-to-clear [hypothesis H-1, H-11].
- **Not done:** PMGR writes. **Powering the SPI3 power domains is its own gate (Q-4) and is never done by this procedure.** No enable-pin pulse, no SPI transfer, no discovery (that is G2).

## The word list (decided and written down before the day)
1. **First run** (firmware built without `--spikbd-words`; the manifest says `spikbd_words=0`): pin levels **plus only the words G1 confirms** (an ADT `reg` size or a G1 value showing that the offset is meaningful; RISKS R-3). G1 reads no SPI3 register, so if G1 confirms no offset, **the first run reads pin levels only.** A window size alone does not confirm a register.
2. **Later run** (firmware built with `--spikbd-words`, manifest `spikbd_words=1`): the remaining whitelist words. They need Marco's explicit acceptance of the residual risk. Marco accepted it on 2026-12-14 [verified: DESIGN-STATUS Q-5]; still ask for the go of the day, naming the list, after he has seen the first run.

Even a pin level rests on an assumed pin register layout [hypothesis H-5]. The list of each run goes in the session diary before the jump, and the build manifest must match it.

## Rules (safety and abort)
1. **Backup first (absolute rule, `CLAUDE.md`):** Time Machine finished today, confirmed by Marco in chat, before any build, download or hardware step. Firmware and bundle are built on Marco's Mac from local sources.
2. The data disk is never attached to the M1. macOS and recovery are never touched.
3. The loader is the only program that talks to the target. Show every command before running it.
4. **One step per power cycle:** S1 (G1 power state again), S2 (preview, no jump), S3 (first run) each on a fresh m1n1 boot; the later run is another power cycle.
5. No RAM post-mortem (`m1-dram-not-retained`): the screen and the photos are the evidence.
6. No retry on the same day after a hang, halt or unexplained reset.

## Changed 2026-12-27: pin function words (both runs)
Written and host-tested, **not run on the M1**. **Use only the `day7c-spikbd-*` bundles**: older ones do not print these lines. Both runs now also read `pinctrl_ap` +0xb8, +0xbc, +0xc0, +0xc4 (SPI3 pins 46-49), after the two pin lines and before the words; still `writes=0`. These four reads are of documented GPIO registers [hypothesis: same layout as the two pin registers already read, H-5].

| Line | Meaning and what to do |
|---|---|
| `SPIKBD: probe pinfunc 46 0x0b8=0x<value> ok` (and 47 0x0bc, 48 0x0c0, 49 0x0c4) | raw register and verdict; bits 6:5 must be 1 |
| `SPIKBD: probe pinfunc ok` | the boot chain routed SPI3. Grade it and go on to G2 as planned |
| `... WRONG` on a pin, then `SPIKBD: probe pinfunc WRONG: want bits 6:5 = 1, SPI3 pins not as expected` | **G2 would refuse.** Photo the four values and stop. Writing the pin function is a new write and needs Marco's decision first |
| `... =0xffffffff WRONG` | the register did not answer: stop, same as above |
| `SPIKBD: probe pinfunc WRONG: no window of pinctrl_ap` | the FDT node has no AP pin window: layer or role problem; stop |

**G1b passes only if `SPIKBD: probe pinfunc ok` was seen on the M1.** Any `WRONG`: stop, **no G2**. Before the run: the bundle manifest's `commit=` contains `3eb2271` (on the Mac: `git merge-base --is-ancestor 3eb2271 <commit>` exits 0).

The panel of G1b is unchanged: the lines in order, at most 24 (the 13-word run fills all 24), nothing scrolls away. The pinned block belongs to G2 (`m3a-spikbd-g2.md`).

## S1: power state again (runnable with the G1 files)
On the host, run the "Host setup" block of the G1 procedure (again after every boot of the target; `cd` into the bundle folder of this day instead of `work/spikbd-g1`: the bundle carries `ehw4.py`, `ehw3.py` and `ehw2.py` together), then:
```sh
cd "$HOSTDIR/work/day7c-spikbd-g1b"          # the same folder for every step of this day
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw4.py --step A1 2>&1 | tee "$HOSTDIR/work/photos/ehw4-g1b-pmgr-$(date +%H%M%S).txt"
echo "exit=${pipestatus[1]}"
```
Go on only with `exit=0` and `powered mask ... | 0xf`. Anything else: stop; powering a domain is Q-4's gate, not this day's.

## S2 and S3: preview and run
Bundle folder on the host: `$HOSTDIR/work/day7c-spikbd-g1b` for the **first run (pin levels only)**, `$HOSTDIR/work/day7c-spikbd-g1b-words` for the **later run (13 words)**; the inside of each is a `bundle/` folder copied as described in `m3a-day6-keyboard.md`. Firmware inside: `WATARI_M1_EFI.fd`. Never run the later run from the first run's folder or the other way round: the word list is compiled into the firmware.

```sh
cd "$HOSTDIR/work/day7c-spikbd-g1b"
shasum -a 256 -c SHA256SUMS
# S2a: no device. Prints every proxy call and the boot arguments; the PMGR gates are all reported ACTIVE in a dry run.
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi probe --gate G1b --dry-run --args wel2.hold=1 | grep -E 'boot arguments|SPI power'
# S2b: preview on the device. Reads (never writes) the PMGR gates of the keyboard blocks, writes RAM only, NEVER jumps.
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --spi probe --gate G1b --m1n1 "$HOSTDIR/work/m1n1-main"
# S3: the jump. Fresh m1n1 boot first (the preview above is its own power cycle's step), the stopwatch video running, Marco's "go" in chat.
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi probe --gate G1b --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: every option above is in `watari-load.py --help`; the dry run of this exact S2a shape was run on 2026-12-16 against a day-6 bundle with the loader of this tree and printed the line quoted below; `--go` is the same switch day 6 uses for the USB jump.] `--spi probe` needs `--gate G1b`, needs `--edk2`, and is refused together with `--usb`; the loader adds `wel2.spi=probe`, `wel2.spi.gate=G1b` and `wel2.spi.powered=` itself, and adds `wel2.spi.layout=` only if the ADT gives a layout code (the property name is not known before G1: today none is sent) [verified: `tools/m3a/spi_power.py` `LAYOUT_PROP = None`].

Boot arguments the dry run (S2a) must show, tail compared (the `wel2.guest=` address comes from the allocator and differs on the device):
```text
boot arguments: "wel2.cpuif=trap wel2.guest=0x846000000 wel2.abi=fdt wel2.gfdt=build wel2.fb=band wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf wel2.hold=1"
```
- `powered` bits: 0 `spi3`, 1 `sio` and `sio_cpu` both, 2 `spi_p`, 3 `gpio` (the pin controllers) [verified: `tools/m3a/spi_power.py`]. A mask other than `0xf` is never sent: the loader **exits 2 before sending anything** if a block is not ACTIVE.
- The whole string stays under 250 characters (the layer reads at most 255) [verified: `watari-load.py` `BOOTARGS_MAX`]; this one is about 170.
- The S2b preview prints the same `SPI power check: PASS, wel2.spi.powered=0xf` line from real PMGR reads, and a `boot arguments:` line with only `wel2.hold=1` (a D0 preview passes no `wel2.*` tokens because it does not jump) [verified: dry run of 2026-12-16].
- If the dry run, the preview or the jump prints anything different (another mask, a missing `wel2.spi.gate=G1b`, `exit 2`), stop: no edit of a command on the day.

Before S3: fresh m1n1 boot, stopwatch video running, Marco's "go" in chat. S2b and S3 may be one power cycle only if Marco says so: the default is **S2b, then power cycle, then S3**.

## Expected and abort
| Where | Line | Meaning |
|---|---|---|
| layer log / ticker | `SPI win <name> <pa> <len> RO`, three of them | what the guest may read; any `RW` = **stop**, wrong mode |
| screen, during the hold (a block in the bottom rows, repainted) | `SPIKBD: probe start (reads only), words=pins` (or `words=all`) | which run this is; must match the manifest |
| screen | `SPIKBD: probe pin enable 195 pinctrl_ap level=<0\|1>` and `... ready 13 pinctrl_nub level=<0\|1>`, each followed by `SPIKBD: probe pinreg <enable\|ready> 0x<off>=0x<value>` | the pin levels and the raw pin registers (H-5, pin layout rows); a pin register that reads all ones shows `FAIL timeout` instead of a level |
| screen, `words=all` runs only | 13 lines `SPIKBD: probe 0x<offset>=0x<value>` (offsets 000 004 00c 030 10c 130 134 138 13c 150 154 160 168) | a measurement; all ones or all zeros is also a result. A first run prints `SPIKBD: probe words none (pins only run)` instead |
| screen | `SPIKBD: probe done writes=0` | **the number counts every write ATTEMPT, forwarded or refused; any value but 0, or a `REFUSED=<n>` suffix, is a driver bug: stop** (the guard refuses writes in probe mode; none reaches the hardware) |
| debug console / layer ticker only, not on the screen | `SPIKBD: no node` | `wel2.spi` was off: nothing was probed, no block, no hold |
| screen | `SPIKBD: badnode <status>`, `SPIKBD: mode irq: ...`, `SPIKBD: probe pin ... absent`, `SPIKBD: probe pin ... FAIL <err>` | nothing (more) was probed; photo, stop |

**Abort:** a hang or reset with no `SPIKBD:` line (power off, record the last ticker line); a layer halt with `unhandled guest data abort` (record IPA, ESR, ELR; a fault on a read-only window may come from the firmware's mapping code, not the probe [hypothesis]); any unexpected `FATAL`. After an unexplained reset, repeat S1 before anything else. Two unexplained SoC resets on one step: stop, Marco decides (RISKS section 3).

## Photo lines
1. The boot ticker with the `wel2.spi` and `SPI win` lines.
2. At least four sharp photos of the `SPIKBD:` block spread over the hold; read each value on more than one photo.
3. The final screen.
4. Host terminal: S1 output, loader output, `exit=`.

Name `HHMMSS-spikbd-g1b-<what>.jpg` in `$HOSTDIR/work/photos/`, list and hash them before any power off (as in the G1 procedure), store under `$WATARI_DATA/hw-photos/<date>-spikbd-g1b/`.

## After the day
Before copying any `.txt`, log or photo content into the repository, read it through for identifying data (serial numbers, MAC addresses, the serial device name).

Grade each value against H-1, H-2, H-5 and H-7 in `re/m3a-spikbd-measurements.md`; a register-map row becomes `HW` only when a measured value confirms it (DESIGN-IN-THE-SMALL section 1). Show the table to Marco. **G2 (the first writes) needs its own yes and its own procedure.**
