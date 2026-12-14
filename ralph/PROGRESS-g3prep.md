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
