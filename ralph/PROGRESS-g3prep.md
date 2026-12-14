<!-- SPDX-License-Identifier: MIT -->
# G3 prep (2026-12-14): progress

## HANDOFF
P-1 done. P-2 and P-3 in flight in parallel agents (session 2026-12-14 09:13); if this session is cut, redo them from scratch.

## Log

### 2026-12-14 09:15 · P-1 [x] Day-6 photo return path, F-45 check
- Commits 62f4f60 (new section `## 0b. Photos and videos: where they go` in `docs/procedures/m3a-day6.md`: one host folder `$HOSTDIR/work/photos/` with `mkdir -p`, `HHMMSS-<step>-<what>` names, `ls`/`shasum` manifest after each soak checkpoint and before any power-off, failed-transfer rule "not evidenced"), 7690f44 (review fixes: mkdir block, power-off pointers in steps 1-3, `work/photos/` + manifest in the section 6 zip list). Checklist note line added; no script options added.
- Verified by Opus: `python3 -I tools/m3a/test_ehw2.py` and `test_ehw3.py` PASS (0 failures). `shasum -a 256` of `tools/m3a/ehw2.py` (85326cb5...), `ehw3.py` (05e62fc7...), `usb_power.py` (cfd723e1...) equal the copies in `$WATARI_DATA/day6-j293/bundle/`, `day6-usbprobe/bundle/`, `day6-usbhost/bundle/` (all nine equal).
- Independent reviewer (Sonnet, read-only): PASS, three low defects, all fixed in 7690f44.
