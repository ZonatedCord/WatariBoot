<!-- SPDX-License-Identifier: MIT -->
# Keyboard night (2026-12-14/15): progress

## HANDOFF
Restarts: session 2 at 20:25 (end 01:15, not last; task watari-night-21dic-2), session 3 at 01:30 on 12-22 (end 07:30, last; watari-night-21dic-3). Session 1 started ~15:05 on 12-21, ends 20:15, not last. Features A and B done. **Session 2 (20:25) does, in order: (1) N-6, resume** from `origin/ralph/kbd-night-n6` (7ec7b84) and `$WATARI_DATA/logs/n6-progress.md` (stuck at guest networking; repeat the backup check before any download); (2) N-7, N-8; (3) D = U-3; (4) B-3: merged; only the storm case and `run-m2.sh` left. No agent is running, no QEMU.
**Night 2026-12-21/22 (planned by Opus on 2026-12-21 10:30, Marco's request):** session 1 is started by Marco (maybe before dinner); it schedules the restarts itself and notifies Marco (PROMPT, "Night 2026-12-21/22"). Night end: 07:30 on 2026-12-22. Order: A = H-1 (Intel host tools), N-9 keyboard part (exact next step below), N-9 USB part (rebuild/re-hash the day-6 USB bundles with the fixed bundler), H-2; B = U-1, H-3; C = N-6..N-8; D = U-3; Backlog. Weekly use at planning time: 16 %; stop restarting at 60 %. Tomorrow's host Mac: sister's Intel MacBook Air.
Downloads 2026-12-21: yes. Marco, 2026-12-21: "Si autorizzo" (VS Build Tools and the WDK from Microsoft, in the build VM on Arthur, after the Time Machine check). Night end 07:30 confirmed for now ("poi vediamo alle 7:30 o più tardi").
Session: closed early on 2026-12-16 at 09:40 at Marco's request (weekly usage 98 %). No `## Final summary` on purpose: the work resumes from here. The next session states its own end time.
**Now:** N-0 to N-5, B-1, N-0b done and merged. **Open: N-9, keyboard part**, branch `ralph/kbd-night-n9` (c365c9c; local branch `n9-kbd`, worktree `.claude/worktrees/n9-kbd`), **not reviewed, not merged, not ticked**. Written there: the payload ships `ehw4.py` and preflight checks the keyboard tools; G1b procedure with the S2/S3 commands; new `m3a-spikbd-g2.md` (G2/G3, draft); new `m3a-day6-keyboard.md`; new place of the N-5 image in INSTALLED/uninstall (WIP). The author was stopped, its test results are unknown.

**Next step, exactly:** (1) in that worktree: `python3 -I tools/m3a/test_*.py` one by one, uninstall dry-run (never `--yes`); (2) from the clean commit build the untagged firmwares `tools/build-edk2-m1.sh --bgr8 --spikbd`, `--bgr8 --spikbd --spikbd-words`, and `--bgr8 --spikbd-g2` with `WATARI_M1_SPIKBD_REFCLK_HZ=120000000 WATARI_M1_SPIKBD_BUS_HZ=8000000`; (3) bundles `$WATARI_DATA/day6-spikbd-g1b`, `-g1b-words`, `-g2` with `build-m1-payload.sh`, `shasum -c`, preflight (only HOSTDIR may fail), loader `--dry-run`; none of these builds or bundles exists yet; (4) hashes into `m3a-day6-keyboard.md`; (5) independent review of every command, then merge (N-9 is ticked only when its USB part is done too). Then N-6, N-7, N-8.

**For N-6:** backup check passed on 2026-12-16 (Time Machine snapshot 08:40); repeat it before the first download. Nothing was downloaded.
**QEMU with the keyboard model:** `$WATARI_DATA/qemu-watari/work-n5.sparseimage`, after a reboot `hdiutil attach` it at `/private/tmp/watari-qemu-n5`.

**USB stick "BARTO" (Marco, 2026-12-15 evening):** plugged into the Mac for tests. Marco: it is empty, "puoi scriverci e fare quello che vuoi su BARTO", so writing, formatting and repartitioning it are allowed. Only BARTO: right before every write to a raw device, resolve the disk again from the volume name (`diskutil info /Volumes/BARTO`, external, USB, size as expected) and never reuse an old disk number, because Arthur and the Time Machine disk are plugged in too. If the name is gone after a format, stop unless the disk is identified beyond doubt. The keyboard tasks do not need it; track order is unchanged.

**Plan for 2026-12-16 (Marco, 2026-12-15 evening):** session A 03:30 to 08:50 (not last), session B 08:55 to 13:40 (last). The weekly limit (80% used at 22:51, resets 14:00) may cut either one. One track at a time: keyboard first, USB after (see PROMPT, "One track at a time"). First step: the bookkeeping ticks, then review and merge N-1 core. The downloads permission and the EULA line still hold for N-6, only with the Time Machine check.

**Evening finish (Opus, 2026-12-14 ~22:15), only the half-done items:** merged and pushed on ralph/kbd-night: spihid-ctrl (re-review PASS, 3 comment fixes), N-2 nub row 0x23d1f0000 (review PASS; probe test asserts it read-only), B-1 day-6 procedure on the p1b bundle (review PASS; old bundle marked do-not-use). Ticks for N-2, B-1, N-0b, P-1b still to write. **N-1 core with real wire facts: branch `ralph/kbd-night-n1-core` (0ff246a), tests pass, CRC vectors checked by Opus, independent review NOT done (stopped to save usage): review, then merge.** Facts note was in the scratchpad (may be gone); the facts are summarised in that commit's tables. N-5 and N-6 had saved nothing: not started.

Matrix on 6cdce53 finished after the handoff was written: default rc=0 PASS=47 FAIL=0 SKIP=0 / e2h0 rc=0 PASS=47 FAIL=0 SKIP=0.
Session: end 22:55, last: no
EULA line below is still valid. Session A started 18:09 and was **cut by the usage limit at about 18:30**.
Backup check: PASS 2026-12-14 18:12 (`diskutil apfs listSnapshots "/Volumes/Time Machine"`: snapshot 2026-12-14-091343, a new backup was running).

**State (PR 110, all pushed):** N-3, U-2, B-2 ticked (P-3 too). Merged, not yet ticked: N-0, N-1 (all three libraries), N-2, B-1.
**Next, in order:**
1. N-0 + N-2: a background `run-all.sh` (both configs) was started on 6cdce53; results in `$WATARI_DATA/logs/kbd-n2-runall.log` and `kbd-n2-runall-e2h0.log` (need 47/47 each; rerun if incomplete). N-0 review PASS (2 low: `stage1.c:635-641` fb map failure continues; `wel2_maps.h:27` stale count). N-2 (d33cf12, b15cfef) has **no independent review yet** (start one); open: nub pin-controller address missing (t8103.dtsi, read after N-2: pinctrl_nub 0x23d1f0000 size 0x4000, 23 pins, AIC 330..336; pinctrl_ap 0x23c100000 size 0x100000, 212 pins; spi3 0x23510c000, AIC 617, 120 MHz clock; verify on the raw file), `wel2.spi=off` byte-equal on the bench still to check, `LAYOUT_PROP` unknown.
2. N-1: core `cb58950` merged, **review not done**, and its wire tables are still invented: update them from the public Apple SPI HID facts (Linux/Asahi `spi-hid-apple-core.c`, `applespi.c`, `lib/crc16.c`: 256-byte packet, flags/device/offset/remain/length/CRC16 init 0, 8-byte message header + message CRC, boot packet a0 80 00 00, status AC 27 68 D5; details were in the session scratchpad `spi-hid-wire-facts.md`, may be gone). Ctrl: `00ae6ce` in branch `worktree-agent-a8cd0696dcc1611cb` (register map from `spi-apple.c`), re-review pending, then merge; first review PASS. Pin: merged (a72261e), reviewed PASS except the last small commit.
3. B-1: bench G2 ALL PASS on the merged tree (screenshot read), new bundle `$WATARI_DATA/day6-usbhost-p1b/bundle` (commit ef258cc, dirty=0, usbhost=1; EFI sha 68112a64...d2d27; SHA256SUMS sha 42f2fb37...e6ce1). Left: fix `docs/procedures/m3a-day6.md` (review FAIL: bundle table still names the old day6-usbhost; usbcmd/hcsparams1 lines swapped; bench values gfladj=00008020 sbus0=0000000e sbus1=00000300 u2=00002440 u3=00010e02; add VBUS to CCS=0; GCTL SCALEDOWN deviation; devfault wording), then tick B-1, N-0b and P-1b.
4. N-5 (bench model; author must not read the libraries) and N-6 (build VM on Arthur; QEMU slot shared): agents were started and stopped at the cut; check their worktrees for partial commits (`git worktree list`), else restart.
5. Then N-4 (EDK2; needs N-1), U-1 (read-only, raw SCSI over UsbIo, FR-7/U-44 as amended: never UsbMassStorageDxe), N-7, N-8, N-9, Backlog.

Note: `drivers/spi-hid` tests need the Homebrew clang (Apple cc + ASan hangs; the Makefile picks it). `drivers/spi-hid/.gitkeep` is left in place.

EULA: yes. Marco, 2026-12-14, in his session: "Sì, autorizzo" to accepting the licence terms of Visual Studio Build Tools and the WDK, to install them in the build VM on Arthur (only those, only from Microsoft, after the backup check).

## Decisions for Marco
- G3 on the M1 needs your separate go and your acceptance that with DART bypass the USB controller can reach all RAM (`draft-usb-bypass-isolation.md`). The coherency probe and a reference hash are optional: preparing the BARTO stick erases it (sudo, you only; section 4b).
- Which year and macOS is the Intel Air? DFU revive needs macOS 14+ (Air 2018 or later); both cases are covered in `m3a-host-setup.md`. **Answered (Marco, 2026-12-21): probably 2019 or 2020, likely the early-2020 one (the last Intel model, up to macOS 15)**, so macOS 14+ is possible; step 1 of the setup procedure checks the installed version on the machine.
- Does your sister have a drive for the Time Machine backup of the Air? The first backup can take hours; start it early.

## Log
- 2026-12-21 18:37, B-3 merged (801e16d, fixes 91a9e28: edge pulse on re-arm, held level source stays masked). `run-all.sh` 47/47 default, guard off and e2h=0/4k (agent); I read the diff and re-ran `make -C el2 test`. **B-3 not ticked: QEMU storm case and `run-m2.sh` still to do.** Review findings 3-5 open.
- 2026-12-21 18:10, B-3 review only (P-6, 3365a43): PASS, not merged. Report `$WATARI_DATA/logs/b3-p6-review.md`: conflicts only in the two el2 Makefiles; fix or accept findings 1-2 (edge IRQ lost after re-arm; level unmask while held) before enabling on the M1. Session 1 ended here to leave the usage window.
- 2026-12-21 17:58, N-6 paused at Marco's request (uncertain step, 5h window at 83%): wait for the next session. WIP 7ec7b84 on `origin/ralph/kbd-night-n6` (overlay + monitor scripts `tools/spi-kbd/`), VM files in `$WATARI_DATA/vm/build-vm*`, note `$WATARI_DATA/logs/n6-progress.md`. Nothing downloaded from Microsoft yet. It was at the guest network (several NIC models tried, `logs/n6-nic/*.pcap`). Meanwhile: B-3 (P-6 review).
- 2026-12-21 17:50, backup check for N-6: PASS (`diskutil apfs listSnapshots "/Volumes/Time Machine"`: com.apple.TimeMachine.2026-12-21-173249.backup; `tmutil latestbackup` needs Full Disk Access). Arthur 932 GiB free. N-6 agent started.
- 2026-12-21 18:10, U-1 and H-3 done (B-6 superseded): merge of b836317. Layer `dma` only in the G3 test build with `gate=G3`; read-only stick driver, works behind two hubs (Marco's dock). Bench G3 9/9 and G2 ALL PASS by the author, run-all 47/47 both configs; independent reviews PASS (three rounds). I re-ran `make -C el2 test` and the Python tests after merge. Bundle `$WATARI_DATA/day6b-usbg3` (not `day6-usbg3`), day plan section 4b. Not verified on hardware: DART state, dock power, high-speed hubs, coherency.
- 2026-12-21 16:02, H-2 done: `docs/procedures/m3a-host-setup.md` (author aa35995, reviewer PASS with fixes 6024761, plus the two DFU cases). About 25 MB of downloads on the host Mac, no clang needed. Nothing run on a real Intel Mac. **Open: Marco's answers** (below).
- 2026-12-21 15:55, N-9 done (merge of n9-kbd): six bundles `$WATARI_DATA/day6b-{j293,usbprobe,usbhost-p1b,spikbd-g1b,spikbd-g1b-words,spikbd-g2}`, hashes in `m3a-day6.md` / `m3a-day6-keyboard.md`, F-47. Review PASS (3 low, fixed). I re-ran tools/m3a tests after merge. Not tested: real Intel Mac, host venv/m1n1, USB and soak firmware with the new layer on the bench. Old day6-* bundles: do not use.
- 2026-12-21 15:23, H-1 done: f31099b (universal host tools, minos 10.13/11.0, preflight host-architecture line) + two doc fixes from review. Reviewer PASS; I re-ran tools/m3a tests after merge (all pass, fallback guard 38/38). Not tested: a real Intel Mac, m1n1/venv on x86_64. Every bundle built before today is arm64-only, minos 26.0: unusable on the Intel Air.

### 2026-12-16 09:29 · N-5 [x]
- Firmware follow-up merged (4ce240f, 2f42cc1, d6fa8eb, on top of the reviewed 0082477): the missing tests and the small review fixes; diff read by Opus, 16 mutants killed per its author.
- Run by Opus on the merged tree: `make -C drivers/spi-hid test`, probe tests 177, platform library 109, SSDT tests; `WM1_FW_TAG=n5g run-spi-kbd.sh all`: 50 cases, ALL PASS (`$WATARI_DATA/logs/kbd-n5g-all.log`), panel screenshot read: key codes, `typed watari boot`, `idle ok`, hold.
- `run-usb-g2.sh all` ALL PASS with the G2 QEMU and with the N-5 QEMU (`kbd-n5g-usbg2*.log`). One earlier run stopped with "SOME FAILED" and no case: not explained for certain, probably its "one QEMU at a time" `pgrep -f` matching the shell that launched it with the QEMU path in the command line; the same run started from a plain shell passed.
- Open: s4-depth8 and s7-ready-high are "NOT CLAIMED" (the run only ends without a hang). Everything is bench-consistent, the model and the driver rest on the same public sources.

### 2026-12-16 05:06 · N-4 [x]
- K-7: `WatariSpiKbdPlatformLib` (node parser, tested against the blob the layer itself builds), `WatariSpiKbdSsdtDxe` (our own AML, byte-identical to the iasl-compiled template), `tools/check-dsdt-spikbd.py`. K-8: `WatariSpiKbdProbeDxe`: `probe` reads only; `poll` does pin reset, discovery, key echo, only in a `--spikbd-g2` build that names the clock values. Bundler guards `WATARI_M1_SPIKBD_OK=1` and `WATARI_M1_SPIKBD_G2_OK=1`.
- Independent review: no write path in `probe`; enable pin 195, ready pin 13, polarity and reset timing match the public Asahi DTS. Fixed after it: chip-select setup/hold/inactive 65/65/250 us were missing; `poll` is refused when a window it writes is read-only.
- Opus on the merged tree: all host tests, both checkers, three builds tagged `n4m` (`--spikbd`, `--spikbd-g2` with 120 MHz / 8 MHz, plain) rc=0; the plain build contains no keyboard module (build-script check).
- Open: never run in QEMU yet (N-5); the ready line is taken as active low (DTS); `_DSD` does not say which window holds which pin (only needed if G1 swaps the roles). The G2 firmware is unmeasured rows by choice: using it on the M1 is **Marco's G2 scope decision**.

### 2026-12-16 04:10 · N-1 [x]
- `spihid-core`: the review of 0ff246a against the Asahi source FAILED (the discovery script would have stopped at the first step on a real keyboard: boot word framing, reply flag, request type bytes, interface list). Fixed in 27388c9..0a9f330, re-review PASS; new `wsh_input_report`/`wsh_input_feed` for key reports after discovery. The last commit (tests for three surviving mutants, restart on a new first fragment) was checked by Opus.
- `spihid-ctrl` PASS (2026-12-14), `spihid-pin` PASS; its last commit a72261e read by Opus.
- `make -C drivers/spi-hid test` green on the merged tree, ASan+UBSan, fuzz included (Opus).
- Open: everything on the wire comes from the Linux driver, not measured (G2); in discovery a packet with a bad CRC fails the run (the source ignores it), fail-closed on purpose; MSVC never tried (N-6).

### 2026-12-16 04:05 · N-2 [x]
- d33cf12, b15cfef, f36aee7, 25a6568: independent review PASS, 4 low findings. Fixed (07dd43e, 4f7e988): the power check refuses when the ADT gives no SPI3 address; `--spi irq` and `--gate G5` refusals tested; host test that no SPI window shares a 16 KB page with a USB window. Left open: R-6, `poll` gives the guest every AP pin in the page (already a documented risk).
- `el2/boot/run-spi-off.sh` (908945e), run again by Opus: the whole stage-2 pool and the guest FDT are byte-equal with no token and with `wel2.spi=off`; the negative control (`wel2.split=2`) differs. `wel2.spi=probe` cannot run on plain QEMU virt (the layer refuses it), so the mapped modes are only host-tested until N-5.
- Run by Opus on the merged tree: `make -C el2 test`, both loader tests, `run-all.sh` 47/47 in both configs (`$WATARI_DATA/logs/kbd-n2b-runall*.log`).

### 2026-12-16 03:32 · N-0, B-1, N-0b [x] (P-1b ticked in TASKS-g3prep)
- N-0 (10dfcb4, review PASS on 2026-12-14): measured by Opus on 2bf056a, `build-chain` `__layer_end` = 0x15c000, limit 0x180000, **headroom 144 KB** with N-2 in the tree. A scratch copy with a 192 KB extra array fails to link with the headroom message. `make -C el2 test` green, `run-all.sh` 47/47 in both configs on 6cdce53. Two low review notes stay open: `stage1.c:635-641` (framebuffer map failure continues) and a stale count in `wel2_maps.h:27`. Re-check the headroom after B-3.
- B-1: bundle `$WATARI_DATA/day6-usbhost-p1b/bundle` re-checked (`shasum -c` all OK, SHA256SUMS sha 42f2fb37...e6ce1), procedure `m3a-day6.md` names it and marks the old one "do not use"; bench G2 ALL PASS was on 2026-12-14.

### 2026-12-14 18:22 · B-2 [x] (and P-3 ticked in TASKS-g3prep)
- `WEL2_ARGS="wel2.e2h=0 wel2.gran=4k" el2/boot/run-all.sh` run by Opus on ad367ea + drivers/-only commits: 47 PASS, 0 FAIL, 0 SKIP (log `$WATARI_DATA/logs/kbd-b2-runall-e2h0.log`). With the g3-prep session's own `run-t16a.sh` 6/6 and default 47/47, P-3 is ticked.
- Also fixed: `tools/m3a/test_gfdt_dump.py` failed 7 checks since 7f3e3c2 (stale sizes, not a 64 KiB multiple): e6b1c5d, ALL PASSED.

### 2026-12-14 18:30 · N-3 [x]
- Commits 7240d50, 99abda6, merged 48c4d76. `tools/m3a/ehw4.py` (read-only), tests, golden file, procedures `m3a-spikbd-g1-readonly.md` and `-g1b.md`.
- Verified by Opus: `python3 -I tools/m3a/test_ehw4.py` and every `tools/m3a/test_*.py` pass after merge. Independent reviewer: FAIL (3 medium), re-review PASS.
- Open: the real m1n1 ADT parser was never exercised; `nub-gpio` naming is a hypothesis (G1 fails closed, exit 2). G1b has no jump command until N-4. The design lacks a loader option for probe and a way to select the first-run word list.

### 2026-12-14 18:30 · U-2 [x]
- Commits 5054ede, 25700d8, 80b81cb (design G5 under `docs/design/watari-usb/G5-*.md`, ADR drafts `draft-usb-{install-method,boot-firmware,disk-guard}.md`).
- Independent review: FAIL (3 data-loss holes), re-review PASS after fixes.
- **Constraint for U-1 (FR-7, U-44):** G3 is read-only, raw SCSI reads over UsbIo from our own `WatariUsbRoReadDxe`; no Block I/O, no `UsbMassStorageDxe`, no write opcode in the G3 build. This overrides the older wording of U-1 in TASKS-kbd.
- **Questions for Marco** (DESIGN-STATUS Q5-1..10): build the Windows image on the bench and only boot it on the M1? Target disk (stick then SSD, or the #103 Arthur partition, which needs a weaker guard)? EDK2 USB stack in a separate `--usbboot` firmware? Layer may read DART ERROR registers? Host re-push at every restart acceptable? Which Mac writes, which disks? Ordinary use under DART bypass needs a new decision? Registry edits in an offline image under F-01? G4 "read-only media" -> disposable stick? Move the first disk write from G3 to G5a, and run G5a before G4?

