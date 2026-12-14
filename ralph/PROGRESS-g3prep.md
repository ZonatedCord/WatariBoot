<!-- SPDX-License-Identifier: MIT -->
# G3 prep (2026-12-14): progress

## HANDOFF
P-1, P-2 done. P-3 and P-4a/b in flight in agents (session 2026-12-14 09:13); if this session is cut, redo them from scratch. B-4 and B-5 are done by Marco's main session on branch `ralph/g3-prep-notes` (message 09:18): skip them here; when that branch is pushed, merge `origin/ralph/g3-prep-notes`, tick B-4/B-5 pointing to its commits. (B-4/B-5 merged at 09:25.) B-1 is also taken by Marco's main session (message 09:26, host-only, no QEMU): skip it here and merge it from `origin/ralph/g3-prep-notes` when handed over.

## Log

### 2026-12-14 09:15 · P-1 [x] Day-6 photo return path, F-45 check
- Commits 62f4f60 (new section `## 0b. Photos and videos: where they go` in `docs/procedures/m3a-day6.md`: one host folder `$HOSTDIR/work/photos/` with `mkdir -p`, `HHMMSS-<step>-<what>` names, `ls`/`shasum` manifest after each soak checkpoint and before any power-off, failed-transfer rule "not evidenced"), 7690f44 (review fixes: mkdir block, power-off pointers in steps 1-3, `work/photos/` + manifest in the section 6 zip list). Checklist note line added; no script options added.
- Verified by Opus: `python3 -I tools/m3a/test_ehw2.py` and `test_ehw3.py` PASS (0 failures). `shasum -a 256` of `tools/m3a/ehw2.py` (85326cb5...), `ehw3.py` (05e62fc7...), `usb_power.py` (cfd723e1...) equal the copies in `$WATARI_DATA/day6-j293/bundle/`, `day6-usbprobe/bundle/`, `day6-usbhost/bundle/` (all nine equal).
- Independent reviewer (Sonnet, read-only): PASS, three low defects, all fixed in 7690f44.

### 2026-12-14 09:18 · P-2 [x] STATUS follow-ups, measured IRQ cross-check
- Commits 3b9e5eb, 137efac (review fixes). `docs/STATUS.md` "Follow-ups from M3a day 1/2": all six items marked done with file:line (stack by dense index `el2/boot/start.S:138-168`; SW_CLR at take `el2/vgic/pirq_aic.c:195-199`; AIC second range covered by range 0 `el2/vgic/maps.c:114`; new IRQ numbers present as **denied, not exposed** in `t8103_denied[]` `el2/vgic/intr_map.c:32-56`, exposing any stays open; GICv2m 16 KB page `el2/vgic/v2m.c`; EL1 vectors `el2/guest/start.S:62-90`). Lines 69-71 (#59) left for B-2.
- New test `t_measured_irqs_vs_ehw0` (`el2/tests/test_intr_map.c`): every wired line of `re/m3a-ehw0-measurements.md` routed (590, 777, 857, 695/698/701) or denied (18 numbers), `n_allow == 6`, `n_denied == 18`, MSI pool 704..735 -> 928..959, NR_IRQ 896. The earlier tests covered only part of it.
- Verified by Opus after merge: `make -C el2 test` ALL TESTS PASSED (`test_intr_map.c: 26 tests, 8246 checks, 0 failed`).
- Independent reviewer (Sonnet): PASS, cosmetic cite ranges and a test comment, fixed in 137efac.

### 2026-12-14 09:25 · B-4 [x], B-5 [x] (done on `ralph/g3-prep-notes`, merged)
- Done by Marco's main session in parallel, docs only: B-5 `docs/design/install-target/OPTIONS.md` (b46f928, fixes 1319d73), B-4 `re/j293-internal-keyboard.md` (60dc557, fixes cb2d423), merged as a0d8421 into this branch. Verified by Marco's main session (author Sonnet, reviewer Haiku, fixes re-checked). This loop checked only that the merge touches those two files and nothing else.

### 2026-12-14 09:24 · P-4 in progress: P-4a [x], P-4b [x]; next P-4c
- P-4a 1d6bd0f + 18203b7 (review): `edk2-apple/WatariM1Pkg/Library/WatariUsbPlatformLib/` pure core `WatariUsbPlatformCore.c` (node parser from property blobs: mode/ctl/gsiv/powered/reg/reg-names, bounded names, duplicates refused, wrap checks, node written only on success), EDK2 glue `WatariUsbPlatformLib.c` (`WatariUsbGetNode` via FdtClient, root cells read from node 0; `WatariUsbRealOps` with DSB after each write), header `Include/Library/WatariUsbPlatformLib.h`, `.dec` `[LibraryClasses]`; fake register file with write log in `tests/`. Not in any DSC/FDF list yet.
- P-4b ab7d55d: closed error set -> panel word, `USB: <m> <s> ok|FAIL <word> ...` formatter capped at 80 chars, always NUL-terminated; unknown status -> "badparam".
- Verified by Opus after merge: lib tests 105 checks 0 failed; WatariDwc3HostDxe tests 2651/0; WatariUsbProbeDxe test_core 112/0, test_block 19/0; `make -C el2 test` ALL TESTS PASSED. EDK2 glue not compiled yet (first compiled in P-4c's `--usbhost` build).
- Independent reviewer (Sonnet): PASS; one LOW (hard-coded root cells) fixed in 18203b7.
- Decisions for Marco (candidates from the author, nothing taken): Q-A one panel word "locked" for EFI_ACCESS_DENIED with the cause in Detail, or separate "locked"/"denied"; Q-B malformed node -> EFI_UNSUPPORTED or a dedicated code; Q-C should the layer emit `watari,dma-type`/`watari,route` at G2 or only from G3 (today not emitted: DmaCoherent/RouteIsLayer stay FALSE); Q-D missing `watari,ctl` is an error in the lib, the drivers default it to 0; Q-E the 80-char limit excludes the NUL (79 chars in an 80-byte buffer).

### 2026-12-14 09:29 · P-5 in progress: P-5a [x]; P-5b not started
- P-5a 5abfb97 + c4415f8 (review): `edk2-apple/WatariM1Pkg/AcpiTables/WatariUsbSsdt.asl.template` (one `XHC<ctl>` device, `_HID "WTRI0001"` per ADR draft-usb-acpi-xhci-node decision 2 (proposed), `_CID` = Q-3 placeholder `@@CID_Q3@@`, `_CCA` = Q-4 placeholder `@@CCA_Q4@@`, `_CRS` one QWordMemory NonCacheable of at most 0x8000 at the controller window start, one level/high exclusive Interrupt, RHUB child); `tools/check-dsdt-usb.py` (stdlib; controller map ATC0 0x382280000/GSIV 809/UID 0, ATC1 0x502280000/GSIV 889/UID 1; forbidden `_DMA`/`_PRW`/`_PSx`/`_PRx`/`_DSM`; one `_CRS`; leftover placeholders fail with `--filled`); `tools/test_check_dsdt_usb.py`.
- Verified by Opus after merge: `python3 -I tools/test_check_dsdt_usb.py` Ran 31 tests OK; the checker on the template prints `ok ... (template)`, exit 0. Author compiled a filled copy with the already-installed `iasl` 20260408 in the scratchpad: 0 errors, 0 warnings.
- Independent reviewer (Sonnet): PASS with defects (two medium false-PASS holes: window could cover the DWC3 globals; no controller/GSIV map), all seven fixed in c4415f8 with negative tests.
- Decisions for Marco (candidates): Q-3 wording in DESIGN-STATUS says `_HID` PNP0D10/PNP0D15 while the ADR puts them in `_CID` with a private `_HID`; the template follows the ADR (proposed); Interrupt Exclusive and window NonCacheable are the author's choices [hypothesis]; `@@END@@` exists because constant folding in resource descriptors was not relied on.

### 2026-12-14 09:31 · B-1 [x] (done on `ralph/g3-prep-notes`, merged)
- Done by Marco's main session, host-only: `docs/design/watari-usb/BENCH-STATUS.md` (U-9/U-10 table, item / exists-missing / evidence), new host-only judges in `tools/m1bench/checks.py` with tests in `tools/m1bench/tests/test_usb_bench.py`; review fixes in 81eb5a0. Author Sonnet, independent Sonnet reviewer (no blockers, five fixes, judges run on the real usb-g2 logs discriminate correctly); Opus of that session re-ran test_usb_bench 31 OK, test_bench 57 OK, check_facts and check_licence ok.
- Verified by this loop after merge: `python3 -I tools/m1bench/tests/test_usb_bench.py` Ran 31 tests OK; the merge touches only the four files above.

### 2026-12-14 09:44 · P-3 merged, QEMU re-run by Opus pending (left `[ ]`)
- Commit 7f3e3c2 (merged 8dfc94f): new `WEL2_RD_SIZE_64K` (8) in `el2/include/wel2_fdt_build.h`, check `rd_size & 0xffff` after ALIGN in `wel2_gfdt_place_ramdisk` (`el2/vgic/fdt_build.c`), message "wel2.ramdisk: size is not a multiple of 64 KiB (F-38)" in `rwhy[]` (`el2/boot/main.c`); tests in `t_place_ramdisk` (accept 0x10000, 0x2ca00000; refuse 0x2c901000, 0x4000, 0x1F000, 0x1001000 at 4K granule; ALIGN still wins); bench sizes padded to 64 KiB multiples in `run-t16a.sh` (0x1010000), `run-winram-stub.sh` (0x4010000), `run-ramdisk-fdt.sh` (+ new negative case `badsize64k`); F-38 and `el2/boot/README.md` updated; `tools/m3a/gfdt_dump.c` message string.
- Author's runs: `make -C el2 test` green; `run-t16a.sh` 6/6 PASS; `run-winram-stub.sh` PASS; `run-all.sh` 47/47; `WEL2_ARGS="wel2.e2h=0 wel2.gran=4k" run-all.sh` 47/47.
- Independent reviewer (Sonnet): PASS, no defects. Notes: `watari-load.py:507-511` rounds to 1 MiB so the loader can never hit the new refusal; `run-winram.sh` without `RAM_BASE` leaves RDPAD off and its raw size is now refused loudly (set `RDPAD=1`); the day-6 bundles' prebuilt `gfdt_dump` and `wel2-*.bin` are the old pair and stay consistent with each other; rebuild both together only if a new layer is shipped.
- Opus after merge: `make -C el2 test` ALL TESTS PASSED (`test_fdt_build.c: 16 tests, 1000 checks, 0 failed`). **Not done:** Opus's own `run-t16a.sh` and `run-all.sh` both configs (the session was cut to 10:00 and the single QEMU slot was used for the P-4c bench). Next session: run them, then tick P-3.
