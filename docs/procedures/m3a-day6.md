<!-- SPDX-License-Identifier: MIT -->
# M3a day 6: soak again, G1 again (F-45), G1b with the F-46 firmware, G2 (DWC3 host init, no Run/Stop), then G3 only if G2 passes (DMA, stick read only)

> **Done on 2026-12-22.** Results: `docs/sessions/2026-12-22-marco-01.md`. Next day: `docs/procedures/m3a-day7.md`. The `day6b-*` G1 tool stops with exit 2 on the real M1 (F-54).

Status: **prepared 2026-12-13, G2 parts revised 2026-12-14 (DCTL reset), bundles rebuilt 2026-12-21 (`day6b-*`, host tools universal x86_64+arm64), G3 step added 2026-12-21 (section 4b, bundle `day6b-usbg3`), never run on hardware.** The day runs on Marco's own M1 (13", j293). The host that drives m1n1 on 2026-12-22 is an **Intel MacBook Air**; this text says "the host". **Every `day6-*` bundle built before 2026-12-21 is DO NOT USE**: its host tools are arm64-only with minimum macOS 26.0 and cannot run on an Intel Mac (F-47). Repository text is English; **talk to Marco in Italian.** Claims are tagged **[verified: source]**, **[hypothesis]** or **[check]** (a name or command to confirm on the day). The G2 loader option, the layer host mode and the test drivers are merged on `ralph/g2-night` (1444ad0). Where this text disagrees with `docs/procedures/m3a-day5-ciani.md`, `m3a-monday-runbook.md` or `m3a-usb-g1b.md` for a rung they describe, those win. The day-5 text is the model: it explains the gates, the photo discipline and the exit codes in more detail.

Sources: `m3a-day5-ciani.md` (sections 0, 1, 2, 4), `m3a-usb-g1b.md`, `docs/sessions/2026-12-11-marco-01.md` (G2 plan), `2026-12-11-ciani-01.md` (day-5 results), `ralph/PROGRESS-g2.md` (G2-1 choices), `docs/design/watari-usb/TEST-STRATEGY.md` (row G2), `tools/m3a/` (`monday.py`, `watari-load.py`, `ehw3.py`, `usb_power.py`, `build-m1-payload.sh`).

## One-page checklist (tick in order; stop at the first failed item)

| # | Item | Time |
|---|---|---|
| A | Time Machine backup finished **today**, confirmed by Marco in chat | 0 |
| B | Marco's explicit **go of the day** for this procedure, and a separate go for **each jump** (steps 1, 3, 4) | 0 |
| C | Bundles `day6b-j293`, `day6b-usbprobe`, `day6b-usbhost-p1b` (plus `day6b-usbg3` only if the optional G3 runs) (no `day6-*` folder without the `b`), `shasum -a 256 -c SHA256SUMS` OK on both Macs, `monday.py preflight` PASS on the host Mac, hashes equal to the table in section 0.4 | 20 min |
| D | Disk "Arthur Fonzarelli" NOT connected to the M1; macOS booted once since the last forced power-off; brightness at maximum; camera ready; rung E PASS | 15 min |
| 1 | The soak again: W2, 8 cores, 20 min | 1 h 15 |
| 2 | G1 again: `ehw3.py --ctl 1`, then `--ctl 0` (read-only, no jump) | 40 min |
| 3 | G1b again, controller 1, F-46 firmware | 50 min |
| 4 | **G2**, controller 1, receiver plugged before boot, bundle `day6b-usbhost-p1b` (GATE in section 4) | 50 min |
| 5 | **G3**, only after G2 passes and with Marco's own go: controller 1, the dock with the stick, bundle `day6b-usbg3` (section 4b) | 50 min |
| 6 | Collect, zip, store (section 6; abort rules are section 5) | 20 min |

**The day with the keyboard blocks, one step per power cycle** (the keyboard rows are optional, Marco decides on the day; rules in `m3a-day6-keyboard.md`). Between any two rows: list the photos on the host, power off (hold about 10 s), boot macOS once, boot m1n1 again.

| Order | Step | Bundle folder on the host | Jump | Goes on only if | Stops |
|---|---|---|---|---|---|
| 1 | Rung E and W1a (no jump, same boot), power cycle, then the soak W2 on a fresh m1n1 boot (section 1) | `day6b-j293` | W2 only | section 0 all true | section 1 FAIL/abort |
| 2 | USB G1 (section 2) | `day6b-j293` | no | M1 boots macOS normally | exit 3: stop the day |
| 3 | Keyboard K-G1 S1 (ADT) | `day6b-spikbd-g1b` | no | step 2 finished | exit 2/3: all later keyboard rows |
| 4 | Keyboard K-G1 S2 (PMGR) | `day6b-spikbd-g1b` | no | S1 exit 0 | exit 2/3: all later keyboard rows |
| 5 | USB G1b (section 3) | `day6b-usbprobe` | yes | step 2 exit 0, Marco's go | section 5 |
| 6 | USB G2 (section 4) | `day6b-usbhost-p1b` | yes | G1b verdict read, Marco's go | section 5 |
| 6b | **USB G3** (section 4b), optional | `day6b-usbg3` | yes | G2 PASS, Marco's separate go for G3 | section 4b abort rules |
| 7 | Keyboard G1b S1 (PMGR again) | `day6b-spikbd-g1b` | no | the five conditions of `m3a-day6-keyboard.md` item 3 | anything but `0xf` |
| 8 | Keyboard G1b S2 (preview) | `day6b-spikbd-g1b` | no | S1 passed | loader exit 2 |
| 9 | Keyboard G1b S3 (first run, pins only) | `day6b-spikbd-g1b` | yes | S2 as expected, Marco's go | `m3a-spikbd-g1b.md` abort rules |
| 10 | Collect (section 6) | none | no | always | |

**Never on this day:** keyboard G2/G3 (`day6b-spikbd-g2` stays on the data disk), and the 13-word run (`day6b-spikbd-g1b-words`) unless Marco says yes after seeing the first run.

Photos rule (applies to every row): the photos of the previous step are listed on the host before the next step or any power-off (section 0b).

Between jumps: power off (hold about 10 s), boot macOS once, boot m1n1 again. **One change per power cycle.** Plan a full day. Steps 1, 3, 4 and 5 each need their own jump go.

**Keyboard (optional, Marco decides on the day):** `docs/procedures/m3a-day6-keyboard.md` says where its steps fit in this day, with its own bundles and stop rules; nothing in it changes steps 1 to 5 above.

**Not on this day** (the one exception is step 5, G3, section 4b: DART bypass, DWC3 and `USBCMD` writes, a ring and one stick read, all in that step only): any other DART write, any PHY or PMGR write, any `USBCMD` write (Run/Stop, HCRST, INTE), no ring, no xHCI registered with the guest, no Windows install, no disk access (NVMe, ANS, USB stick), no internal-keyboard work **unless Marco adds the optional keyboard blocks of `m3a-day6-keyboard.md` to the day** (keyboard G1 read-only, then G1b first run; **never keyboard G2/G3**), no RAM post-mortem (DRAM is not retained, memory `m1-dram-not-retained`), no `m1n1.setup`, no downloads or installs on any Mac.

## 0. Before (nothing starts until all are true)

0. **Order:** run the export block of item 5 (with `MONDAY_OUT`) **before** the first `monday.py` command, or the confirmations are recorded in another results folder and the gates refuse later.
1. **Backup (absolute rule, `CLAUDE.md`).** Marco confirms in chat that Time Machine finished today. Only then `python3 monday.py confirm backup --by Marco --note "Time Machine finished <date>, confirmed by Marco in chat"`. Ask: *"Marco, conferma che il backup Time Machine di oggi e' completato e verificato. Senza il tuo si', non parte niente."* [verified: day 5 section 0, runbook section 1]
2. **Marco's go of the day** in chat, naming G2. A G2 go given on another day does not carry over; the 2026-12-11 plan is a proposal [verified: marco-01 diary].
3. **Hard rules:** the data disk is never connected to the M1 or to the cable in use; macOS and recovery are never touched; nothing is downloaded or installed; photos, video and the UART (if present) are the only evidence.
4. **Bundles** (built on Marco's Mac on 2026-12-21; nothing is built or downloaded on the day). Path: `$WATARI_DATA/day6b-<name>/bundle`. Inside each the firmware is `WATARI_M1_EFI.fd` (manifest `WATARI_M1_EFI.fd.build.txt`, `dirty=0`, no tag). The three USB/soak firmwares are **the same bytes** as in the `day6-*` bundles (copied with their manifests; nothing rebuilt); the layer, the loader, the tools and the two host binaries are built from commit `fe5b58ab`.

   | Bundle folder | Firmware commit | Firmware SHA-256 | `SHA256SUMS` SHA-256 (65 files) | Used by |
   |---|---|---|---|---|
   | `day6b-j293` (with `winram/`) | 30d015a | `1be37ac050d6845476095da12716ac86ce1f6696af5c72cfc5427fe784e53c00` | `534999297e00e2e154bf48dd56d7fd7a7308a0c0338144b5a7db6f4d85a4b0d7` | rung E, soak, USB G1 |
   | `day6b-usbprobe` | 9aad269 (F-46 included) | `db94ed54ce3b525194179fc08e52529abbfad3ef06dd97bf7f078ac9b6172126` | `aba0e0a9ff2ba9e52e702f17d8b71c6974b9782f54dadb5113f1701d4e2407fc` | USB G1b |
   | `day6b-usbhost-p1b` | ef258cc | `68112a64107b5694ff4cd7a618bee0e2a230c08610881df1082b817bda1d2d27` | `e5b45b86f260ead137dae5883235a1ee4523e152f005de80e343e9c2a5f65684` | USB G2 |
   | `day6b-spikbd-g1b` | fe5b58ab | `56ee4266fa80cd65ca8055da6b885c214db3f7e7c523f786f01cd0c46db2db3f` | `46341eda99232e96d7f44c82608e09a9cd1e56ddebdd963d482b3eb9cc063d31` | keyboard G1 and G1b |

   Keyboard bundles `-g1b-words` and `-g2`: see `m3a-day6-keyboard.md`. **DO NOT USE: `day6-j293`, `day6-usbprobe`, `day6-usbhost-p1b`, `day6-usbhost`** (arm64-only host tools; `day6-j293` also has no `winram/` folder, so the soak could not start from it; `day6-usbhost` also has the old DWC3 reset). They are kept, not deleted.

   [verified on Marco's Mac, 2026-12-21: `shasum -a 256 -c SHA256SUMS` 0 failures in all six; `lipo -archs` of `gfdt_dump` and `fdt_m1_dump` = `x86_64 arm64`; preflight fails only on `HOSTDIR`, both natively and as x86_64 under Rosetta; the loader `--dry-run` of each gate exits 0.] Rosetta on an Apple Silicon Mac is **not** an Intel Mac: the bundles have never run on a real one [hypothesis]. The six bundles differ only in `WATARI_M1_EFI.fd` and its manifest (same layer). The bundler guards are `WATARI_M1_USBPROBE_OK=1`, `WATARI_M1_USBHOST_OK=1`, `WATARI_M1_SPIKBD_OK=1`, `WATARI_M1_SPIKBD_G2_OK=1`. **Never mix firmwares.** The layer is newer than the one of day 5 and of the `day6-*` bundles; `el2/` has not changed since the bench runs of 2026-12-16 [verified: `git log -- el2`, last commit 05:54, `run-usb-g2.sh all` ALL PASS at 09:27, `$WATARI_DATA/logs/kbd-n5g-usbg2.log`]; the old firmwares with this layer were not run together on the bench [hypothesis].

   **The G3 bundle (step 5 only, section 4b), built separately on 2026-12-21** from commit `473e464`, `dirty=0`, no tag. Unlike the others it has the **G3 test layer** in `wel2-chain.bin` and the current loader and tools, not only another firmware.

   | Bundle folder | Firmware SHA-256 | `SHA256SUMS` SHA-256 (65 files) |
   |---|---|---|
   | `day6b-usbg3` | `b658e9c8d14bf7d81d2610a94665909d8dbadfb29e534aa72e29c85c52293b4c` | `cb8088332c43df8b95b651498663dbb7b57a727a439ef53670e20a71cd4b493a` |

   [verified on Marco's Mac, 2026-12-21: `shasum -a 256 -c SHA256SUMS` 0 failures; `gfdt_dump` and `fdt_m1_dump` = `x86_64 arm64`; preflight fails only on `HOSTDIR`, natively and as x86_64 under Rosetta; the loader `--dry-run` of gate G3 exits 0 both ways.]

   **On the host** each `bundle/` folder is copied (AirDrop or stick) to a folder named like its source: `$HOSTDIR/work/day6b-j293`, `day6b-usbprobe`, `day6b-usbhost-p1b`, `day6b-spikbd-g1b`, and `day6b-usbg3` if G3 may run (`mv ~/Downloads/bundle "$HOSTDIR/work/day6b-..."`; move each away before receiving the next). Copy `day6b-j293` with its `winram/` folder (about 700 MB). If it came by AirDrop or a browser, macOS may kill the two dump tools (quarantine): with the host owner's OK only, `xattr -d com.apple.quarantine gfdt_dump fdt_m1_dump` in that folder, then `shasum -c` again [verified on a day-2 bundle, `m3a-day2-hardware.md` 2.2].

   **Host precondition:** `~/WatariBoot-host` (env.sh, venv with `serial` and `construct`, `work/m1n1-main`) must already exist on the Intel Air. Building it downloads software: that is the backup rule of `CLAUDE.md` and Marco's and the owner's decision **before** the day (`m3a-day1-hardware.md` section 2). Without it nothing here runs. A Mac that was never a host (the Intel Air): set it up the evening before with `m3a-host-setup.md`.
5. **Per bundle, on the host:** `shasum -a 256 -c SHA256SUMS` all OK, then
   ```sh
   source ~/WatariBoot-host/env.sh                       # or Marco's own env on his Mac: source tools/env.sh
   export MONDAY_OUT="$HOSTDIR/work/monday-day6"         # NEW results folder for this day
   export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)            # only once the target is in m1n1 proxy mode
   [ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
   python3 monday.py preflight                           # run from inside the bundle folder
   ```
   [verified: day 5 section 0.6; `monday.py` defaults to the bundle it sits in; `--bundle` is a global option placed before the subcommand: `python3 monday.py --bundle DIR preflight`; `preflight --bundle` fails.] PASS: preflight PASS (run it **in each bundle you copied**, or `python3 monday.py --bundle <dir> preflight`) and `shasum -a 256 WATARI_M1_EFI.fd SHA256SUMS`, run in each bundle, gives the hashes of the table above (preflight itself prints only the start of the firmware hash). **State on Marco's Mac (2026-12-21):** preflight fails on one item only, `HOSTDIR: not set` (no `~/WatariBoot-host` there) [verified]. **So the host Mac must have the host setup (`~/WatariBoot-host`, venv, m1n1 checkout) and preflight must PASS there, including the venv and m1n1 items, which have not run yet.** Nothing is installed on the day; if the setup is missing, stop.
6. **Rung E (read-only inventory), from the `day6b-j293` bundle:** `python3 monday.py rung E`, read `ehw2-out.txt`, then `python3 monday.py verdict E PASS --note "<what you read>"` [verified: day 5 section 1.1]. FAIL if a coprocessor/SART buffer overlaps the RAM-disk, layer or EDK2 plan: stop, Marco decides. E is a hard gate for the W-rungs.
7. **Camera:** a stopwatch in frame for every jump; a paper note with the clock time next to the panel for the soak.

## 0b. Photos and videos: where they go

Why: on day 5 the soak was first reported as arriving, but its photos never reached the host, and the M1 was restarted before they did; the soak is "NOT COMPLETED", evidence ends at 10:38:06 [verified: `docs/sessions/2026-12-11-ciani-01.md`]. One rule, no exceptions:

1. **One folder on the host:** every photo and video of the day goes to `$HOSTDIR/work/photos/` on the host Mac that runs m1n1 (the folder the `ehw3.py` output of step 2 already uses) [verified: this file, step 2]. Create it before step 1:
   ```sh
   mkdir -p "$HOSTDIR/work/photos"
   ```
   Nothing stays only on the phone. At the end the folder is part of the zip and is stored on Marco's Mac under `$WATARI_DATA/hw-photos/2026-12-<day>-m3a-day6/` (section 6).
2. **Name with the time:** `HHMMSS-<step>-<what>.jpg` (or `.mov`), step = `soak`, `g1`, `g1b`, `g2`, `g3`, for example `103806-soak-band-20min.jpg`. The phone's original name may stay as a suffix. The time is the phone clock, the same as the clock note in frame [hypothesis: the phone clock is close enough to the host clock; note any offset in the log].
3. **List and hash on the host** after each soak checkpoint (0, 5, 10, 15, 20 min), after each other step, and before any power-off:
   ```sh
   ls -l "$HOSTDIR/work/photos/"
   shasum -a 256 "$HOSTDIR/work/photos/"* | tee -a "$HOSTDIR/work/photos-manifest.txt"
   ```
   The operator reads back that the new files are in the list and are not zero size, and says so in chat. **No power-off until the photos of that step are listed on the host.** Only exception: a safety abort (section 5). Then photograph first, power off, transfer immediately after, and still before the next step.
4. **If a transfer fails:** do not touch the phone and delete nothing on it. Retry by a second route (AirDrop, then cable or Photos import; exact tool names [check] on the day). Write the failure and the time in the log. **Do not start the next step until the evidence of the current one is on the host.** If it cannot be recovered, the result of that step in the diary is **"not evidenced"**, whatever was seen on the screen.

## 1. The soak again (about 1 h 15)

**Goal.** Redo what day 5 did not finish (evidence ended at 10:38 [verified: ciani-01 diary]): 8 cores, Setup page, 20 minutes. Bundle `day6b-j293`.

```sh
cd "$HOSTDIR/work/day6b-j293"
python3 monday.py confirm image-ok --by Marco --note "pre-approved 2026-11-15, docs/decisions/2026-11-15-marco-monday.md"   # [check] that Marco repeats it today
python3 monday.py rung W1a --force-gate "D0-D4 passed on 2026-11-17, recorded in docs/sessions/2026-11-24-ciani-01.md"      # 64 MiB rate test, no jump; Marco's yes first
python3 monday.py verdict W1a PASS --note "<MB/s, read-back identical>"
# POWER CYCLE the target here, boot into m1n1 proxy mode again, then:
export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)            # in a new terminal also source env.sh and export MONDAY_OUT again
python3 monday.py rung W2 --marco-go --force-gate "D4 passed 2026-11-24 (W2 PASS) and 2026-12-11; W1c-e1 not run today"
```
[verified: `monday.py` `rung("W2")` gates: backup, image-ok, E, W1a PASS, D4 PASS, W1c NONE/PASS, rate OK; the `--force-gate` text is the day-5 one adapted. `rung W1a` records `rate-ok` by itself when the rate decision is PREAPPROVED (`monday.py` about lines 1199-1200); otherwise run `python3 monday.py confirm rate-ok --by Marco` after Marco's yes. W1c NONE passes without the e1 run (the gate accepts PASS or NONE, `rung("W2")`). Gates backup, image-ok, E are hard; D4 and W1a are soft: bypass only after Marco's yes.] The loader command behind W2 is `--rung D2 --edk2 WATARI_M1_EFI.fd --ramdisk winram/winram.img --fb band --go --cpuif trap-notc --smp --args wel2.hold=1` [verified: `monday.py`].

- Video with the stopwatch from the loader line `kboot_boot(0x...)` (T0). Marco's "go" in chat before the command.
- From the moment the driver page appears start a timer. **Photos at 0, 5, 10, 15 and 20 min:** one sharp photo of the whole panel and one of the band rows, with the clock note in frame. (Transfer and list them on the host after each, section 0b.)
- **At the 20-minute mark, two photos 30 s apart** of the band rows to read `CATCH N` growing.
- **PASS:** after 20 min the screen is alive and unchanged: `CATCH N` grows between the two photos, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, `CPU_ON OK 7 REF 0 UP 01234567` (or the fallback evidence of day 5 section 1.3), colours right, no reset, no stop code, `UP` list unchanged [verified: day 5 sections 1.3, 1.4].
- **FAIL / abort:** frozen counters, a stop code (photograph all four parameters), a layer `FATAL`, a reset. Photograph first, record the minute, power off. A FAIL here does not stop step 2, which needs no jump; steps 3 and 4 only with Marco's go.
- After: `python3 monday.py verdict W2 PASS|FAIL|ABORT --note "..."`, then power off (hold about 10 s; only after the 0b listing, safety aborts excepted), boot macOS once.

## 2. G1 again with the fixed `ehw3.py` (about 40 min, no jump)

Validates the F-45 fix on the real ADT: the bundled `ehw2.py`/`ehw3.py`/`usb_power.py` replace the host patch of day 5 [verified: marco-01 diary, F-45]. **Read-only:** the proxy is wrapped by `ReadOnlyProxy` (only `read32`, `set_exc_guard`, `get_exc_count`) [verified: `tools/m3a/README.md`]. Fresh m1n1 boot, no previous jump in this boot. Run it from the `day6b-j293` bundle (any of the three carries the same fixed script); **use the bundled script, not a patched copy.**

```sh
cd "$HOSTDIR/work/day6b-j293"                              # bundle folder on the host
[ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
python3 -I ehw3.py --ctl 1 --dry-run | diff - "$HOSTDIR/work/ehw3-dry-run-ctl1.txt" && echo "plan as expected"   # no device; the reference file is copied from Marco's Mac (tools/m3a/testdata, not in the bundle): m3a-host-setup.md section 8
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json" 2>&1 | tee "$HOSTDIR/work/photos/ehw3-ctl1.txt"
echo "exit=${pipestatus[1]}"                              # zsh; in bash: set -o pipefail first, then echo $?
```
Then the same with `ctl0` in the dry run, `--ctl 0`, and the two file names. **`--ctl 1` first, then `--ctl 0`** [verified: day 5 section 2.1; options `--ctl`, `--step`, `--dry-run`, `--out` from `ehw3.py` argparse]. The proxy cable is on controller 0 (live DSTS on day 5 [verified: ciani-01 diary]).

- **Expected [verified: day-5 results, same hardware]:** exit 0 on both, about 85 reads, 0 faults, M0 power table all ACTIVE, DART CONFIG lock=0, bypass_supported=1, STREAMS_ENABLE 0xffff, TCR 0x80080, verdict `CanSetBypass`, DWC3 GSNPSID 0x33313130, GCTL 0x30c12004 (device mode) on ctl0. Whether ctl1 reads the same GCTL is **[hypothesis]**. A different value is a measurement, not a failure.
- **What validates F-45:** no `TypeError 'Container' object...` and no "have no PS register" line, exit 0 without a patched script. **If exit 2 returns with those messages, F-45 is not fixed:** keep the `.txt`, do not patch on the day, tell Marco; steps 3 and 4 then wait (their loaders use the same gate resolution).
- **Exit codes [verified: README ehw3]:** 0 = done (the `.txt` and `.json` exist, the verdict line is present). 1 = no proxy (check the cable and `M1N1DEVICE`; nothing touched). 2 = a block refused or a hard stop (keep the `.txt`, no retry with edits, tell Marco; the other controller can still be tried). 3 = a read faulted: **stop, power-cycle, do not repeat the same read**; the last `[read]` line is the cause; no JSON.
- **Save:** both `.txt` and both `.json` (and the `.txt` of any run that ended 2 or 3); a photo of the terminal with the verdict line and the exit code. Never the device name or serial numbers in anything shown.

Then: power off (hold about 10 s; only after the 0b listing, safety aborts excepted), boot macOS once, boot m1n1 again.

## 3. G1b again with the F-46 firmware, controller 1 (about 50 min)

Source `docs/procedures/m3a-usb-g1b.md` (wins). Needs step 2 done and **Marco's go for this jump**. Bundle `day6b-usbprobe` (the firmware inside is `WATARI_M1_EFI.fd`). **Goal:** read `can-set-bypass` **steady**, on several photos, because day 5 read it from one video frame (F-46) [verified: marco-01 diary]. The F-46 firmware paints a result block into the bottom rows of the guest framebuffer, repainted ten times a second for the 20 s hold [verified: marco-01 diary].

```sh
cd "$HOSTDIR/work/day6b-usbprobe"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --m1n1 "$HOSTDIR/work/m1n1-main"        # preview: reads 3 PMGR gates, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: options `--rung`, `--edk2`, `--fb`, `--usb`, `--usb-ctl`, `--dry-run`, `--args`, `--go`, `--m1n1` in the `watari-load.py` argparse; command shape from `m3a-usb-g1b.md` and day 5 section 3.] Controller 1 because the proxy cable is on controller 0 [verified: ciani-01 diary]. Dry run expected: `boot arguments: "... wel2.usb=probe wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.hold=1"`, under 250 characters. The loader **exits 2 before sending anything** if a block is not ACTIVE: do not jump, back to step 2, tell Marco. Fresh m1n1 boot before the jump; stopwatch video; Marco's "go".

- **Expected:** layer lines (`wel2.usb = probe, controller 1`, `powered mask = 0x7`, three `USB win ... RO`, `stage-2 tables used before/after`) and, on screen for about 20 s, the `USB:` block: `USB: probe ctl=1 powered=7 read-only`, `USB: dartK ...` for K = 0, 1, **`USB: dart verdict can-set-bypass (both DARTs, enabled streams)`**, `USB: dwc3 id=0x33313130 ... mode=...` [verified: g1b procedure; the id value is the day-5 GSNPSID, and the bypass/verdict lines of the F-46 block are the F-46 design, not yet seen on the M1: **[hypothesis]**].
- **Photos:** at least **four sharp photos spread over the 20 s hold** (first second, then every 5 s, plus the footer countdown), the ticker lines during boot, the final screen. Read the verdict line on **more than one photo**.
- **PASS:** the verdict reads `can-set-bypass` on at least three photos, no `FATAL`, no `not-read`.
- **Abort:** a hang or a reset with no `USB:` line; a layer halt with `unhandled guest data abort` (record IPA, ESR, ELR); any unexpected `FATAL`: photo, stop, power off. **No retry the same day;** after any reset not explained by the protocol repeat step 2 for controller 1 before anything else. A verdict other than `can-set-bypass` is a result (it differs from G1 and from day 5): Marco decides whether G2 goes on.

Then: power off (hold about 10 s; only after the 0b listing, safety aborts excepted), boot macOS once.

## 4. G2: DWC3 host init on controller 1, device plugged before boot (about 50 min)

**GATE (read first).** G2 runs on the M1 only with a usbhost bundle whose manifest commit contains P-1b (13e2792 or later) and after the bench G2 run passes with the DCTL model. The valid bundle is `$WATARI_DATA/day6b-usbhost-p1b/bundle` (`WATARI_DATA` as in `tools/env.sh`), copied to `$HOSTDIR/work/day6b-usbhost-p1b` (section 0.4). The old `day6-usbhost` bundle (firmware `a5e075d6...`) has the OLD reset (`GCTL` bit 11 and `PHYSOFTRST`) and **must not be used**. Check on the host, from inside the copied folder:

```sh
cd "$HOSTDIR/work/day6b-usbhost-p1b"
grep -E '^(usbhost|commit|dirty|fd_sha256)=' WATARI_M1_EFI.fd.build.txt
shasum -a 256 WATARI_M1_EFI.fd SHA256SUMS
shasum -a 256 -c SHA256SUMS
```

Required: `usbhost=1`, `commit=ef258cca...`, `dirty=0`, `fd_sha256` and the `WATARI_M1_EFI.fd` hash `68112a64...`, the `SHA256SUMS` hash `e5b45b86...` (full values in the table of section 0.4), every file OK. That the commit contains P-1b is checked in a repository checkout: `git merge-base --is-ancestor 13e2792 ef258cc && echo CONTAINS`. Any mismatch: no G2. The bench G2 run passed all five cases on the driver code of this firmware (`$WATARI_DATA/logs/kbd-b1.log`, 2026-12-14, bench firmware built at 29365a1, same driver and layer sources as ef258cc) and again on 2026-12-16 with the layer now in the bundle (`kbd-n5g-usbg2.log`, bench firmware of that day's tree) [verified: the two logs]. The exact pair of this bundle (firmware ef258cc, layer fe5b58ab) has not run together on the bench [hypothesis]. [verified for the reset: `re/dwc3-m1-step4-facts.md` section 2; `WatariDwc3HostCore.c` step 2]

**What it is.** The layer maps the DWC3 window of controller 1 read-write and the two DART windows read-only; the EDK2 test driver `WatariDwc3HostInit` resets the core through **`DCTL` (offset 0xc704) `CSFTRST`**, one write that sets CSFTRST and clears RUN_STOP, polled until CSFTRST reads 0 (no `GCTL` bit 11, no `PHYSOFTRST`), then sets host mode (`PRTCAPDIR`) and reads back (row 3a of `re/dwc3-m1-step4-facts.md` section 4 also clears `GCTL` SCALEDOWN, bits 5:4; **the driver does not do this**, step 3 of `WatariDwc3HostCore.c` changes only `PRTCAPDIR`), sets **`GUSB2PHYCFG` SUSPHY (bit 6) after `PRTCAPDIR`**, checks `USBSTS.HCH = 1`, reads `HCSPARAMS1`, `HCCPARAMS1` and every `PORTSC`. **`FLADJ` (`GFLADJ`) and `GSBUSCFG0/1` are only read and printed, never written** (the Asahi device tree supplies no value). Default writes to the DWC3 core: three (`DCTL`, `GCTL`, `GUSB2PHYCFG`). Two USB3-oriented opt-ins are off and need Marco's decision: `GUSB3PIPECTL` SUSPHY and the Apple vendor block 0xcd38/0xcd3c/0xcd40. No boot argument turns them on: it takes a code change, a rebuild and a new bundle. **`USBCMD` is never written** (no Run/Stop, no ring, no xHCI registered). No PHY windows (decision Q-2: G2 starts without them) [verified: `WatariDwc3HostCore.c` steps 2-4; `re/dwc3-m1-step4-facts.md` sections 1.1, 1.3, 2, 4]. Needs steps 2 and 3 done and read, and **Marco's separate go for G2**. Bundle `day6b-usbhost-p1b`.

**The device.** Marco's **wireless mouse receiver (not Logitech)** in a **USB-C to USB-A adapter** (Marco has no USB keyboard) [verified: Marco's instruction in `ralph/TASKS-g2.md` G2-7]. Plug it **before the boot of this power cycle** and keep it plugged through macOS and m1n1, in the port of **controller 1, not the port with the host cable**. Which physical port is controller 1 is **[hypothesis]**: use the port that is not the cable's, as day 5's G1b did, and note which one. Whether the port supplies VBUS without the PD controller is exactly what TEST-STRATEGY USB-J asks [hypothesis]: if the receiver shows no power (no light, if it has one), that is the result.

```sh
cd "$HOSTDIR/work/day6b-usbhost-p1b"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --m1n1 "$HOSTDIR/work/m1n1-main"        # preview, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb host --gate G2 --usb-ctl 1 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: `--rung`, `--edk2`, `--fb`, `--usb host`, `--gate G2`, `--usb-ctl`, `--dry-run`, `--args`, `--go`, `--m1n1` are in the current `watari-load.py` argparse; `--gate G2` is required with `--usb host` and refused with any other `--usb`. The loader runs the read-only power check, then adds `wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=<N> wel2.usb.powered=<mask>` itself; **hand-written `wel2.usb*` tokens in `--args` are refused** (never type one), and the loader in this G2 bundle refuses `--usb dma` (G3 has its own loader, bundle and gate token, section 4b).] Dry run expected: `boot arguments: "... wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.hold=1"`, under 250 characters [verified: `watari-load.py` token order]. Abort before the jump on: a `wel2.usb=dma` token, a missing gate token, a missing mask, exit 2 from the power check. Fresh m1n1 boot, stopwatch video, Marco's "go", then the jump.

**Expected on the layer ticker/UART:** `wel2.usb = host, controller 0x0000000000000001`, `powered mask = 0x0000000000000007`, `USB win dwc3 ... RW`, `USB win dart0/dart1 ... RO` [verified: PROGRESS G2-3].

**Expected on the screen (F-46 block, about 20 s hold).** Exact lines of the bench run `host-ok` on the bundle's code (run directory `$WATARI_DATA/run/usb-g2/host-ok-20261214T172352Z`, `uart.txt` and `screen-block.png`; the panel font shows upper case) [verified: QEMU model, **bench-consistent only**; the values after `=` on the M1 may differ]:
```
USB: dwc3 gsnpsid=0x33313130 usb31
USB: dwc3 reset ok
USB: dwc3 gctl=30c11004 prtcapdir=host
USB: dwc3 gfladj=00008020 sbus0=0000000e sbus1=00000300
USB: dwc3 u2=00002440 u3=00010e02
USB: xhci caplength=40 hciversion=0100 HCH=1 CNR=0
USB: xhci hcsparams1=02000101 hccparams1=00087001 AC64=1
USB: xhci usbcmd=00000000 usbsts=00000001 ports=2
USB: port0 portsc=000202a0 CCS=0 PED=0 speed=none
USB: port1 portsc=00020ea1 CCS=1 PED=0 speed=hs
USB: dwc3 host ok
USB: host init done, holding 20 s
```
**Bench reference (QEMU M1-like model, read-only registers):** `GFLADJ=00008020`, `GSBUSCFG0=0000000e`, `GSBUSCFG1=00000300`, `GUSB2PHYCFG=00002440` (after the SUSPHY write), `GUSB3PIPECTL=00010e02`. These are the model's **hypothesis values, not measurements: the real M1 may differ, and a different value is a measurement, not a failure** [verified: bench run `host-ok`, `uart.txt`; **[hypothesis]** for the M1]. The bench DWC3 write log of the same code is exactly three writes: `W off=0xc704 val=0x40f00000` (`DCTL`, CSFTRST bit 30 set, RUN_STOP bit 31 clear), `W off=0xc110 val=0x30c11004` (`GCTL`, PRTCAPDIR = host), `W off=0xc200 val=0x00002440` (`GUSB2PHYCFG`, SUSPHY), exit counters `usbcmd_writes=0 rs_set=0 dwc3_writes=3` [verified: bench log]. On the M1 the loader/layer side cannot show the write log; the on-screen lines are the evidence.

Only `gfladj`, `sbus0`, `sbus1` and the untouched `u3` (`GUSB3PIPECTL`) show reset values. `u2` (`GUSB2PHYCFG`) is read **after** the driver's write of SUSPHY (bit 6), so it is not a reset value [verified: `WatariDwc3HostCore.c` step 4]. **GCTL SCALEDOWN deviation.** Linux clears `GCTL` SCALEDOWN (bits 5:4) in its global-control step; the driver deliberately does not: it read-modify-writes `GCTL` and changes only PRTCAPDIR (bits 13:12), so bits 5:4 keep whatever the core holds after the reset [verified: `WatariDwc3HostCore.c` step 3; `re/dwc3-m1-step4-facts.md` section 1 and row 3a]. The bench value `gctl=30c11004` has bits 5:4 = 0 (the model starts from `0x30c10004`), so the bench cannot show the deviation. The M1 read `GCTL = 0x30c12004` in device mode on day 5, also bits 5:4 = 0 [verified: `docs/sessions/2026-12-11-ciani-01.md` G1, as quoted in the 0011 bench patch]; that the value is still 0 **after** the DCTL reset is **[hypothesis]**. Check on the M1: the low byte of the printed `gctl=` must be `04` (bits 5:4 = 0, same as the bench); a non-zero SCALEDOWN there is a result to record, not a fault of the step, and the driver does not fix it (a later change would be a code change and a new bundle).

On the M1 read: GSNPSID `0x33313130` (day-5 value), `HCH=1 CNR=0`, `usbcmd=00000000` (R/S and INTE zero), `AC64=1` [hypothesis], one `portN` line per port, and ideally one port with `CCS=1` (the receiver) [hypothesis until seen]. The code reads CAPLENGTH (0x40 is only the model's layout).

**Failure lines** (`USB: dwc3 host FAIL <reason>`) [verified: `WatariDwc3HostCore.c`]:
- `FAIL unsupported gsnpsid=<hex>` (nothing was written);
- `FAIL timeout dwc3-reset dctl=<hex>` (`DCTL` value of the last poll; CSFTRST never cleared);
- `FAIL devfault gctl=<hex>`: after the `GCTL` write, the PRTCAPDIR read-back is not host (the write did not stick; `<hex>` is the `GCTL` value read); `FAIL devfault caplength=<hex>`: CAPLENGTH is outside the accepted range or not a multiple of 4 (the xHCI window is not what the driver expects); `FAIL timeout xhci-ready=<usbsts hex>`: `HCH=1` and `CNR=0` were not reached within the poll; `FAIL devfault usbcmd=<hex>` (only if R/S or INTE is set after the reset; other non-zero bits do not fail);
- `refused <reason>` (`mode-not-host`, `powered-incomplete`, `window-missing`, `window-bad`, `node-bad-cells`, `node-bad-reg`, `node-bad-names`, `node-dup-name`): the driver refused the layer's description before touching anything; photograph it, it is a layer/FDT mismatch;
- `USB: dwc3 FAIL map <status> base=<hex> len=<hex>` (debug line: EDK2 could not map the DWC3 window), then `USB: dwc3 host FAIL refused window-missing` [verified: `WatariDwc3HostDxe.c`]; nothing was touched;
- suffix ` prtcapdir=host-left` on a FAIL: the core was already switched to host mode before the failure; note it, a later gate must not assume device mode.

**The reset model is [hypothesis] on the M1:** `DCTL.CSFTRST` with RUN_STOP cleared is the Linux method (`dwc3_core_soft_reset`) [verified: `re/dwc3-m1-step4-facts.md` section 2], but that it completes on the M1 core without PHY work, and the revision threshold it relies on (10 x 20 ms poll), are not measured. A `timeout dwc3-reset dctl=` on the Mac is **a result to record** (with the `dctl` value), **not a fault of the day**; do not retry.

**What a failure now points to** (record, photograph, no retry; Marco decides the next step):
- `timeout dwc3-reset dctl=<v>`: the reset path (CSFTRST never cleared; read `dctl` for bit 30 and bit 31; possible causes: the core not accessible, a clock or PHY reset line still asserted, or the poll too short) [hypothesis].
- `host ok` but `CCS=0` on every port with the receiver plugged (no device seen): the most likely causes are **no VBUS on the port** (the receiver is not powered because the PD controller is not driven, USB-J; no light on the receiver, if it has one, points the same way), the **PHY not set up** (decision Q-2, PHY windows), or a receiver or adapter that does not present itself on that port [hypothesis]. Do not conclude that the DWC3 init is wrong from `CCS=0` alone. The two opt-ins (`GUSB3PIPECTL` SUSPHY, Apple vendor block) are USB3-oriented and less likely to matter for a USB2 receiver; trying them needs a code change and a rebuild. **Marco decides** what is tried on a later gate.
- `FAIL devfault gctl=<hex>`: the write of PRTCAPDIR = host did not read back as host, so the core did **not** reach host mode (the layer window, a register that ignores the write, or a controller locked in device mode) [hypothesis for the cause; verified: `WatariDwc3HostCore.c` step 3 for what it prints]. Because the write was issued, the line carries the ` prtcapdir=host-left` suffix, which only means the driver attempted the switch: **do not read the suffix as proof that the core is in host mode**; the `gctl=` value says. Note both, no retry.
- `FAIL devfault caplength=`, `FAIL timeout xhci-ready=` or `FAIL devfault usbcmd=`: the DWC3 host switch was done but the xHCI block did not look as expected; note the printed value.

- **No enumeration happens in G2:** USBCMD is never written, so the receiver can only show as connected in `PORTSC`; it will not enumerate and the mouse will not move [hypothesis until seen]. `CCS=0` on every port is a valid result (VBUS or PHY not up without tipd or PHY work, USB-J) and goes to Marco; it is **not** a failure of the step.
- **PASS:** `USB: dwc3 host ok`, `HCH=1`, the `hcsparams1`/`hccparams1` line readable, at least one `portN portsc=` line, no `FATAL`, no reset; read on **several photos** during the hold. `CCS=1` is the good outcome, not the criterion.
- **Note (2026-12-22):** the `portN portsc=` lines of this section belong to the day6b firmware. The day7 `--usbhost` firmware replaces them with the port watch lines (`docs/procedures/m3a-day7.md`, part A item 3).
- **Photographs:** the stopwatch video of the jump; the ticker lines during boot (a photo every few seconds); **at least four sharp photos across the hold** of the whole block, one close-up of the `portN` and `hcsparams1` lines; the final screen; the loader console log; the UART if connected. A note of which physical port held the receiver.

## 4b. G3 (optional): DMA on controller 1, the stick behind the dock, read only (about 50 min)

**GATE (all five, or skip).** (1) G2 passed today, read from the photos (section 4). (2) **Marco's separate go for G3**, and his acceptance of the isolation risk: with the DART in bypass the USB controller can reach all RAM, the layer's included (`docs/adr/draft-usb-bypass-isolation.md`); the layer prints `USB dma mode: bypass, layer RAM reachable by DMA`. (3) The G1b verdict was `can-set-bypass`. (4) A fresh power cycle: power off, macOS once, m1n1 again; **one step per power cycle**. (5) The bundle `day6b-usbg3` with the hashes of section 0.4. If G2 saw `CCS=0` on every port with the receiver plugged, a stick will probably not be seen either [hypothesis]: Marco decides whether the jump is worth it.

**What it does.** Reads the two DARTs; runs the G2 host init; sets the DART bypass; lets EDK2's xHCI and USB bus drivers run the controller (first `USBCMD` Run/Stop on the M1); waits up to 30 s for a mass-storage interface, also behind hubs; reads block 0, block 2048 and the first 64 MiB three times; disconnects the controller; holds the result 60 s; then the self-test **resets the Mac (expected, like G2)**. It sends no SCSI write command (opcodes `00 03 12 25 28` only) [verified: `WatariUsbRoReadDxe`; bench]. **Bench only:** the released firmware passed `g3-ok`, `g3-hubs`, `g3-noncoherent` and `g3-setbypass` on the QEMU M1-like model on 2026-12-21 with the G3 layer of the same sources (the bench build of the layer, not the bundle's binary). QEMU has no caches, only full-speed hubs and a model DART: nothing here is verified on the M1.

**The device.** Marco's SanDisk Cruzer Blade 8 GB in the dock (two hubs in front of it), the dock in the **controller-1 port** used for G2, plugged before macOS and m1n1 boot and left there. If macOS says at that boot that the disk is not readable (a prepared stick), choose **Ignore**, never Initialize. **macOS may mount an unprepared stick at that boot and write to it** (Spotlight and the like), so its bytes can then differ from a reference taken earlier: with an unprepared stick a mismatch with the Mac reference is **not** by itself a DMA failure; only a prepared stick gives a reliable comparison. Instead of the receiver, not together with it. **Take any SD card out of the dock** and plug nothing else into it. Whether the port powers the dock without the PD controller is [hypothesis].

```sh
cd "$HOSTDIR/work/day6b-usbg3"
grep -E '^(usbg3|commit|dirty|fd_sha256)=' WATARI_M1_EFI.fd.build.txt     # usbg3=1, commit=473e464..., dirty=0
shasum -a 256 WATARI_M1_EFI.fd SHA256SUMS                                  # the two hashes of section 0.4
shasum -a 256 -c SHA256SUMS
python3 monday.py preflight
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1 --m1n1 "$HOSTDIR/work/m1n1-main"        # preview, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1 --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
Dry run expected: `boot arguments: "... wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.hold=1"`. Never type a `wel2.usb*` token by hand. Do not add `--usb-dma-type` on the first run (default: coherent). Exit 2 from the power check: no jump. Stopwatch video, Marco's "go", then the last command.

**Layer lines:** `WEL2-USB-G3-TEST-BUILD`, `USB dma mode: bypass, layer RAM reachable by DMA`, `wel2.usb = dma, controller 0x0000000000000001`, `powered mask = 0x0000000000000007`, three `USB win ... RW`.

**What to photograph.** Film from the jump to the reset. The result block is at the bottom of the panel, title `WATARI USB G3 (DMA, READ ONLY)`; the footer says `LOOKING FOR THE STICK`, `READING`, then counts down from 60. During the countdown take **at least four sharp photos of the whole block** and close-ups of the `b0=`, `h1=`, `h2=`, `h3=`, `stick`, `coherency` and `stop` lines. All letters may show in upper case.

**What each line means** (all start with `USB:`):

| Line | Meaning |
|---|---|
| `g3 ctl= dwc3= dma-type=` | the driver started; expect `ctl=1`, `dma-type=coherent` |
| `dart0/1 pre p2= cfg= en= err=…@… tcr=a,b` | DART before any write. `err` should be `00000000` |
| `dart verdict=` | `can-set-bypass` (expected) or `already-bypass`: goes on. Anything else (`locked-translating`, `error-pending`, `no-bypass-support`, `no-enabled-stream`): stops |
| `g3 STOP (dart)` / `(host init)` / `AC64=0` / `dart bypass rc=` | stopped with no xHCI registered, no DMA. A result; no retry. No `stop` line follows these, which is normal |
| `dwc3 host ok` | G2's init worked again; a `dwc3 host FAIL …` line reads as in section 4 |
| `bypass set, xhci registered Success` | DART bypass written, controller handed to EDK2 |
| `noncoherent FAIL …` | only in a noncoherent run |
| `enum interfaces= hubs= storage= after … ms` | what was found. `hubs` at least 2 behind the dock [hypothesis]. `interfaces` above 0 means DMA carried descriptors |
| `stick vvvv:pppp bcdusb= bulk in= out=` | **the vendor must be `0781` (SanDisk)**. Another vendor: the dock's card reader or another device was read, not the stick |
| `stick FAIL no mass storage found` | no mass-storage device. **Alone it is not a DMA failure** (power, dock, PHY, hubs can cause it); look at `interfaces`, `events` and `dart … post err=` |
| `scsi '…' lastlba= bs=` / `scsi FAIL …` | the SCSI identity and size; `FAIL` = that device did not answer (a reader without a card does this, the next one is tried). `rc=`: -2 command not sent, -3 data, -4 bad status, -5 command failed, -6 short |
| `block0 buf= first16= sig=` , `b0=`, `block0 crc32=` | block 0 and its SHA-256. `buf` above 4 GB (`8xxxxxxxx`) = the DMA went through the bypass. `sig=55AA` on a partitioned stick |
| `coherency … PASS / FAIL / NO-PATTERN` | PASS: block 2048 holds `0x55` and arrived whole over dirty `0xAA` lines. NO-PATTERN: the block is not the `0x55` block (stick not prepared): **no information**, not a failure. FAIL: stale or lost data with coherent DMA: stop, record the four counts |
| `region lba=0 blocks= bytes=, 3 runs` | what is hashed: expect 67108864 bytes |
| `runN crc32= bytes= sha256:` then `hN=` | the hash of each run. `runN FAIL rc= at lba=`: the read stopped there; record it |
| `xhci usbcmd= usbsts= dcbaap= erstba=` | the running controller; addresses above 4 GB expected |
| `events>=N xfer= cmd= port= err= cc= hiptr=` | the event ring (a lower bound). `err=0` expected; else `cc` is the first xHCI completion code |
| `dart0/1 post …` | DART after the reads. A non-zero `err` is a translation fault: record it, no retry |
| `stop … halted` | controller disconnected, Run/Stop 0 and HCH 1 |
| `stop … NOT HALTED: POWER OFF` | it may still be doing DMA: see abort |
| `g3 done` | the end; the 60 s hold follows |

**PASS:** verdict `can-set-bypass` or `already-bypass`, vendor `0781`, `h1` = `h2` = `h3`, **equal to the Mac's reference**, `coherency PASS`, `err=00000000` pre and post, `stop … halted`, `g3 done`. Without the reference and the pattern (below) the most it can show is: DMA works through the bypass, the dock's hubs enumerate, three reads of 64 MiB agree with each other. It does **not** show that the bytes are right (an error that repeats identically stays hidden) nor anything about coherency (`NO-PATTERN`); G3c is then not passed. With a prepared stick `coherency NO-PATTERN` means block 2048 did not read back as written: investigate it. Unequal `h1`/`h2`/`h3`, or a difference from the Mac (prepared stick): stop; a second run with `--usb-dma-type noncoherent` only on a new power cycle with Marco's go.

**Abort (in addition to section 5).**
- `NOT HALTED`, or `bypass set` on screen and the `stop` line never appears, or the screen freezes: photograph, then **power off at once** (hold about 10 s). Do not wait for the reset.
- **The DART bypass stays set until power off.** After every G3 outcome, the clean one included, power off fully before anything else; do not count on the automatic reset to clear it [hypothesis].
- **No result block at all** = the boot did not reach the driver's screen; it is **not a DMA verdict**. If the screen is frozen, treat it as a hang (power off). Record the last lines seen.
- A layer `FATAL`, a permission fault, or a reset before `g3 done`: photograph, power off, no retry today, repeat G1 (step 2) for controller 1 before anything else.

### 4b optional: a reference from the Mac (Marco only, at his own keyboard)

Not needed to run G3. It needs `sudo` on the raw disk, on Marco's Mac, **where the Time Machine disk and the data disk "Arthur Fonzarelli" are also plugged in. A wrong disk number destroys one of them.** Claude and the other agents never run these commands.

**Immediately before every command that names a disk**, find the stick again (numbers change at every replug), and check the media name (Cruzer Blade), the size (about 8 GB, not hundreds) and the volume names:

    diskutil list external physical
    diskutil info /dev/diskN

**Preparing the stick ERASES IT** (partition table and data; copy away anything wanted). It writes the 80 MiB bench image, which has `0x55` in block 2048 and known hashes. Run from the repository folder; replace `N` only after the check above:

    python3 tools/m1bench/usb-g3-stick.py make ~/usb-g3-stick.img
    diskutil unmountDisk /dev/diskN
    sudo dd if=$HOME/usb-g3-stick.img of=/dev/rdiskN bs=1m

If macOS then says the disk is not readable, choose **Ignore**, never Initialize.

**The reference hash** (reads only; this works on an unprepared stick too, without erasing it, but then `coherency` stays `NO-PATTERN`). Take it last, and do not mount the stick again between this and the run, or take it again:

    diskutil unmountDisk /dev/diskN
    sudo dd if=/dev/rdiskN of=$HOME/usb-g3-first64m.bin bs=1m count=64
    python3 tools/m1bench/usb-g3-stick.py expect ~/usb-g3-first64m.bin
    diskutil eject /dev/diskN

Write down `b0=` and `region=`: the screen's `b0=` must equal `b0`, and `h1`, `h2`, `h3` must equal `region` (ignore upper and lower case). The file of an unprepared stick holds Marco's data: it stays on Marco's Mac, never in the repository or the results zip.

## 5. Abort rules (for steps 3 and 4; step 5 adds its own in section 4b)
- **A reset or a hang:** record the photo and the time, **stop**. Power off (hold about 10 s), boot macOS once, then **G1 again (step 2) before anything else.** No retry of G2 the same day [verified: TEST-STRATEGY row G2].
- **A layer `FATAL`, an `unhandled guest data abort` or any permission-fault line:** photograph it (IPA, ESR, ELR if shown), stop, power off. A fault on a DART window means the guest wrote into a read-only window: do not repeat.
- **A hang with no `USB:` line:** stop the day's USB work; likely a block that lost power between the loader's check and the first access [hypothesis, as G1b].
- **Nothing in steps 1 to 4 starts G3.** In their bundles `--usb dma` is refused by the loader and by the layer. G3 runs only as section 4b, which needs the DART verdict, the isolation acceptance and Marco's separate yes.

## 6. End of day: what to bring back and where it goes

**Zip as `m3a-day6-results.zip` from `$HOSTDIR`** (never serial numbers, never `prepared-fdt.dtb`, never a Microsoft binary):
- Photos and videos of steps 1, 3, 4 and 5 (panel photos with the clock note; the `USB:` blocks; the stopwatch videos).
- `work/photos/` (all of it, including the step-2 terminal photos) and `work/photos-manifest.txt`.
- `$MONDAY_OUT` (`results.md`, the logs of every rung, `ehw2-out.txt`).
- `ehw3-ctl1.txt/.json`, `ehw3-ctl0.txt/.json` (and the `.txt` of any run that ended 2 or 3).
- The loader console logs of steps 3, 4 and 5 (no `prepared-fdt.dtb` from `--out`; it holds device data) and any UART capture.
- The notes: bundle, layer and firmware hashes, the port that held the receiver, every power cycle with its time.

**Store on Marco's Mac** under `$WATARI_DATA`, git-excluded (as day 5 section 4): `hw-photos/2026-12-<day>-m3a-day6/` and `hw-results/day6/`. Never commit photos, `ehw2-out.txt` or Microsoft content. The winram image in `day6b-j293` is deleted from the host after the zip is verified and Marco says OK (run any `rm` by hand; no destructive command goes into a runnable block, memory `no-runnable-destructive-commands`).

**What the results feed:**
| Result | Decision |
|---|---|
| Soak PASS (20 min) | closes the open point of day 5; 8-core Setup is the baseline |
| G1 again, no F-45 errors | F-45 validated on the real ADT; the bundled tools replace the host patch |
| G1b verdict steady `can-set-bypass` | G2 may go on; the day-5 verdict was one frame |
| G2 `host ok`, `HCH=1`, `PORTSC` | writes to the DWC3 core are safe; `CCS` answers USB-J; `gfladj`/`sbus` and the untouched `u3` record reset values (`u2` is after the SUSPHY write); a `timeout dwc3-reset dctl=` points to the reset path; `CCS=0` with the receiver plugged points to VBUS/PD (USB-J) or the PHY windows (Q-2), the USB3 opt-ins need a code change and rebuild; Marco decides |
| G3 three equal hashes, equal to the Mac's, `halted` | DMA through the DART bypass and reading behind the dock work; next is G4 (Windows), its own decision |
| G3 three equal hashes, no Mac reference | DMA reads work and repeat; content not proven (G3c not passed) |

**End of session (project rule):** diary `docs/sessions/2026-12-<day>-<author>-NN.md` (per-step PASS/FAIL with photo names), `docs/STATUS.md`, new failures in `docs/FAILURES.md` (F-NN), token counter `python3 -I tools/token-usage.py --autore <marco|ciani>`, branch and PR to `main` (never push to `main`).
