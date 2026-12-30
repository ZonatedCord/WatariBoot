<!-- SPDX-License-Identifier: MIT -->
# M3a day 5: colours + 8-core stability, USB G1 (read-only), G1b (in-guest read-only probe)

> **Run on 2026-12-11** (`docs/sessions/2026-12-11-ciani-01.md`); the soak was not completed. Kept for the record.

Status (as written before the run): **prepared 2026-11-29, never run on hardware.** Marco's M1 (13", j293) is the target, **Ciani's Mac drives m1n1 over USB** and is only the host. Repository text is English; **talk to Marco and Ciani in Italian.** Claims are tagged **[verified: source]**, **[hypothesis]** or **[check]** (a command or name taken from a document that was not run, to confirm on the day). Where this text disagrees with `docs/procedures/m3a-monday-runbook.md` or `m3a-day4-windows-ramdisk.md`, those win for the rungs they describe.

Sources: `docs/procedures/m3a-monday-runbook.md`, `m3a-day4-windows-ramdisk.md`, `m3a-2026-11-24-handoff.md`, `docs/sessions/2026-11-24-ciani-01.md` and `-marco-02.md`, `docs/design/watari-el2/fb-shadow.md`, `tools/m3a/README.md` (ehw3), `tools/m3a/README-m1-payload.md`, and `docs/procedures/m3a-usb-g1b.md` (merged; it wins for step 3).

## One-page checklist (tick in order; stop at the first failed item)

| # | Item | Who | Time |
|---|---|---|---|
| A | Time Machine backup finished **today**, confirmed by Marco in chat | Marco | 0 |
| B | Marco's explicit **go of the day** for this procedure (G0 was approved 2026-11-29; G1 and G1b are inside this day, G2/G3 are not) | Marco | 0 |
| C | Both bundles built on Marco's Mac, `shasum -a 256 -c SHA256SUMS` OK there, copied to Ciani's Mac, `SHA256SUMS` OK again; `monday.py preflight` PASS | Marco, Ciani | 20 min |
| D | "Arthur Fonzarelli" disk is NOT connected to the M1; macOS booted once since the last forced power-off; brightness at maximum; camera ready | Marco | 5 min |
| 1 | Colours + stability: j293-e1 1 core, then j293 8 cores, then 15-20 min soak | Ciani, Marco | 2 h 15 |
| 2 | G1: `ehw3.py --ctl 1`, then `--ctl 0` (read-only, no jump) | Ciani | 40 min |
| 3 | G1b: `--usb probe` jump with the usbprobe firmware (read-only) | Ciani, Marco | 50 min |
| 4 | Collect photos, `.txt`, `.json`, UART logs; store; delete the Microsoft image on the host | Ciani | 20 min |

Total about 4 h 30 plus every m1n1 boot (about 5 min each, [hypothesis from day 3 section 4]); plan a full afternoon. Between jumps: power off (hold about 10 s), boot macOS once, boot the tethered m1n1 volume again. One change per power cycle.

**Not on this day:** no USB writes (no `write32`, no PMGR, I2C, PHY or PD-controller access, no Run/Stop), no DMA, no DART programming, no xHCI registered, no `wel2.usb=host|dma` (the loader refuses both), no Windows install, no disk access of any kind (NVMe, ANS, USB stick), no internal-keyboard work, no PMU/RAM post-mortem, no `m1n1.setup`, no new firmware or layer experiments beyond the two bundles below, no downloads or installs on either Mac. G2 and G3 need **Marco's separate yes**, on another day.

## 0. Before (nothing starts until all are true)

1. **Backup (absolute rule, `CLAUDE.md`).** Marco confirms in chat that Time Machine finished today and is verified. Only then `python3 monday.py confirm backup --by Marco --note "Time Machine finished <date>, confirmed by Marco in chat"`. A pre-approval note is refused [verified: runbook section 1]. Ask: *"Marco, conferma che il backup Time Machine di oggi e' completato e verificato. Senza il tuo si', non parte niente."*
2. **Marco's go of the day**, in chat, for the whole procedure; each jump (steps 1 and 3) still needs his "go" for that jump (`--marco-go`).
3. **Hard rules for the day.**
   - The disk "Arthur Fonzarelli" (Time Machine and all bench data) is **never connected to the M1** nor to the cable in use. It holds APFS, Windows may offer to initialise it, and our USB path is unproven [verified: `docs/sessions/2026-11-24-marco-02.md`].
   - macOS and recovery are never touched. Boot policy, NVRAM, NVMe: no.
   - **No RAM post-mortem.** DRAM is not retained across reset [verified: memory `m1-dram-not-retained`; marco-02 diary]. Evidence is screen photos/video, the UART (serial kit, if present) and the proxy/loader logs only.
   - One change per power cycle. After any reset not explained by the protocol, repeat the G1 reads of that controller before the next step.
   - Nothing is downloaded or installed on Ciani's Mac. Everything lives in `~/WatariBoot-host/` and is listed in `INSTALLED-host.md`. If the host environment is missing (venv, m1n1 checkout `f41fa7b`, `env.sh`): stop and ask Ciani; do not install anything without his OK and the backup.
4. **Build the bundles on Marco's Mac** (`source tools/env.sh` first; nothing is downloaded: Homebrew LLVM, `dtc` and the host `cc` are already installed). Bundles never go inside the repository.

   **Bundle 1, "colours" (normal firmware, j293 and j293-e1, with the Windows image), for steps 1 and 2.** The shadow framebuffer is **layer-only** (`docs/sessions/2026-11-24-marco-02.md`), so **no firmware rebuild is needed**: the 2026-11-24 firmwares are on disk in `$WATARI_DATA/build-m1/` [verified: `ls`, manifests]:

   | Role | File in `$WATARI_DATA/build-m1/` | Manifest [verified: `.build.txt`] | Built by |
   |---|---|---|---|
   | main, 8 cores (j293 tables), bgr8 | `WATARI_M1_EFI-bgr8.fd` | model=j293, bgr8=1, tag empty, commit 30d015a, dirty=0, sha256 `1be37ac0...` (the firmware `j293 1be37ac050d68454` of 2026-11-24) | `tools/build-edk2-m1.sh --bgr8` |
   | fallback, 1 core (j293-e1 tables), bgr8 | `WATARI_M1_EFI-bgr8-e1.fd` | model=j293-e1, bgr8=1, tag=e1, commit 93dc758, dirty=0, sha256 `c1306d1e...` (the e1 firmware of 2026-11-24) | `WATARI_M1_BUILD_TAG=e1 tools/build-edk2-m1.sh --bgr8 --model j293-e1` |

   **Do not use `WATARI_M1_EFI.fd` (no `-bgr8`): its manifest says bgr8=0** [verified]. `build-m1-payload.sh` refuses an e1 fallback whose bgr8 differs from the main firmware, and the main firmware must pass the plain j293 guard (`monday.py check_fallback_fw`). If a file is missing, or you want the current tree in the firmware, rebuild with the two commands above (the output name is `WATARI_M1_EFI<-bgr8><-tag>.fd`, [verified: `build-edk2-m1.sh` DEST]) and check `dirty=0` in the manifest. The Windows image is `$WATARI_DATA/winram/winram.img` with `winram.img.sha256` [verified: `ls`].
   ```
   source tools/env.sh
   WATARI_M1_EFI="$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8.fd" \
     tools/m3a/build-m1-payload.sh --fallback-efi e1="$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-e1.fd" \
       --winram default "$WATARI_DATA/m3a-payload-d5"
   ( cd "$WATARI_DATA/m3a-payload-d5/bundle" && shasum -a 256 -c SHA256SUMS )
   ```
   [verified: options and env var from the `build-m1-payload.sh` header; same firmware contents as `m3a-payload-w5` of 2026-11-24, except that the **layer is built from the current tree** and so contains the F-44 shadow, `wel2.fbshadow=on` by default; the exact command that built `m3a-payload-w5` was not found in the notes, this is the one the header documents.] Note the layer and both firmware SHA-256 prefixes printed by the build; write them in the diary.

   **Bundle 2, "G1b" (usbprobe firmware, no Windows image), for step 3:**
   ```
   tools/build-edk2-m1.sh --usbprobe          # $WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd (+ .build.txt with usbprobe=1)
   WATARI_M1_EFI="$WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd" WATARI_M1_USBPROBE_OK=1 \
     tools/m3a/build-m1-payload.sh "$WATARI_DATA/m3a-payload-g1b"
   ( cd "$WATARI_DATA/m3a-payload-g1b/bundle" && shasum -a 256 -c SHA256SUMS )
   ```
   [verified: `docs/procedures/m3a-usb-g1b.md`.] The `WATARI_M1_EFI-usbprobe.fd` on disk is clean: manifest `usbprobe=1`, bgr8=0, `dirty=0`, commit 308c6f0, sha256 `91b43c25...` [verified: g1b procedure, manifest]: bundle it as is; rebuild only if the tree changes, then check `dirty=0` in the manifest (bgr8=0 is fine for G1b, which only runs the self-test). The bundler refuses a `usbprobe=1` firmware unless `WATARI_M1_USBPROBE_OK=1` is set, and the production firmware does not contain the probe driver. **Do not mix the two firmwares:** the usbprobe firmware is never in bundle 1.
5. **Transfer** both bundles to Ciani's Mac (AirDrop or stick, as on 2026-11-24): `mkdir -p ~/WatariBoot-host/work && mv ~/Downloads/bundle ~/WatariBoot-host/work/m3a-payload-d5` (move the first folder before receiving the second), same for `m3a-payload-g1b`. Bundle 1 holds a Microsoft-derived image in `winram/`: it is deleted at the end of the day (the 2026-11-15 pre-approval, `docs/decisions/2026-11-15-marco-monday.md`, covers a day-4 style copy with deletion and verification at the end; **[check]** that Marco repeats it today).
6. **On Ciani's Mac, per bundle:** `cd` into the bundle, `( shasum -a 256 -c SHA256SUMS )` all OK, then
   ```sh
   source ~/WatariBoot-host/env.sh
   export MONDAY_OUT="$HOSTDIR/work/monday-day5"      # NEW results folder for this day
   export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)          # only once the target is in m1n1 proxy mode
   [ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
   python3 monday.py preflight                         # must PASS (the e1 firmware check included)
   ```
   PASS criterion: `preflight` PASS and the printed hashes equal Marco's build notes. Abort: any sum mismatch, `preflight` FAIL, or a firmware that is not the declared one.

## 1. Colours and stability on Windows Setup (about 2 h 15)

**Goal.** Check on the real panel that the F-44 fix (shadow framebuffer, `x8r8g8b8` for Windows, `x2r10g10b10` for the panel) gives right colours, and that 8 cores stay up for 15-20 minutes on the Setup page. Bundle 1.

**What is new against 2026-11-24:** only the layer (the shadow). The images and firmwares are the same kinds as on that day [hypothesis until the hashes are compared]. Orange desktop and cyan dialog (F-44) were the 11/24 result; right colours are the PASS here.

### 1.1 Confirmations and gates (before any jump)
```sh
python3 monday.py confirm backup --by Marco --note "Time Machine finished today, confirmed by Marco in chat"
python3 monday.py confirm image-ok --by Marco --note "pre-approved 2026-11-15, docs/decisions/2026-11-15-marco-monday.md"
python3 monday.py rung E                               # read-only inventory; then read ehw2-out.txt
python3 monday.py verdict E PASS --note "<what you read>"     # FAIL if any coprocessor/SART buffer overlaps the RAM-disk, layer or EDK2 plan
python3 monday.py rung W1a --force-gate "D0-D4 passed on 2026-11-17, recorded in docs/sessions/2026-11-24-ciani-01.md"   # 64 MiB rate test, no jump; Marco's yes first
python3 monday.py verdict W1a PASS --note "<MB/s, read-back identical>"   # and the rate decision CONTINUE, as the runbook asks
python3 monday.py confirm fallback-e1 --by Marco --note "go e1 for the colour run, <date>"    # only after Marco says "go e1" in chat today
```
[verified: `monday.py list`, the `rung(...)` definitions and `gate_check` in `monday.py`, and the sequence of `docs/sessions/2026-11-24-ciani-01.md`.] **How gates work** [verified: `monday.py`]: backup, image-ok, rung E and `confirm:fallback-*` are HARD (never bypassable, not even with `--force-gate`); every other gate (W1a, D3, D4, W1c, rate, an unresolved FAIL of another rung) is SOFT: a refused rung prints `GATE REFUSED`, and it is bypassed only by repeating the command with `--force-gate "<reason>"` (recorded in `results.md`) after Marco's yes in chat. On a new results folder: `rung W1a` needs `--force-gate` (D3 missing); `rung W1c-e1` needs none beyond W1a PASS + rate OK + E + the three confirmations (it has no D-gate); `rung W2` needs D4 PASS and W1c NONE/PASS, where W1c-e1 PASS counts as W1c (`GROUP` maps W1c-e1 to W1c), so only D4 is forced (see 1.3). Photograph nothing here; save `ehw2-out.txt`. PASS: E PASS (all SART entries outside guest RAM), W1a read-back identical and rate decision CONTINUE (about 11 MB/s write, the 11/24 value, so about 66 s for the image). Abort: E FAIL (stop; Marco decides), a read-back mismatch.

### 1.2 Jump 1: one core, j293-e1 tables (about 25 min incl. boot)
Boot the target into m1n1 proxy mode, cable to Ciani's Mac, video running with a stopwatch in frame before the jump, Marco's "go" in chat.
```sh
python3 monday.py rung W1c-e1 --marco-go
# loader command run by monday.py [verified: monday.py list; the 11/24 diary says: the W1c of 2026-11-17 with one change, --edk2 WATARI_M1_EFI-e1.fd]:
#   wl W1c-e1 --rung D2 --edk2 WATARI_M1_EFI-e1.fd --ramdisk winram/winram.img --fb band --go --args wel2.hold=1
# one core: trap, --no-smp; the bundle holds the e1 firmware as WATARI_M1_EFI-e1.fd (copied from build-m1/WATARI_M1_EFI-bgr8-e1.fd)
```
- **Stopwatch T0** = the loader line `kboot_boot(0x...)` (monday.py prints a banner) [verified: runbook section 3].
- **Expected on 11/24, one core [verified: ciani-01 diary]:** transfer about 66 s; EDK2 and the Windows logo about 12 s after the guest entry; "Attendere"; "Installa il driver per visualizzare l'hardware" (the driver page) about 28 s after the guest entry. Panel rows: `FIRST CATCH ... PMCCNTR_EL0`, `SRC=PMC0 ...`, `CATCH N=` growing, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`.
- **PASS:** (a) Windows colours right on the panel: the logo and Setup background and the dialog are not orange/cyan (11/24: orange desktop (226,101,15), cyan dialog (2,222,244)); the expected Setup appearance is the one of the bench `shot-NNNN.png` (not an `-as8.png`) [verified: fb-shadow.md]; (b) the layer's band still readable and its colours right (dark-blue status band, white text); (c) time to the Setup page not worse than 11/24 (about 28 s from the guest entry; the shot resolution on the bench was 30 s, so only a clear slowdown, for example double, counts) [hypothesis: the real slice cost on the M1 is not measured, fb-shadow.md]; (d) no stop code, no reset.
- **Also check, because the M1 cache behaviour is unmeasured [hypothesis, fb-shadow.md risk 1]:** moving or scrolling text on Setup shows no stale rows (old image parts). A clean picture here is the only cache-coherence evidence we get today.
- **Expected and NOT a failure:** Setup stops on the driver page [verified: `re/driver-page-tests.md`, bench: Setup has no `install.wim`].
- **FAIL cases:** orange/cyan again (shadow not active: look for a `WARNING` on the layer ticker about the shadow); stale or torn rows; garbage on the panel; `0xA0`; reset. **Abort rules:** a FAIL ends the jump; photograph the held screen first (P-f), power off, do not retry the same day without Marco's go. A second attempt of the same rung only with `--args wel2.fbshadow=off` is an option to give Marco (restores the pre-F-44 behaviour) [verified: fb-shadow.md]; never as an automatic retry.
- **Photograph/save:** pre-jump video (stopwatch in frame); every 2 minutes a sharp photo of the whole panel and, apart, of the band rows; the logo; "Attendere"; the driver page (colours!); any stop code. The slice statistics on the UART, if the serial kit is connected: about every 10 s of running time (`WEL2_FBS_REPORT_S`) and at every non-hold reset/power-off the layer prints these lines (values in hex) [verified: `el2/boot/fbshadow_hw.c` `fbshadow_report`/`fbshadow_stat`, `el2/boot/util.c` `put_kv`]: `Watari EL2: fb shadow: slices = 0x...`, `Watari EL2:   shadow frames = 0x...`, `Watari EL2:   shadow counter frequency = 0x...`, `Watari EL2:   shadow busy ticks = 0x...`, `Watari EL2:   shadow elapsed ticks = 0x...`, `Watari EL2:   shadow longest slice ticks = 0x...`, `Watari EL2:   shadow duty per mille = <decimal>` (by construction at most about 100). At boot, `Watari EL2: fb shadow at 0x...`, `Watari EL2:   shadow size = 0x...`, `Watari EL2:   shadow stride = 0x...`, `Watari EL2:   shadow rows = <n>` and `shadow format = x8r8g8b8 (guest) -> x2r10g10b10 (panel), converted by the layer` tell where the shadow is; `fb shadow off (wel2.fbshadow=off)...` if it is off [verified: `el2/boot/main.c`]. Bench numbers for comparison [verified: 2026-11-28 diary; TCG, not M1 timing]: mean slice about 206 us, duty about 2.7 %. Save `$MONDAY_OUT/<timestamp>-W1c-e1.log` and `results.md`. Record `python3 monday.py verdict W1c-e1 PASS|FAIL|ABORT --note "<photo transcription>"`.

Then: power off (hold about 10 s), boot macOS once, boot m1n1 again.

### 1.3 Jump 2: eight cores, j293 tables, `trap-notc` (about 25 min incl. boot, then the soak)
Preview first (no jump, same m1n1 session as the jump; starts the secondaries, volatile). On 11/24 the preview was `watari-load.py --rung D0` with the W2 options (`--cpuif trap-notc --smp`, no RAM disk; its `--pmlog` is gone) [verified: ciani-01 and marco-02 diaries]. With the current tools the monday rung for it is `D4-0` [verified: `monday.py list`]:
```sh
python3 monday.py rung D4-0      # wl D4-0 --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --smp   (gate D3 PASS: --force-gate "D3 passed 2026-11-17/24, ciani-01 diary", Marco's yes)
```
To preview with the real RAM-disk carve and the W2 options, run the loader directly, composed from `W1b-d0` and `D4-0` (not a `monday.py` rung) [hypothesis: composed, not run before]: `python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --ramdisk winram/winram.img --fb band --cpuif trap-notc --smp --m1n1 "$HOSTDIR/work/m1n1-main"` (D0 transfers nothing). Expected (11/24): 8 `cpu@` nodes, GICR `0x100000`, guest RAM `0x808000000..0x810000000` and `0x812200000..0x9de000000` (this day the first range starts 2 MiB earlier: no log ring [verified: marco-02 diary]); none of the live DART tables inside. **The D0 preview does not show the shadow** [verified: no shadow output in `watari-load.py`]: the layer places it at boot and prints `Watari EL2: fb shadow at 0x...` on the UART. Hand arithmetic puts it near `0x9dd3e4000`, at the top of the last range [hypothesis, fb-shadow.md risk 2]. Check that address on the UART at the jump; if there is no UART, say so. A shadow outside usable RAM or on a live DART table = FAIL: photograph, power off.

Jump (Marco's "go" in chat):
```sh
python3 monday.py rung W2 --marco-go
# wl W2-jump --rung D2 --edk2 WATARI_M1_EFI.fd --ramdisk winram/winram.img --fb band --go --cpuif trap-notc --smp --args wel2.hold=1   [verified: monday.py list]
```
The `W2` gates are backup, image-ok, E, W1a PASS, **D4 PASS**, W1c NONE/PASS, rate OK [verified: `monday.py` `rung("W2")`]. On the new results folder W1c-e1 PASS (recorded with `verdict W1c-e1 PASS`) satisfies W1c, and D4 is the only soft gate left: after Marco's yes run `python3 monday.py rung W2 --marco-go --force-gate "D4 passed 2026-11-24 (W2 PASS, ciani-01 diary); W1c-e1 PASS today"`; 11/24 did the same ("D4 gate forced with Marco's go") [verified: ciani-01 diary]. A W1c-e1 FAIL would be an unresolved family FAIL, and W2 would then also need `confirm proceed:W1c --by Marco`. Fresh m1n1 boot before the jump. 11/24 numbers: transfer 66 s at 11.30 MB/s, crc32 `0xe3eb84c7`.
- **Expected [verified: 11/24]:** the same screens as one core (logo, "Attendere", driver page); `CHECKPOINT 10 OK ENTER_GUEST`; a secondary core running Windows kernel code in `LAST CATCH`; `CATCH N` growing much faster (about 37 000/s against about 650/s).
- **New line to read:** on the ticker/band the cores line `CPU_ON OK 7 REF 0 UP 01234567` (7 secondaries accepted, 0 refused, cores 0..7 up) [verified: `el2/vgic/fb.c`, `el2/include/wel2_fb.h`: "CPU_ON OK <distinct cores accepted> REF <refused calls> UP <indexes of the cores up, 0 = boot core>"]. **Where it is:** on the layer's **first band line**, right of `WATARI EL2  RUNG L<n> STEP <s>`, from text column 32 (`WEL2_FB_CORES_COL`), drawn once the first guest `CPU_ON` happened and only if the rung/step text ends before that column; it has its own columns, not the ticker and not the catch rows [verified: `el2/include/wel2_fb.h`, `el2/vgic/fb.c`; the 11/24 problem (ticker hidden behind the catch row) was fixed by the 2026-11-28 core-count move; the bench c8 screenshot shows exactly `CPU_ON OK 7 REF 0 UP 01234567`, `docs/sessions/2026-11-28-marco-01.md`]. It was never seen on the real panel [hypothesis that it renders the same at 2560x1600]. If it is missing from the photos, the evidence for 8 cores is the `CATCH` growth and a core above 0 in `LAST CATCH`; say so, it is not a failure.
- **PASS:** colours right as in 1.2 (a, b, d); Setup page reached in a time not worse than 11/24 (about 11:42:58 jump to the driver page at the same pace as one core) [hypothesis]; `CPU_ON OK 7 REF 0 UP 01234567` or the fallback evidence above; `LAST ERROR: NONE`, `GUEST EXCEPTION: NONE`.
- **FAIL / abort:** `0xA0` or another bugcheck (photograph all four parameters), a layer `FATAL` dump, a freeze (the counters stop between two photos 20 s apart), a reset. Do not retry; power off; go to step 2 only with Marco's go (step 2 does not need a jump and works after a power cycle).

### 1.4 Soak: 15-20 minutes on the Setup page, 8 cores
Do **not** power off after 1.3: stay on the same run. From the time the driver page appears, start a timer. Every 5 minutes (at 0, 5, 10, 15 and 20) take one sharp photo of the whole panel and one of the band rows; Marco or Ciani writes the time on a note in frame.
- **PASS:** after 15-20 min the screen is unchanged and alive: `CATCH N` still growing between two photos 30 s apart, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, no reset, no stop code, no colour drift, no stale rows, the `UP` list unchanged.
- **FAIL:** counters frozen (hang), a stop code, a reset, colours changing, the layer's `FATAL`. Photograph first, then power off. Record the minute.
- **Note.** The driver page is the end of what Setup can do today (no input, no storage). Do not try to press keys (no input device is connected to Windows).
- After the soak: `python3 monday.py verdict W2 PASS|FAIL|ABORT --note "..."` (and `W3` as the runbook lists it), power off (hold about 10 s), boot macOS once.

## 2. G1: read-only USB/DART measurement with `ehw3.py` (about 40 min, no jump)

Gate G1 of `docs/design/watari-usb/`. **Read-only: no write is possible** (the proxy is wrapped by `ReadOnlyProxy` whose only methods are `read32`, `set_exc_guard`, `get_exc_count`) [verified: `tools/m3a/README.md`, ehw3 section]. Runs from bundle 1 or 2 (both carry `ehw3.py` and `ehw2.py`); use whichever is on the host, after a fresh m1n1 boot (the machine in m1n1 proxy mode, no previous jump in this boot).

### 2.1 Commands (zsh) [verified: `tools/m3a/README.md`]
```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/work/m3a-payload-d5"      # or the g1b bundle folder
export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)
[ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
python3 -I ehw3.py --ctl 1 --dry-run                                       # no device: prints the plan; compare with tools/m3a/testdata/ehw3-dry-run-ctl1.txt
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json" 2>&1 | tee "$HOSTDIR/work/photos/ehw3-ctl1.txt"
echo "exit=${pipestatus[1]}"          # zsh; in bash: set -o pipefail first, then echo $?
```
Then the same for the other controller (**`--ctl 1` first, then `--ctl 0`**): replace `ctl1` with `ctl0` in the dry run, the `--ctl` argument and the two file names. Which controller carries the proxy cable is not known yet [hypothesis: ctl0]; if m1n1 uses it, its values are the live device-mode state, and the reads are still plain reads.

### 2.2 What to read
- Every read is announced on stderr first (`[read] 0x3_82f0_0060 DART0 CONFIG`) and stderr is inside the `.txt` (`2>&1`): after a hang the last `[read]` line is the register read last. **The `.txt` is the primary record**; the JSON is written only after exit 0 or 2. Show Marco the `.txt`, never the device name or serial numbers (the report prints properties named like serial/mac/uuid/ecid/key by name and length only).
- **M0 power table:** each block must read ACTIVE (`usb-drd<N>`, `dart-usb<N>`, `atc-phy<N>`).
- **Rows:** `M1`/`M2` DART (CONFIG with `lock=`, PARAMS, ERROR, STREAMS_ENABLE, TCR), `M5` DWC3 (GSNPSID, GCTL/PRTCAPDIR, GHWPARAMS0..8), `M4` xHCI (only if PRTCAPDIR = host, otherwise `not valid in device mode`), `M6` pipehandler, `M7` ADT dump, `M8` any RAM below 4 GB. Tag `state-independent` = valid whatever m1n1 did; `pre-shutdown` = valid only before m1n1's USB shutdown. Rows with `[offset: hypothesis]` are guesses of the offset itself.
- **DART verdict (pre-shutdown, computed from M1 + M2) [verified: README ehw3].** The in-guest reader of step 3 prints `not-read` where ehw3 says `Unmeasured`:

| Verdict | Meaning | What it feeds |
|---|---|---|
| `AlreadyBypass` | the DART passes addresses through | route (a) of `docs/adr/draft-usb-dma-route.md` open; isolation acceptance moves to G2 |
| `CanSetBypass` | not locked, the bypass bit can be set | route (a) open; needs a write, not on this day |
| `LockedTranslating` | locked and translating | bypass route closed or needs the translation route (b) |
| `ErrorPending` | the ERROR register has a fault pending | needs a look before any later step; note the value |
| `NoBypassSupport` | PARAMS say no bypass | bypass route closed |
| `NoEnabledStream` | neither stream 0 nor 1 enabled in STREAMS_ENABLE (higher enabled streams are listed) | the controller is idle in m1n1 or uses another stream; note it |
| `Unmeasured` | a DART was not read (refused block) | repeat after fixing the power state |

### 2.3 Exit codes and what to do [verified: README]
- **exit 0:** all done. PASS: the `.txt` and `.json` exist, the verdict line is present.
- **exit 1:** no proxy (device not found): check the cable/`M1N1DEVICE`; no hardware was touched.
- **exit 2 (refused or hard stop):** a block that was merely not ACTIVE is `REFUSED`: its registers were not read, the other powered blocks were; a gate that cannot be derived, an untrusted PMGR table or an ADT address that disagrees with the table is a **HARD STOP** (no further hardware read; only M0, M7 and M8 ran). Keep the `.txt`, do not retry with edits; tell Marco; the other controller can still be tried. The JSON is written.
- **exit 3 (a read faulted):** the run stops at the faulting read. **Stop, power-cycle into m1n1, do not repeat the same read.** Keep the `.txt` (its last `[read]` line is the cause). No JSON is written. After the power cycle, the G1 reads of that controller are repeated once for the next step only if Marco says so.
- **A hang:** same as exit 3.
- **Save/photograph:** the two `.txt` and two `.json`; a photo of the terminal showing the verdict line and the exit code. Nothing on the target screen.

## 3. G1b: in-guest read-only probe (`wel2.usb=probe`) (about 50 min)

**Source: `docs/procedures/m3a-usb-g1b.md` (merged; where this text differs, that file wins).** Needs G1 (step 2) done first and **Marco's go for this jump**. Bundle 2 (usbprobe firmware). The layer maps the DWC3 window (0x1_0000 bytes) and the two DART windows (0x4000 each) of **one** controller read-only into stage 2 and describes them to the guest; the test driver `WatariUsbProbeDxe` only reads. A guest write into a window is a stage-2 permission fault that halts the layer with its dump [verified: g1b procedure]. Windows is not started (the self-test runs, then reset).

### 3.1 Controller choice
**One controller per run, the one that is NOT the proxy port** (the port the host cable uses) [verified: g1b procedure; which one it is on the day is **[hypothesis]**: read it from the G1 table of step 2; if ctl0 holds m1n1's live device-mode state it is the proxy port, so `--usb-ctl 1`]. Choose `--usb-ctl` from the G1 table and the physical cable, **never from the loader's PASS** (both controllers read ACTIVE, so the power check does not tell which one carries the proxy). Decide with Marco and write the choice in the notes before building the command.

### 3.2 Dry run (no device) and boot-argument check
```sh
cd "$HOSTDIR/work/m3a-payload-g1b"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl <N> --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
```
Expected [verified: g1b procedure]: `boot arguments: "... wel2.abi=fdt wel2.gfdt=build wel2.fb=band wel2.usb=probe wel2.usb.ctl=<N> wel2.usb.powered=0x7 wel2.hold=1"` (the dry run reports every gate ACTIVE; it reads nothing); under 250 characters (the loader refuses longer). Abort: a `wel2.usb=host|dma` token (the loader must refuse it), any other value, a missing `usb_power.py` in the bundle.

### 3.3 Preview, then jump (target in m1n1 proxy mode, fresh boot, G1 says the controller's blocks are powered)
```sh
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl <N> --m1n1 "$HOSTDIR/work/m1n1-main"        # preview: reads the 3 PMGR gates, sends no wel2.usb argument, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl <N> --go --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"
```
[verified: g1b procedure; `--m1n1` as in `tools/m3a/README-m1-payload.md`.] The loader reads the PMGR power state of each block (`usb-drd<N>`, `dart-usb<N>`, same sources as `ehw2.py`), checks the ADT `reg` of `usb-drd<N>` against the address the layer maps, and **exits 2 before it sends anything** if any block is not ACTIVE. Exit 2: do not jump; go back to the G1 table; tell Marco. This rung is not in `monday.py` [hypothesis: check `python3 monday.py list` on the day]; run the loader directly and keep its console log (`--out` folder or `tee`).

Marco's "go", video with stopwatch before the jump, then run the jump command.

### 3.4 Expected on the screen and abort rules [verified: g1b procedure]
- Layer ticker / UART, in this order: `wel2.usb = probe, controller N`, `powered mask = 0x7`, three `USB win ... RO` lines (`dwc3 ... 0x10000 RO`, `dart0 ... 0x4000 RO`, `dart1 ... 0x4000 RO`), `stage-2 tables used before/after`.
- EDK2 console (screen), about **20 s hold before the self-test**: photograph it at once, sharp, readable:
  - `USB: probe ctl=N powered=7 read-only`
  - `USB: dartK cfg=<hex> tcr0=<hex> tcr1=<hex>` and `USB: dartK regs p1=.. p2=.. se=.. err=..` for K = 0, 1 (TCR of streams 0 and 1)
  - `USB: dart verdict <v> (both DARTs, enabled streams)` **the line Marco looks at**. Names and precedence as `ehw3.py`: `already-bypass`, `locked-translating`, `error-pending`, `no-bypass-support`, `no-enabled-stream`, `can-set-bypass`; only streams 0 and 1 enabled in STREAMS_ENABLE count. `locked-translating`, `no-bypass-support` or `error-pending` = bypass route (a) closed or needs a look; `already-bypass` / `can-set-bypass` = the open cases; `no-enabled-stream` needs a look. **`not-read`** = a DART was not read (the same as ehw3's `Unmeasured`): a power or mapping problem, **not a pass**; record it and stop [verified: g1b procedure].
  - `USB: dwc3 id=<GSNPSID> core=dwc3 gctl=<hex> mode=<none/host/device/otg> hwp0=<hex>`; `FAIL unsupported id=...` if GSNPSID is not 0x5533xxxx / 0x3331xxxx
- **PASS:** the layer lines are present, the EDK2 `USB:` lines are present and readable, the verdict line is one of the six verdicts above (`not-read` is not a verdict, see above), no `FATAL`. (A "bad" verdict is a measurement, not a failure.)
- **Abort and next action:**
  - a hang or a reset with no `USB:` line: stop the day's USB work; power-cycle; record the last ticker line. Likely cause [hypothesis] a block lost power between the loader's check and the read (m1n1's shutdown): the read path then needs an ADT-gated step; **not a retry**.
  - a layer halt with `unhandled guest data abort` and an IPA inside a window: a permission/translation fault the reader caused; record the IPA; do not repeat. If it happens during EDK2, before the reader prints, it may be a cache-maintenance fault on the read-only window [hypothesis]: record ESR and ELR too, do not repeat.
  - any unexpected `FATAL` line: photo, stop.
  - **No retry the same day.** Marco sees the verdict before G2 is considered. After any reset not explained by the protocol, repeat the G1 reads of that controller before the next step.
- **Photograph/save:** the pre-jump video, the layer ticker lines (a photo every few seconds during the boot), the EDK2 `USB:` screen (several photos during the 20 s hold), the final screen, the console log of the loader and the UART log if connected.

After the run: power off (hold about 10 s), boot macOS once. Nothing else in this step.

## 4. End of day: what to bring back, where to store it, what it feeds

**Bring back to Marco** (zip it as `m3a-day5-results.zip` from `$HOSTDIR`):
- Photos and videos of steps 1 and 3 (panel photos with the timer note; the `USB:` screen; the stopwatch videos). Never an `-as8.png` as proof of colours.
- `$MONDAY_OUT` (results.md, logs of every rung, `ehw2-out.txt`).
- `$HOSTDIR/work/photos/ehw3-ctl1.txt`, `ehw3-ctl1.json`, `ehw3-ctl0.txt`, `ehw3-ctl0.json` (and the `.txt` of any run that ended exit 2 or 3).
- The G1b loader console log and any UART capture (`slice` statistics from the shadow, the layer lines of step 3).
- The notes: hashes of both bundles' layer/firmware, the controller chosen in 3.1, every power cycle with its time.

**Store on Marco's Mac** (`$WATARI_DATA` is `/Volumes/Arthur Fonzarelli/WatariBoot-data`, from `tools/env.sh`; the disk is plugged in only on Marco's Mac, never on the M1):
- `hw-photos/2026-11-29-m3a-day5/` for photos, videos, the zip (not committed; git-excluded). The 11/24 diary names `hw-photos/2026-11-24-m3a/`, but no `hw-photos` or `hw-results` folder exists under `$WATARI_DATA` [verified: `ls`]; [hypothesis] it is a git-excluded folder of the repository checkout: use the same place as on 11/24 and ask Marco.
- `$WATARI_DATA/hw-results/day5/ehw3/` and `$WATARI_DATA/hw-results/day5/monday/` (new folders, a suggestion: older results sit in `$WATARI_DATA/monday-final/` [verified: `ls`]; any place under `$WATARI_DATA` is fine). Never commit photos, `ehw2-out.txt` or Microsoft content.
- **Ciani's Mac cleanup:** delete the bundles (bundle 1 holds the Microsoft-derived image) and `MONDAY_OUT` only after the zip is verified and Marco says OK; update `INSTALLED-host.md`; copy it to Marco before removing `~/WatariBoot-host` (`rm -rf ~/WatariBoot-host`, `rm /tmp/watari-host-marker`) **[verified: the 11/24 diary, host install log]**. Writing a destructive command in a runnable block is not allowed by project rule; run it by hand after Marco's yes.

**What the results feed:**
| Result | Decision it feeds |
|---|---|
| Step 1 colours + soak PASS | closes F-44 on the M1 (colours); a stable 8-core Setup is the baseline for the USB and install work; FAIL: stale rows or orange again = `wel2.fbshadow=off` vs shadow decision, cache-coherence work (fb-shadow.md risk 1) |
| Step 1 time to Setup / soak | whether the shadow's cost (about 10 % of one core by construction, not measured on the M1) is acceptable |
| Step 2 verdicts (G1) | which DMA route the ADR `draft-usb-dma-route.md` takes (bypass vs translation), the power-state facts, the DWC3 identity and mode; the proxy-port controller |
| Step 3 verdict after hand-over (G1b) | whether the verdict survives m1n1's USB shutdown; whether G2 can be considered |
| **G2 and G3** | **need Marco's separate yes, and are NOT on this day.** G2 keeps Run/Stop at 0 and registers no xHCI; G3 is DMA |

**Diary and docs (end of session):** `docs/sessions/2026-11-29-<author>-NN.md` or the day's date (what ran, per-step PASS/FAIL table with photo names, any new F-NN in `docs/FAILURES.md`), `docs/STATUS.md`, token counter `python3 -I tools/token-usage.py --autore <marco|ciani>`, branch and PR to `main` (never push to `main`). No `@` mentions in the PR. `INSTALLED.md` unchanged unless something was installed (it must not be).
