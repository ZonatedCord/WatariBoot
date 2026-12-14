<!-- SPDX-License-Identifier: MIT -->
# Keyboard night (2026-12-14/15): progress

## HANDOFF
Session: end 22:55, last: no
Session A started 18:09 (on branch ralph/kbd-night already, no lock, clean tree).
Backup check: PASS 2026-12-14 18:12 (`diskutil apfs listSnapshots "/Volumes/Time Machine"`: latest backup snapshot 2026-12-14-091343, a new backup running at 68%; `tmutil latestbackup` needs Full Disk Access, not used).
EULA: yes. Marco, 2026-12-14, in his session: "Sì, autorizzo" to accepting the licence terms of Visual Studio Build Tools and the WDK, to install them in the build VM on Arthur (only those, only from Microsoft, after the backup check).

## Log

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

