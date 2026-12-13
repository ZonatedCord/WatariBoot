<!-- SPDX-License-Identifier: MIT -->
# M3a day 6: soak again, G1 again (F-45), G1b with the F-46 firmware, G2 (DWC3 host init, no Run/Stop)

Status: **prepared 2026-12-13, never run on hardware.** The day runs on Marco's own M1 (13", j293). Who drives m1n1 (Ciani's Mac or Marco's) is decided on the day; this text says "the host". Repository text is English; **talk to Marco in Italian.** Claims are tagged **[verified: source]**, **[hypothesis]** or **[check]** (a name or command to confirm on the day). Items that depend on the 2026-12-13 night tasks are marked **(added 2026-12-13, see PR)**: check them against the merged code before the day. Where this text disagrees with `docs/procedures/m3a-day5-ciani.md`, `m3a-monday-runbook.md` or `m3a-usb-g1b.md` for a rung they describe, those win. The day-5 text is the model: it explains the gates, the photo discipline and the exit codes in more detail.

Sources: `m3a-day5-ciani.md` (sections 0, 1, 2, 4), `m3a-usb-g1b.md`, `docs/sessions/2026-12-11-marco-01.md` (G2 plan), `2026-12-11-ciani-01.md` (day-5 results), `ralph/PROGRESS-g2.md` (G2-1 choices), `docs/design/watari-usb/TEST-STRATEGY.md` (row G2), `tools/m3a/` (`monday.py`, `watari-load.py`, `ehw3.py`, `usb_power.py`, `build-m1-payload.sh`).

## One-page checklist (tick in order; stop at the first failed item)

| # | Item | Time |
|---|---|---|
| A | Time Machine backup finished **today**, confirmed by Marco in chat | 0 |
| B | Marco's explicit **go of the day** for this procedure, and a separate go for **each jump** (steps 1, 3, 4) | 0 |
| C | Bundles built, `shasum -a 256 -c SHA256SUMS` OK on both Macs, `monday.py preflight` PASS, hashes equal to `<from PROGRESS G2-8>` | 20 min |
| D | Disk "Arthur Fonzarelli" NOT connected to the M1; macOS booted once since the last forced power-off; brightness at maximum; camera ready; rung E PASS | 15 min |
| 1 | The soak again: W2, 8 cores, 20 min | 1 h 15 |
| 2 | G1 again: `ehw3.py --ctl 1`, then `--ctl 0` (read-only, no jump) | 40 min |
| 3 | G1b again, controller 1, F-46 firmware | 50 min |
| 4 | **G2**, controller 1, receiver plugged before boot | 50 min |
| 5 | Collect, zip, store | 20 min |

Between jumps: power off (hold about 10 s), boot macOS once, boot m1n1 again. **One change per power cycle.** Plan a full day. Steps 1, 3 and 4 each need their own jump go.

**Not on this day:** G3 (`--usb dma`; the loader refuses it anyway), any DART write, any PHY or PMGR write, any `USBCMD` write (Run/Stop, HCRST, INTE), no ring, no xHCI registered with the guest, no Windows install, no disk access (NVMe, ANS, USB stick), no internal-keyboard work, no RAM post-mortem (DRAM is not retained, memory `m1-dram-not-retained`), no `m1n1.setup`, no downloads or installs on any Mac.

## 0. Before (nothing starts until all are true)

1. **Backup (absolute rule, `CLAUDE.md`).** Marco confirms in chat that Time Machine finished today. Only then `python3 monday.py confirm backup --by Marco --note "Time Machine finished <date>, confirmed by Marco in chat"`. Ask: *"Marco, conferma che il backup Time Machine di oggi e' completato e verificato. Senza il tuo si', non parte niente."* [verified: day 5 section 0, runbook section 1]
2. **Marco's go of the day** in chat, naming G2. A G2 go given on another day does not carry over; the 2026-12-11 plan is a proposal [verified: marco-01 diary].
3. **Hard rules:** the data disk is never connected to the M1 or to the cable in use; macOS and recovery are never touched; nothing is downloaded or installed; photos, video and the UART (if present) are the only evidence.
4. **Bundles** (built on Marco's Mac by G2-8; nothing is built or downloaded on the day). Hashes: `<from PROGRESS G2-8>`. Suggested names, to replace with the real ones from PROGRESS **(added 2026-12-13, see PR)**:

   | Bundle | Folder (suggestion) | Firmware (copied as `WATARI_M1_EFI.fd`) | Used by |
   |---|---|---|---|
   | 1 soak | `$WATARI_DATA/m3a-payload-d6` | `WATARI_M1_EFI-bgr8.fd` (j293, bgr8=1, no tag, `dirty=0`) + `winram/winram.img` | step 1 |
   | 2 G1b | `$WATARI_DATA/m3a-payload-g1b-f46` | `WATARI_M1_EFI-bgr8-usbprobe-f46.fd` (usbprobe=1, tag f46) | step 3 (and step 2) |
   | 3 G2 | `$WATARI_DATA/m3a-payload-g2` | `WATARI_M1_EFI-bgr8-usbhost-g2.fd` (usbhost=1, tag g2) | step 4 |

   [verified: firmware names and the build flags from the task text and `WATARI_M1_BUILD_TAG=f46 tools/build-edk2-m1.sh --usbprobe --bgr8` in the marco-01 diary; `--usbhost` and its bundler guard are **(added 2026-12-13, see PR)**.] The bundler refuses a test firmware unless it is allowed on purpose (`WATARI_M1_USBPROBE_OK=1` for usbprobe [verified: `build-m1-payload.sh` line 115]; the usbhost variable name is **[check]** in `build-m1-payload.sh`). **Never mix firmwares:** the test firmwares are never in bundle 1, and neither test firmware is a fallback. The layer is built from the tree of G2-8; write the layer and the three firmware SHA-256 prefixes in the notes.
5. **Per bundle, on the host:** `shasum -a 256 -c SHA256SUMS` all OK, then
   ```sh
   source ~/WatariBoot-host/env.sh                       # or Marco's own env on his Mac: source tools/env.sh
   export MONDAY_OUT="$HOSTDIR/work/monday-day6"         # NEW results folder for this day
   export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)            # only once the target is in m1n1 proxy mode
   [ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
   python3 monday.py preflight                           # run from inside the bundle folder
   ```
   [verified: day 5 section 0.6; `monday.py preflight` defaults to the bundle it sits in, `--bundle DIR` also exists.] PASS: preflight PASS and the printed hashes equal `<from PROGRESS G2-8>`. **Doubt [check]:** the preflight "firmware manifest" item requires `build_tag` empty and `model=j293` (`monday.py` cmd_preflight); bundles 2 and 3 carry tags (f46, g2), so that single item may print FAIL for a reason that is expected. If it is the only FAIL, show it to Marco; do not edit the script on the day.
6. **Rung E (read-only inventory), from bundle 1:** `python3 monday.py rung E`, read `ehw2-out.txt`, then `python3 monday.py verdict E PASS --note "<what you read>"` [verified: day 5 section 1.1]. FAIL if a coprocessor/SART buffer overlaps the RAM-disk, layer or EDK2 plan: stop, Marco decides. E is a hard gate for the W-rungs.
7. **Camera:** a stopwatch in frame for every jump; a paper note with the clock time next to the panel for the soak.

## 1. The soak again (about 1 h 15)

**Goal.** Redo what day 5 did not finish (evidence ended at 10:38 [verified: ciani-01 diary]): 8 cores, Setup page, 20 minutes. Bundle 1.

```sh
python3 monday.py confirm image-ok --by Marco --note "pre-approved 2026-11-15, docs/decisions/2026-11-15-marco-monday.md"   # [check] that Marco repeats it today
python3 monday.py rung W1a --force-gate "D0-D4 passed on 2026-11-17, recorded in docs/sessions/2026-11-24-ciani-01.md"      # 64 MiB rate test, no jump; Marco's yes first
python3 monday.py verdict W1a PASS --note "<MB/s, read-back identical>"
python3 monday.py rung W2 --marco-go --force-gate "D4 passed 2026-11-24 (W2 PASS) and 2026-12-11; W1c-e1 not run today"
```
[verified: `monday.py` `rung("W2")` gates: backup, image-ok, E, W1a PASS, D4 PASS, W1c NONE/PASS, rate OK; the `--force-gate` text is the day-5 one adapted. **[check]** whether `rate OK` needs a `confirm` or a `verdict` line as on day 5, and whether W1c NONE passes without the e1 run. Gates backup, image-ok, E are hard; D4 and W1a are soft: bypass only after Marco's yes.] The loader command behind W2 is `--rung D2 --edk2 WATARI_M1_EFI.fd --ramdisk winram/winram.img --fb band --go --cpuif trap-notc --smp --args wel2.hold=1` [verified: `monday.py`].

- Video with the stopwatch from the loader line `kboot_boot(0x...)` (T0). Marco's "go" in chat before the command.
- From the moment the driver page appears start a timer. **Photos at 0, 5, 10, 15 and 20 min:** one sharp photo of the whole panel and one of the band rows, with the clock note in frame.
- **At the 20-minute mark, two photos 30 s apart** of the band rows to read `CATCH N` growing.
- **PASS:** after 20 min the screen is alive and unchanged: `CATCH N` grows between the two photos, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, `CPU_ON OK 7 REF 0 UP 01234567` (or the fallback evidence of day 5 section 1.3), colours right, no reset, no stop code, `UP` list unchanged [verified: day 5 sections 1.3, 1.4].
- **FAIL / abort:** frozen counters, a stop code (photograph all four parameters), a layer `FATAL`, a reset. Photograph first, record the minute, power off. A FAIL here does not stop step 2, which needs no jump; steps 3 and 4 only with Marco's go.
- After: `python3 monday.py verdict W2 PASS|FAIL|ABORT --note "..."`, then power off (hold about 10 s), boot macOS once.

## 2. G1 again with the fixed `ehw3.py` (about 40 min, no jump)

Validates the F-45 fix on the real ADT: the bundled `ehw2.py`/`ehw3.py`/`usb_power.py` replace the host patch of day 5 [verified: marco-01 diary, F-45]. **Read-only:** the proxy is wrapped by `ReadOnlyProxy` (only `read32`, `set_exc_guard`, `get_exc_count`) [verified: `tools/m3a/README.md`]. Fresh m1n1 boot, no previous jump in this boot. Run it from the bundle you have open (bundle 2 or 1); **use the bundled script, not a patched copy.**

```sh
cd "$HOSTDIR/work/m3a-payload-g1b-f46"                    # or the bundle folder of the day
[ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
python3 -I ehw3.py --ctl 1 --dry-run                      # no device: prints the plan; compare with tools/m3a/testdata/ehw3-dry-run-ctl1.txt
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json" 2>&1 | tee "$HOSTDIR/work/photos/ehw3-ctl1.txt"
echo "exit=${pipestatus[1]}"                              # zsh; in bash: set -o pipefail first, then echo $?
```
Then the same with `ctl0` in the dry run, `--ctl 0`, and the two file names. **`--ctl 1` first, then `--ctl 0`** [verified: day 5 section 2.1; options `--ctl`, `--step`, `--dry-run`, `--out` from `ehw3.py` argparse]. The proxy cable is on controller 0 (live DSTS on day 5 [verified: ciani-01 diary]).

- **Expected [verified: day-5 results, same hardware]:** exit 0 on both, about 85 reads, 0 faults, M0 power table all ACTIVE, DART CONFIG lock=0, bypass_supported=1, STREAMS_ENABLE 0xffff, TCR 0x80080, verdict `CanSetBypass`, DWC3 GSNPSID 0x33313130, GCTL 0x30c12004 (device mode) on ctl0. Whether ctl1 reads the same GCTL is **[hypothesis]**. A different value is a measurement, not a failure.
- **What validates F-45:** no `TypeError 'Container' object...` and no "have no PS register" line, exit 0 without a patched script. **If exit 2 returns with those messages, F-45 is not fixed:** keep the `.txt`, do not patch on the day, tell Marco; steps 3 and 4 then wait (their loaders use the same gate resolution).
- **Exit codes [verified: README ehw3]:** 0 = done (the `.txt` and `.json` exist, the verdict line is present). 1 = no proxy (check the cable and `M1N1DEVICE`; nothing touched). 2 = a block refused or a hard stop (keep the `.txt`, no retry with edits, tell Marco; the other controller can still be tried). 3 = a read faulted: **stop, power-cycle, do not repeat the same read**; the last `[read]` line is the cause; no JSON.
- **Save:** both `.txt` and both `.json` (and the `.txt` of any run that ended 2 or 3); a photo of the terminal with the verdict line and the exit code. Never the device name or serial numbers in anything shown.

Then: power off (hold about 10 s), boot macOS once, boot m1n1 again.

## 3. G1b again with the F-46 firmware, controller 1 (about 50 min)

Source `docs/procedures/m3a-usb-g1b.md` (wins). Needs step 2 done and **Marco's go for this jump**. Bundle 2 (`WATARI_M1_EFI-bgr8-usbprobe-f46.fd`). **Goal:** read `can-set-bypass` **steady**, on several photos, because day 5 read it from one video frame (F-46) [verified: marco-01 diary]. The F-46 firmware paints a result block into the bottom rows of the guest framebuffer, repainted ten times a second for the 20 s hold [verified: marco-01 diary].

```sh
cd "$HOSTDIR/work/m3a-payload-g1b-f46"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --m1n1 "$HOSTDIR/work/m1n1-main"        # preview: reads 3 PMGR gates, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: options `--rung`, `--edk2`, `--fb`, `--usb`, `--usb-ctl`, `--dry-run`, `--args`, `--go`, `--m1n1` in the `watari-load.py` argparse; command shape from `m3a-usb-g1b.md` and day 5 section 3.] Controller 1 because the proxy cable is on controller 0 [verified: ciani-01 diary]. Dry run expected: `boot arguments: "... wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.hold=1"`, under 250 characters. The loader **exits 2 before sending anything** if a block is not ACTIVE: do not jump, back to step 2, tell Marco. Fresh m1n1 boot before the jump; stopwatch video; Marco's "go".

- **Expected:** layer lines (`wel2.usb = probe, controller 1`, `powered mask = 0x7`, three `USB win ... RO`, `stage-2 tables used before/after`) and, on screen for about 20 s, the `USB:` block: `USB: probe ctl=1 powered=7 read-only`, `USB: dartK ...` for K = 0, 1, **`USB: dart verdict can-set-bypass (both DARTs, enabled streams)`**, `USB: dwc3 id=0x33313130 ... mode=...` [verified: g1b procedure; the id value is the day-5 GSNPSID, and the bypass/verdict lines of the F-46 block are the F-46 design, not yet seen on the M1: **[hypothesis]**].
- **Photos:** at least **four sharp photos spread over the 20 s hold** (first second, then every 5 s, plus the footer countdown), the ticker lines during boot, the final screen. Read the verdict line on **more than one photo**.
- **PASS:** the verdict reads `can-set-bypass` on at least three photos, no `FATAL`, no `not-read`.
- **Abort:** a hang or a reset with no `USB:` line; a layer halt with `unhandled guest data abort` (record IPA, ESR, ELR); any unexpected `FATAL`: photo, stop, power off. **No retry the same day;** after any reset not explained by the protocol repeat step 2 for controller 1 before anything else. A verdict other than `can-set-bypass` is a result (it differs from G1 and from day 5): Marco decides whether G2 goes on.

Then: power off (hold about 10 s), boot macOS once.

## 4. G2: DWC3 host init on controller 1, device plugged before boot (about 50 min)

**What it is.** The layer maps the DWC3 window of controller 1 read-write and the two DART windows read-only; the EDK2 test driver `WatariDwc3HostInit` resets the core, sets host mode and reads back, checks `USBSTS.HCH = 1`, reads `HCSPARAMS1`, `HCCPARAMS1` and every `PORTSC`. **`USBCMD` is never written** (no Run/Stop, no ring, no xHCI registered). No PHY windows (decision Q-2: G2 starts without them), no FLADJ/GSBUSCFG step [verified: `ralph/PROGRESS-g2.md` G2-1 choices 1-3]. All of this is **(added 2026-12-13, see PR)**: confirm against the merged G2-2/G2-3/G2-4 before the day. Needs steps 2 and 3 done and read, and **Marco's separate go for G2**. Bundle 3.

**The device.** Marco's **wireless mouse receiver (not Logitech)** in a **USB-C to USB-A adapter** (Marco has no USB keyboard) [verified: Marco's instruction, `docs/design/watari-usb` notes]. Plug it **before the boot of this power cycle** and keep it plugged through macOS and m1n1, in the port of **controller 1, not the port with the host cable**. Which physical port is controller 1 is **[hypothesis]**: use the port that is not the cable's, as day 5's G1b did, and note which one. Whether the port supplies VBUS without the PD controller is exactly what TEST-STRATEGY USB-J asks [hypothesis]: if the receiver shows no power (no light, if it has one), that is the result.

```sh
cd "$HOSTDIR/work/m3a-payload-g2"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --m1n1 "$HOSTDIR/work/m1n1-main"        # preview, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: `--usb`, `--usb-ctl`, `--dry-run`, `--args`, `--go`, `--m1n1` exist in the current argparse; **`--usb host` and `--gate G2` are (added 2026-12-13, see PR)**: today's loader refuses `host` (`watari-load.py` around line 1022). The loader adds `wel2.usb=host wel2.usb.gate=G2` and the `wel2.usb.powered` mask itself after the read-only ADT power check; **hand-written `wel2.usb*` tokens in `--args` are refused** (never type one), and `--usb dma` is refused always.] Dry run expected: `boot arguments: "... wel2.usb=host wel2.usb.ctl=1 wel2.usb.gate=G2 wel2.usb.powered=0x7 wel2.hold=1"`, under 250 characters; token order is **[hypothesis]**. Abort before the jump on: a `wel2.usb=dma` token, a missing gate token, a missing mask, exit 2 from the power check. Fresh m1n1 boot, stopwatch video, Marco's "go", then the jump.

**Expected on the layer ticker/UART:** `wel2.usb = host, controller 1`, `powered mask = 0x7`, `USB win dwc3 ... RW`, `USB win dart0/dart1 ... RO` **(added 2026-12-13, see PR)**.

**Expected on the screen (F-46 block, about 20 s hold):**
| Line | Meaning |
|---|---|
| `USB: dwc3 host ok` | init finished: core reset, host mode read back, `USBSTS.HCH=1` |
| a line with `HCH=1` | the xHCI is halted, as it must be (R/S = 0) |
| `HCSPARAMS1=<hex>` and `HCCPARAMS1=<hex>` with `AC64` | port count, 64-bit addressing (AC64 is the design expectation) [hypothesis] |
| one `PORTSC` line per port | `CCS`, `PED`, `PLS`, speed per port |
| ideally one port with `CCS=1` | the receiver shows as connected [hypothesis until seen] |

**Failure lines:** `USB: dwc3 host FAIL <reason>`, reason one of `unsupported gsnpsid`, `timeout dwc3-reset`, `devfault gctl`, `timeout xhci-ready`, `devfault usbcmd` [verified: task G2-4 text; `devfault usbcmd` means USBCMD did not read R/S=0 and INTE=0 after the reset, `PROGRESS-g2.md` choice 3]. Photograph the exact reason; it is the result.

- **No enumeration happens in G2:** USBCMD is never written, so the receiver can only show as connected in `PORTSC`; it will not enumerate and the mouse will not move [hypothesis until seen]. `CCS=0` on every port is a valid result (VBUS or PHY not up without tipd or PHY work, USB-J) and goes to Marco; it is **not** a failure of the step.
- **PASS:** `dwc3 host ok`, a `HCH=1` line, `HCSPARAMS1`/`HCCPARAMS1` readable, at least one `PORTSC` line, no `FATAL`, no reset; read on **several photos** during the hold. `CCS=1` is the good outcome, not the criterion.
- **Photographs:** the stopwatch video of the jump; the ticker lines during boot (a photo every few seconds); **at least four sharp photos across the hold** of the whole block, one close-up of the `PORTSC` and `HCSPARAMS` lines; the final screen; the loader console log; the UART if connected. A note of which physical port held the receiver.

### 5. Abort rules (for steps 3 and 4)
- **A reset or a hang:** record the photo and the time, **stop**. Power off (hold about 10 s), boot macOS once, then **G1 again (step 2) before anything else.** No retry of G2 the same day [verified: TEST-STRATEGY row G2].
- **A layer `FATAL`, an `unhandled guest data abort` or any permission-fault line:** photograph it (IPA, ESR, ELR if shown), stop, power off. A fault on a DART window means the guest wrote into a read-only window: do not repeat.
- **A hang with no `USB:` line:** stop the day's USB work; likely a block that lost power between the loader's check and the first access [hypothesis, as G1b].
- **Nothing on this day starts G3.** `--usb dma` is refused by the loader and by the layer; G3 needs the DART verdict, the isolation acceptance and Marco's separate yes.

## 6. End of day: what to bring back and where it goes

**Zip as `m3a-day6-results.zip` from `$HOSTDIR`** (never serial numbers, never `prepared-fdt.dtb`, never a Microsoft binary):
- Photos and videos of steps 1, 3 and 4 (panel photos with the clock note; the `USB:` blocks; the stopwatch videos).
- `$MONDAY_OUT` (`results.md`, the logs of every rung, `ehw2-out.txt`).
- `ehw3-ctl1.txt/.json`, `ehw3-ctl0.txt/.json` (and the `.txt` of any run that ended 2 or 3).
- The loader console logs of steps 3 and 4 (no `prepared-fdt.dtb` from `--out`; it holds device data) and any UART capture.
- The notes: bundle, layer and firmware hashes, the port that held the receiver, every power cycle with its time.

**Store on Marco's Mac** under `$WATARI_DATA`, git-excluded (as day 5 section 4): `hw-photos/2026-12-<day>-m3a-day6/` and `hw-results/day6/`. Never commit photos, `ehw2-out.txt` or Microsoft content. The winram image in bundle 1 is deleted from the host after the zip is verified and Marco says OK (run any `rm` by hand; no destructive command goes into a runnable block, memory `no-runnable-destructive-commands`).

**What the results feed:**
| Result | Decision |
|---|---|
| Soak PASS (20 min) | closes the open point of day 5; 8-core Setup is the baseline |
| G1 again, no F-45 errors | F-45 validated on the real ADT; the bundled tools replace the host patch |
| G1b verdict steady `can-set-bypass` | G2 may go on; the day-5 verdict was one frame |
| G2 `host ok`, `HCH=1`, `PORTSC` | writes to the DWC3 core are safe; `CCS` answers USB-J; a failure reason points to the missing step (PHY, FLADJ) |
| G3 | **not decided here**; needs Marco's separate yes |

**End of session (project rule):** diary `docs/sessions/2026-12-<day>-<author>-NN.md` (per-step PASS/FAIL with photo names), `docs/STATUS.md`, new failures in `docs/FAILURES.md` (F-NN), token counter `python3 -I tools/token-usage.py --autore <marco|ciani>`, branch and PR to `main` (never push to `main`).
