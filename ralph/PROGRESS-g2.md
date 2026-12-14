<!-- SPDX-License-Identifier: MIT -->
# G2 night: progress

## HANDOFF
Window A in progress (started 2026-12-13 23:50). G2-1 done, PR 104 open. In flight since 00:05, Sonnet agents in their own worktrees, all based on c0d7831: G2-2 (loader), G2-3 (layer host, only agent allowed to run QEMU), G2-4 (DWC3 host init + --usbhost build), G2-7 (day-6 procedure), G2-9 (DART brief). If a window ends before they are merged: their branches are `worktree-agent-*` created after 00:00 on 2026-12-14 (check `git worktree list` and `git log c0d7831..<branch>`), review and merge them into ralph/g2-night after verifying.

## Log

### 2026-12-13 23:58, G2-1 gap list [x]
Haiku reader (read-only), key lines re-checked by Opus with sed/grep (`watari-load.py:1021-1023`, `usb_windows.c:128-129`, DIS:150-158, patch 0010:645-667, DESIGN-STATUS Q-2/Q-6).

| Item | Design reference | Status | Evidence |
|---|---|---|---|
| Loader `--gate G2`, `wel2.usb=host` token | PRD FR-13, TASKS U-8 | missing | `tools/m3a/watari-load.py:1021-1023` refuses host |
| Loader refuses `dma` | PRD FR-13 | exists | `watari-load.py:1021-1023`, `221-223` |
| Loader whole-string scan | PRD FR-13 | exists for probe | `watari-load.py:214-230`, `1029`, `1122` |
| Loader power check and mask | PRD FR-15 | exists | `usb_power.py:91-158` (bit 0 DWC3, 1 DART0, 2 DART1) |
| Layer parses `host` | DIS:53, ARCH:116 | differs: refused always | `el2/boot/usb_windows.c:128-129`, gate token refused 154-155 |
| Layer refuses `dma` | PRD FR-13 | exists | `usb_windows.c:130-131` |
| Layer host map: DWC3 RW, DART RO | ARCH:127-131 | missing | `usb_windows.c:200-209` (probe only, `map_dev_ro`) |
| FDT props `watari,dma-type`, `watari,route` | DIS:47-48, ARCH:182 | missing (not needed for G2) | `el2/vgic/fdt_build.c` usb block |
| `WatariDwc3HostInit` steps 1-7 | DIS:129-162, TASKS U-3 | missing | no symbol in repo |
| Build flag `--usbhost` | TASKS U-7 | missing | `tools/build-edk2-m1.sh:18-20,56,59` |
| Payload refuses usbhost as fallback | G2-4 | missing (usbprobe only) | `tools/m3a/build-m1-payload.sh:113-115,141` |
| Bench DWC3/xHCI model | TS:37-40 | exists | `tools/qemu-watari/patches/0010-*.patch` (HF-48/50/55/56) |
| Bench per-register write log, USBCMD R/S, PORTSC | G2-5 | missing (counters only) | patch 0010 ~847 |
| Bench check expects host refusal | - | will change with G2-3 | `tools/m1bench/run-usb-g1b.sh:57` (`fatal:G2`) |
| Layer canary | ADR isolation items 2/5, U-22 | missing | no CRC code in `el2/` |
| Procedure day 6 | G2-7 | missing | `docs/procedures/` has day5-ciani, usb-g1b |

Design points the design leaves open, and the conservative choice taken tonight (all are Marco's to confirm on the PR; none runs on hardware without his yes):
1. **Soft reset bits** (DIS:153 names "soft reset of the core and of the PHY", no register). Choice: `GCTL.CORESOFTRESET` (0xc110 bit 11, as the bench model) asserted, 100 ms, released; PHY reset through the DWC3-internal `GUSB2PHYCFG` (0xc200) and `GUSB3PIPECTL` (0xc2c0) `PHYSOFTRST` bit 31 in the same bracket [hypothesis: Synopsys DWC3 public register map; Linux dwc3 `core.h` read as hardware facts, not copied]. No PHY windows (Q-2: G2 starts without them, as the 2026-12-11 plan proposes).
2. **Step 4** (FLADJ, GSBUSCFG, early SUSPHY: DIS:155, no values in the design): skipped in G2; no value source exists. Recorded so G2 results are read with it in mind.
3. **`USBCMD`** is never written at all in G2 (stronger than "R/S never set"): after the core reset it is read and must show R/S = 0 and INTE = 0 (xHCI 1.2 section 5.4.1: R/S bit 0, HCRST bit 1, INTE bit 2 [verified: xHCI spec, public]); otherwise `devfault usbcmd`.
4. **Canary** (DESIGN-STATUS Q-6 open, TASKS U-22 "only if Marco asks"): G2-6 is in Marco's own night plan, so it is built off by default (`wel2.canary=1`); Q-6 stays his.
5. xHCI window: the code reads CAPLENGTH/DBOFF/RTSOFF instead of assuming the 0x8000 layout (bench uses 0x40/0x4000).
6. Minor drifts recorded, not changed tonight: DIS verdict enum vs `WatariUsbProbeCore.h` (NotRead vs RouteIsLayer), DIS layer API signatures vs cfg structs, PRD FR-15 `EFI_NOT_READY` vs probe's `FAIL not-mapped`.

### 2026-12-14 00:00, G2-2 loader gate (U-8) [x]
Sonnet author (agent branch, commits 2456d73, 90a590d, 00c3c1b), merged into ralph/g2-night. `--gate G2` added; `--usb host --gate G2` sends `wel2.usb=host wel2.usb.gate=G2 wel2.usb.ctl=N wel2.usb.powered=0xM` after the same read-only ADT power check as probe; refused before any proxy call: host without gate, gate without host (none/off/probe/dma), dma always, unpowered block, any `wel2.usb*` token in raw `--args` (checked alone and in the whole string, sorted-mismatch for duplicates). Independent Sonnet review: no blockers; its two should-fix items (a vacuous test loop, missing whitespace/duplicate cases) fixed in 00c3c1b. Opus re-ran after merge: `test_usb_load.py` ALL PASSED (94), `test_watari_load.py` ALL PASSED, `test_monday.py` ALL OK. Note: until G2-3 lands, the layer itself refuses `wel2.usb=host`.

### 2026-12-14 00:05, G2-9 DART driver brief [x]
Sonnet author (commits 60bf5d6, 12758fd), merged. `docs/design/watari-dart/BRIEF.md`, 55 lines: purpose, facts from G1/G1b, three placement options (layer, Windows side, UEFI-side setup plus layer protection) with pros/cons/cost, constraints, Marco's open questions, inputs for a morasca session. Independent Haiku citation check found 11 wrong or loose citations (claims tagged verified that the sources tag hypothesis, a misquote of item 7, G1 vs G1b coverage); all fixed in 12758fd, Opus spot-checked the fixed lines. Open: the "no USB keyboard, internal keyboard later" points come from Marco, not from a repo file.

### 2026-12-14 00:15, G2-4 `WatariDwc3HostInit` (EDK2 test build) [x]
Sonnet author (commits b2df796, 0a5ea0c, 5591daf, 0fcdb25), merged. New driver `edk2-apple/WatariM1Pkg/Drivers/WatariDwc3HostDxe/` (portable core + DXE glue; reuses the probe's F-46 result block files), not a probe path, so probe builds are unchanged. Writes are confined by the core's `Wr()` to GCTL, GUSB2PHYCFG, GUSB3PIPECTL; USBCMD is only read; DARTs are never mapped by the driver; refusal (`mode-not-host`, `powered-incomplete`, `window-missing`, `window-bad`) makes zero accesses; every wait bounded; all accesses 32-bit (CAPLENGTH/HCIVERSION from one aligned dword).
- **Opus catch:** the first version accepted only GSNPSID family 0x5533, but the real M1 reads `0x33313130` (DWC_usb31, family 0x3331) [verified: `docs/sessions/2026-12-11-ciani-01.md` line 21]: it would have failed `unsupported gsnpsid` on the Mac. Now 0x5533/0x3331/0x3332 are accepted, line shows `gsnpsid=0x33313130 usb31`.
- Independent Sonnet review: no blocker; should-fix done in 0fcdb25: window validation (`WuhCheck`: DWC3 len >= 0xcd00, 16 KB alignment, no overflow), FDT `reg`/`reg-names` parse bounded (`WuhParseNode`), reset bits and order tagged [hypothesis] (GCTL bit 11 may be the legacy reset; a `timeout dwc3-reset` or a no-op reset is possible on the M1), FAIL lines carry register values and `prtcapdir=host-left`.
- Build flag `--usbhost` (exclusive with `--usbprobe`; non-flag builds FORBID the module), `build-m1-payload.sh` refuses usbhost as fallback and needs `WATARI_M1_USBHOST_OK=1` as main firmware.
- Opus re-ran after merge: `make -C .../WatariDwc3HostDxe/tests test` 2651 checks, 0 failed; probe block tests 19/0. Build `WATARI_M1_BUILD_TAG=g2 tools/build-edk2-m1.sh --usbhost --bgr8` exit 0 (author), manifest `usbhost=1`, `WATARI_M1_EFI-bgr8-usbhost-g2.fd` sha256 9aa0a241...ef6e, but built from a dirty tree at 5591daf: **G2-8 rebuilds it from the clean branch tip** before bundling.
- Open: FVMAIN has 8 bytes free (any growth of the main FV breaks the build); the DXE glue was not run yet (G2-5 does it on the bench); step 4 (FLADJ/GSBUSCFG/SUSPHY) skipped by choice.

### 2026-12-14 00:40, G2-3 layer mode `host` [x]
Sonnet author (commits a22d4b3, c85e864), merged as b6e410a. `wel2.usb=host` accepted only with `wel2.usb.gate=G2` and `wel2.usb.powered=0x7` (any token order, matches the loader's string); DWC3 window mapped RW Device-nGnRnE XN through new `wel2_s2_map_dev_rw` (same RAM-page guard as RO); DART windows unchanged on `wel2_s2_map_dev_ro` (a guest write stays the fatal permission fault); no PHY windows; `dma` refused before any gate logic; a gate token with any other mode refused; FDT `watari,mode` = host (tested); boot print shows RW/RO per window. Independent Sonnet review: no blockers; its should-fix (test that no USB window intersects guest RAM, mode-neutral E_NONE message, truncated `powered=0x`) done in c85e864. The g1b procedure line about the loader was corrected by Opus at merge.
Opus re-ran after merge: `make -C el2 test` ALL TESTS PASSED (test_usb_windows 15 tests / 451 checks); `el2/boot/run-all.sh` **47 PASS, 0 FAIL** (the suite has grown past the "15" of the prompt); `WEL2_ARGS="wel2.e2h=0 wel2.gran=4k" el2/boot/run-all.sh` **47 PASS, 0 FAIL**.

### 2026-12-14 00:50, G2-5 bench, in progress: step 2 of 3 (next: screenshot of the result block, G2-5b agent)
- Step 1 (G2-5a, merged): QEMU model patch 0011 (GSNPSID default 0x33313130 as the real M1, PHY reset bits, 2 root ports, PORTSC overlay, per-write log `WM1-DWC3 W`, always-on `USBCMD-WRITE` watch and exit counters, `stuck` variants that ignore the release write), built into a separate image `$WATARI_DATA/qemu-watari/work-g2.sparseimage` attached at `/private/tmp/watari-qemu-g2` (recorded in INSTALLED.md and the uninstall script). Independent Sonnet review: one blocker (stuck variants did not stick) and three should-fix, all fixed in 828dd0a. `tools/m1bench/run-usb-g2.sh` added.
- Step 2: Opus ran `tools/m1bench/run-usb-g2.sh all`: **ALL PASS** (host-ok, reset-stuck, bad-id, refuse-dma, host-nogate). Runs in `$WATARI_DATA/run/usb-g2/*-20261213T2343..Z`.
  - host-ok UART: `USB: dwc3 gsnpsid=0x33313130 usb31`, `USB: dwc3 reset ok`, `USB: dwc3 gctl=30c11004 prtcapdir=host`, `USB: xhci caplength=40 hciversion=0100 HCH=1 CNR=0`, `USB: xhci usbcmd=00000000 usbsts=00000001 ports=2`, `USB: xhci hcsparams1=02000101 hccparams1=00087001 AC64=1`, `USB: port0 portsc=000202a0 CCS=0 PED=0 speed=none`, `USB: port1 portsc=00020ea1 CCS=1 PED=0 speed=hs`, `USB: dwc3 host ok`, `USB: host init done, holding 20 s`.
  - Model write log (all DWC3 writes of the run): `W off=0xc110 val=0x30c12804` (core reset set), `0xc200 0x80002400`, `0xc2c0 0x80010e02` (PHY resets set), `0xc110 0x30c12004`, `0xc200 0x00002400`, `0xc2c0 0x00010e02` (released), `0xc110 0x30c11004` (PRTCAPDIR host); exit line `xhci_reads=7 xhci_writes=0 dma_ok=0 dma_fault=0 usbcmd_writes=0 rs_set=0 dwc3_writes=7 core_resets=1 phy_resets=2`.
  - reset-stuck: `dwc3 host FAIL timeout dwc3-reset gctl=30c12804 u2=80002400 u3=80010e02`, usbcmd_writes=0. bad-id: `FAIL unsupported gsnpsid=12345678`, dwc3_writes=0. `wel2.usb=dma` refused at boot on the bench; host without the gate refused.

### 2026-12-14 01:00, G2-8 bundles [!] (built and checked; preflight blocked only by the host setup)
Sonnet worker, no code changes. `build-m1-payload.sh` refuses any firmware with a non-empty `build_tag`, so the test firmwares were rebuilt **untagged from the clean tree 9aad269** (as day 5 did); the tagged `-usbhost-g2`/`-usbprobe-f46` files are dirty builds and are **not** for the Mac. Firmware in `$WATARI_DATA/build-m1/`, manifests dirty=0:

| Firmware | Commit | SHA-256 |
|---|---|---|
| `WATARI_M1_EFI-bgr8.fd` (j293 normal, bgr8, same file as day 5) | 30d015a | `1be37ac050d6845476095da12716ac86ce1f6696af5c72cfc5427fe784e53c00` |
| `WATARI_M1_EFI-bgr8-usbprobe.fd` (F-46 included) | 9aad269 | `db94ed54ce3b525194179fc08e52529abbfad3ef06dd97bf7f078ac9b6172126` |
| `WATARI_M1_EFI-bgr8-usbhost.fd` (G2) | 9aad269 | `a5e075d645230be6209b4273abd85039d27d437b45f8d74f8329fad62f898544` |

Opus checked: every EDK2 commit between 30d015a and the branch tip touches only the USB test drivers (excluded from the normal j293 build) or a tidy-up, so the day-5 j293 firmware is still current.
Bundles (`<folder>/bundle/`, 18 entries each incl. fixed `ehw2.py`, `ehw3.py`, `usb_power.py`, `wel2-m1.bin`, `wel2-chain.bin`, `watari-load.py`, `monday.py`): `$WATARI_DATA/day6-j293`, `day6-usbprobe` (`WATARI_M1_USBPROBE_OK=1`), `day6-usbhost` (`WATARI_M1_USBHOST_OK=1`). SHA256SUMS (62 files) sha256: j293 `25774e11...8ef2` (`25774e11d8f51c3b552624d911f5ea590e0e3cc11bf96eb0ac1735af47c18ef2`), usbprobe `ecc3fb82d32882d8885c8eb26faff2226459ca6e475d324ea5aaead6e56b72f1`, usbhost `7ed52400568d91da82622d4eb0ad5539e70ee374624ef83b9ba32be4e791fcc4`. Opus re-ran `shasum -a 256 -c SHA256SUMS` in all three: 0 mismatches.
Preflight (`python3 -I tools/m3a/monday.py --bundle <b> --out <scratch> preflight --no-record`, read first: local hashing and dumps only): **PREFLIGHT FAIL in all three on one item only**, `FAIL HOSTDIR: not set: source ~/WatariBoot-host/env.sh first`; all other items PASS (bundle files, SHA256SUMS 62 OK, monday.py covered, firmware manifest j293/no tag/no PCD, firmware SHA = manifest, fdt_m1_dump, gfdt_dump, loader --help, free disk). `~/WatariBoot-host/` does not exist on this Mac (the host setup with venv and m1n1 checkout lives on Ciani's host Mac); creating it would need installs, forbidden tonight. **For Marco:** decide which Mac is the day-6 host; on that Mac preflight must be re-run (the venv/m1n1 items have not run). Note: the bundled `wel2-*.bin` come from 9aad269, so they contain the layer host mode and the (off by default) canary.

### 2026-12-14 01:10, G2-6 canary, in progress: step 2 of 3 (next: run-all both configs, then a band screenshot)
- Step 1 (merged, commits a8fb436, 451516b, ce6f548): `wel2.canary=1` (off by default), CRC32 of `.text`, rodata (`.rela.dyn`+`.rodata`+`.data.rel.ro`) and the used stage-2 table pool, at most 64 KB per slice once a second from the exit tail with a try-lock, `dc civac` before each slice, sticky `LAYER CRC BAD <region>` re-asserted on the band; test hook only in `make -C el2/boot chain-canary` (`WEL2_CANARY_TEST`). Independent Sonnet review: no blockers; should-fix done (civac, sticky band, idle-core note, clean, nm proof: no hook symbols in `build/` and `build-chain/` images). Stage 2 static after boot [verified by the reviewer: only `stage2_init` maps, `main.c:547-570`].
- Step 2, Opus on QEMU TCG (virt, 4 cores, EDK2 on top):
  - `build-canary-chain`, `wel2.canary=1 wel2.canary.test=flip`: `canary on: CRC32 of TEXT+RODATA+S2, bytes = 557056`, `canary TEST: flipped one rodata byte (g_can_victim[0])`, then `LAYER CRC BAD RODATA (... detection only, the layer carries on)` 6 s after boot.
  - normal `build-chain`, `wel2.canary=1`: EDK2 reaches `BdsDxe: Press any key`, `canary: first full pass OK, slices = 9`, `worst slice so far, ticks = 1083000` at 1 GHz counter = **1.08 ms per slice under TCG emulation** (not representative of the M1; the M1 number comes from the band on the day). Boot pass 3.2-4.3 ms.
  - normal build with `wel2.canary.test=flip`: `FATAL: wel2.canary.test is only accepted by a bench build`, halted (as designed).

### 2026-12-14 01:20, G2-7 procedure `docs/procedures/m3a-day6.md` [x]
Sonnet author (commits 388bfa8, e67e34c, 6ac3b9c, 8fec3ca), merged. Day-5 structure: before (backup, Marco's yes, bundles and hashes, preflight on the host Mac), soak again (W2, 8 cores, photos 0/5/10/15/20 min, two photos 30 s apart for CATCH, then macOS), G1 both controllers with the bundled fixed `ehw3.py` (F-45), G1b controller 1 with the usbprobe bundle (verdict steady on several photos), G2 controller 1 with the usbhost bundle and Marco's mouse receiver (not Logitech) through a USB-C to USB-A adapter, plugged before boot; expected lines are the bench lines of G2-5; failure forms from `WatariDwc3HostCore.c`; abort rules (a reset: record, stop, G1 again before anything else, no retry the same day; G3 not on this day; dma refused); one step per power cycle; what to bring back.
Independent Sonnet review checked every command against the scripts at that commit (help outputs and `ehw3.py --ctl 1 --dry-run` only): **no wrong command**; hashes, G2 lines and failure strings match their sources; six imprecisions (global `--bundle` placement, bundle path vs `$HOSTDIR/work/day6-*`, reference file not in bundle, the `rate-ok` gate now resolved, numbering, firmware commit wording) fixed in 8fec3ca; Opus spot-checked the fixed lines.
Open for Marco: which Mac is the day-6 host (preflight must pass there); which physical port is controller 1 [hypothesis].
- G2-6 step 2b (01:10): with the canary merged (and G2-5b bench scripts), Opus re-ran `el2/boot/run-all.sh` **47 PASS, 0 FAIL** and `WEL2_ARGS="wel2.e2h=0 wel2.gran=4k" el2/boot/run-all.sh` **47 PASS, 0 FAIL**. Next: band screenshot (`el2/boot/run-canary.sh`, agent in flight).
- G2-6 step 3 (01:35, commit 70162ad, merged): `el2/boot/run-canary.sh [bad|ok|all]`. `bad`: chain-canary build, test guest `m1guest.bin` + `wel2.hold=1` + fake panel `wel2.fakefb8` 1280x800 + `wel2.fb=band` + `wel2.canary=1 wel2.canary.test=flip` (plain EDK2 cannot run with `wel2.fb=band` without `gfdt=build`); in the bench build only, the hold park loop keeps calling `canary_poll()` (a held layer has no guest exits). `ok`: normal chain + EDK2, `first full pass OK, slices = 9`, `worst slice so far, ticks = 1300000` (1.3 ms under TCG). Both PASS. **Screenshot checked by Opus with Read**: `$WATARI_DATA/run/canary/bad-20261214T002448Z/screen-canary-bad-band.png` shows the band with red `LAST ERROR: LAYER CRC BAD RODATA` and the ticker line, layer still running (`GUEST PASS 12 FAIL 0`). Opus verified the main.c change is `#ifdef WEL2_CANARY_TEST` only: the normal `build-chain/wel2.bin` is byte-identical before and after the merge (sha1 f9a0e626...), `make -C el2 test` ALL TESTS PASSED.

### 2026-12-14 01:35, G2-6 layer canary [x]
All criterion items met: host test (CRC unchanged across ticks, flipped byte detected), bench run with the corrupting hook showing `LAYER CRC BAD` on the band (screenshot above), `run-all.sh` 47/47 in both configs. Off by default; enabling it on the M1 stays Marco's decision (DESIGN-STATUS Q-6). The per-slice cost on the M1 is still to be read from the band on a hardware day.
