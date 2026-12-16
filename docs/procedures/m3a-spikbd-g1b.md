<!-- SPDX-License-Identifier: MIT -->
# G1b day: `wel2.spi=probe` on the M1 (keyboard windows read-only)

Status: **prepared 2026-12-14, NOT runnable yet, never run on hardware. Needs the N-2/N-4 build.** Gate **G1b** of `docs/design/watari-spi-kbd/` (TASKS section 1, K-16). Writing this approves nothing: **Marco's go of the day is required**, and the G1 day (`m3a-spikbd-g1-readonly.md`) must have passed. Facts are tagged **[verified: source]** or **[hypothesis]**. Talk to Marco in Italian.

## What is missing today (do not start the day until all exist)
| Piece | State on 2026-12-14 |
|---|---|
| Layer `spi-windows`: tokens `wel2.spi=probe`, `wel2.spi.gate=G1b`, `wel2.spi.powered=`, `wel2.spi.layout=` | **needs N-2/N-4 build** |
| Loader: SPI power check, the option that requests probe mode, `--gate G1b`, and refusal of hand-written `wel2.spi*` in `--args` | **needs N-2/N-4 build**. Today `--gate` accepts only `G2`, and `--args` does **not** refuse `wel2.spi*` [verified: `tools/m3a/watari-load.py`] |
| EDK2 test firmware with `WatariSpiKbdProbeDxe` (`WATARI_M1_SPIKBD`), with the word list of the run compiled in, and a result block that stays on screen during the hold (lesson of F-46) | **written and built (K-8, 2026-12-16)**: `tools/build-edk2-m1.sh --bgr8 --spikbd` (pin levels only, the first run) or `--spikbd --spikbd-words` (the 13 words, the later run); never run on hardware. The bundler takes it only with `WATARI_M1_SPIKBD_OK=1`. The layer/loader side still **needs the N-2/N-4 build** |
| Window table: the nub pin controller address is in the table (t8103.dtsi) and G1 confirms it against the ADT; pin numbers and roles from G1 | needs the G1 results (K-11) |
| Bench checks S1, S2, S3 of TEST-STRATEGY, "bench-consistent" | needs the pieces above |

**Never work around a missing piece** by typing `wel2.spi...` tokens into `--args`: that skips the power check, and a read of an unpowered block can hang the SoC.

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

## S1: power state again (runnable with the G1 files)
On the host, run the whole "Host setup" block of the G1 procedure (again after every boot of the target), then:
```sh
cd "$HOSTDIR/work/spikbd-g1"
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw4.py --step A1 2>&1 | tee "$HOSTDIR/work/photos/ehw4-g1b-pmgr-$(date +%H%M%S).txt"
echo "exit=${pipestatus[1]}"
```
Go on only with `exit=0` and `powered mask ... | 0xf`. Anything else: stop; powering a domain is Q-4's gate, not this day's.

## S2 and S3: preview and run (**needs N-2/N-4 build**)
The existing part of the loader call is `--rung D0` (preview, never jumps) or `--rung D2 ... --go` (jump), with `--edk2 WATARI_M1_EFI.fd --fb band --m1n1 "$HOSTDIR/work/m1n1-main"` and `--args wel2.hold=1`, plus `--dry-run` for a run with no device [verified: these options exist in `watari-load.py`]. The design adds a request for probe mode and `--gate G1b` (PRD FR-15); **the name of the probe-mode option is not fixed**, so no runnable command is written here. The task that adds it must fill in the three commands (dry run, preview, jump) and re-check them.

The boot arguments the dry run must show, in the design's tokens (DESIGN-IN-THE-SMALL 2.5):
```text
... wel2.abi=fdt wel2.gfdt=build wel2.fb=band wel2.spi=probe wel2.spi.gate=G1b wel2.spi.powered=0xf wel2.spi.layout=<hex, only if G1 found one> wel2.hold=1
```
- `powered` bits: 0 `spi3`, 1 `sio`, 2 `spi_p`, 3 pin controllers. `ehw4` counts `sio_cpu` in bit 1 [choice of `ehw4.py`; the loader must use the same rule].
- The whole string must stay under 250 characters (the layer reads at most 255) [verified: `watari-load.py` `BOOTARGS_MAX`].
- The loader must run its own read-only power check and **exit 2 before sending anything** if a block is not ACTIVE.

Before S3: fresh m1n1 boot, stopwatch video running, Marco's "go" in chat.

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
