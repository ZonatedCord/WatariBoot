<!-- SPDX-License-Identifier: MIT -->
# Framebuffer shadow (F-44): BGRX8 for Windows, x2r10g10b10 for the panel

Status: implemented in the layer, verified on the QEMU bench (night of 2026-11-28); NOT yet run on the M1.
Claims are marked **[verified: source]** or **[hypothesis]**.

## Problem
- The j293 panel is `x2r10g10b10` (X[31:30] R[29:20] G[19:10] B[9:0]) [verified: `docs/sessions/2026-11-24-marco-02.md`, F-44].
- The firmware's GOP reports BGRX8, so Windows writes 8-bit pixels (X[31:24] R G B, the X byte 0xFF in some pixels and 0x00 in others) straight into the panel. The panel decodes them as 10-bit: desktop (24,0,82) shows as (252,128,20), the white dialog as (3,255,255) [verified: photo IMG_6226 against the bench model, marco-02 diary].
- A bench screenshot read as 8 bit (`shot-NNNN-as8.png`) looks right and proves nothing about the panel. Only `shot-NNNN.png` counts.

## Mechanism
- The layer carves a **shadow buffer** out of guest RAM, `x8r8g8b8`, the size of the guest part of the panel (`wel2.fb=band` keeps the top band for the layer). The guest FDT's `simple-framebuffer` node points at the shadow and says `x8r8g8b8`; the panel itself is no longer in the guest's map [verified: `el2/boot/run-fb.sh`, FDT check; `el2/boot/main.c` `fbshadow_start`].
- The shadow is mapped to the guest Normal non-cacheable (`wel2_s2_map_fb`) [verified: source, `el2/boot/fbshadow_hw.c` header].
- The layer converts shadow to panel in **slices**, polled at the end of every EL2 exception (`fbshadow_poll`; no timer, no extra IRQ). Per pixel the X byte is ignored, each 8-bit channel is widened to 10 bits by replication (`c10 = c8<<2 | c8>>6`, so 0xFF becomes 0x3FF, 0 stays 0), and the top two panel bits are 0 [verified: `el2/vgic/fbshadow.c`, 11 host tests in `el2/tests/test_fbshadow.c`, `make -C el2 test`].
- Before reading a slice the layer invalidates (DC CIVAC) the shadow lines it is about to read; after writing it issues DSB SY [verified: source].
- At the final SYSTEM_RESET the whole shadow is converted once more, so the last picture stays on the panel (`fbshadow_final`); the layer's own report is never painted over (`fbshadow_stop`) [verified: source].
- Not active when: panel is already `x8r8g8b8`, `wel2.fb=layer`, `wel2.fbshadow=off`, or no room for the carve. A WARNING says why; never fatal [verified: source].

## Switch
- `wel2.fbshadow=off` restores the pre-F-44 behaviour (the guest writes the 10-bit panel directly, node format `x2r10g10b10`). `wel2.fbshadow=on` is the default. Any other value: WARNING, stays on [verified: `run-fb.sh` case `fdt-band-noshadow`; `run-m1-9.sh` with `WEL2_ARGS=wel2.fbshadow=off`, both PASS].

## Cost
- At most 1/16 of the guest rows per slice (`WEL2_FBS_SLICES`), at most one slice start per 1/(30*16) s, and after a slice that took T the next one starts no earlier than 9 T later: duty at most 10% of one core's time by construction [verified: `wel2_fbs_sched_*`, host tests]. Whole panel refreshed about 30 times per second when the machine is fast enough, slower otherwise.
- Memory: one extra buffer, 1280x592x4 = 2.9 MB on the bench panel; on the 2560x1600 j293 with a 360-row band, 1240 rows x 10240 B = 12.7 MB (0xC1C000) [verified: arithmetic].
- The real cost on the M1 (slice time at the M1's memory bandwidth, effect on interrupt latency while a slice runs) is not measured [hypothesis]. A slice runs inside an EL2 exit with the guest stopped on that core; 1/16 of 1240 rows is 78 rows, about 0.8 MB read and written [hypothesis for the time].
- Bench result: no measurable change in time to Windows Setup (see Verification).

## Risks
1. **Cache coherence on the M1** [hypothesis]. QEMU TCG has no caches, so the bench cannot show a mistake. The argument: the guest's stores are non-cacheable through stage 2 and reach memory; EL2 never writes the shadow after the first clean+invalidate zeroing, so its cache lines are clean and only stale; CIVAC before each read drops them. If the M1's stage-2 attribute combination (guest stage 1 Normal WB, stage 2 Non-cacheable) does not behave like the Arm ARM says, a slice could convert stale lines: visible as old rows. To check on the first hardware run: scrolling text in Setup, and compare with `wel2.fbshadow=off`.
2. **Placement against the real `usable[]`** [check, not done on the M1]. `wel2_fbs_place` takes the top of the highest-address guest RAM range after every other cut and keeps clear of the RAM disk, the loader FDT, the pmlog, the layer block and the EDK2 image, and at least 256 MB above the guest entry. With the W2 ranges of 2026-11-24 (`0x812200000..0x9de000000` last) the shadow would land around `0x9dd3e4000` by hand arithmetic [hypothesis]; `watari-load.py --rung D0` preview (gfdt_dump) has not been run with the shadow. It must show the shadow outside every `/memory` range Windows sees and outside the DART-visible ranges. On the QEMU bench it sat at `0xff934000` (c1-e1) and the FDT check shows `/memory` clear of it [verified: `run-fb.sh`].
3. **Stage-2 table pool.** The pool is 24 tables; the bench Windows run with the j293 map used 22 (`tables used = 0x16`), 21 on the earlier `run-fb.sh` colour case [verified: marco-02 diary]; this night's Windows log: 22 [verified: serial.txt of `a0-1128-c8-notc`]. Little margin: another stage-2 feature (extra window, finer split) may need `WEL2_S2_POOL_BYTES` raised. Exhaustion is FATAL with a clear message [verified: `main.c`].
4. **Guest memory shrinks** by the shadow size, and the guest cannot see the panel's real format any more: anything that assumes it can program the panel directly (a native display driver) must use the layer's mapping or `wel2.fbshadow=off`.
5. The bench GOP/Windows path uses the BGR8 firmware; a firmware that honours the node's `x2r10g10b10` would still work with `fbshadow=off` [verified: `run-m1-9.sh` both modes].

## Verification (bench, 2026-11-28/29)
- `run-fb.sh`: all cases PASS, incl. `fdt-band` and `fdt-band-noshadow`; `run-m1-9.sh` PASS (shadow on: exact 10-bit bars 0x3FF00000 / 0x000FFC00 / 0x000003FF; `fbshadow=off`: old 0x3FC... bars).
- WinPE to Setup, `PANEL=10`, 1280x800, band 208 rows: `j293-e1` 1 core and `j293` 8 cores `trap-notc`. The new `shot-NNNN.png` equals the old 8-bit run's `-as8.png` in every Windows pixel (0 mismatched of 757760, max channel difference 0), band palette ok (`tools/m3a/colour_gate.py` and an independent PIL comparison). Setup is reached at the same shot index as in the 8-bit run (shot 7; the shots are 30 s apart, so the resolution is 30 s). The times 223 s / 227 s (1 core) and 202 s / 205 s (8 cores) come from different clocks (`run.out` against `pc.log`) and are not a measured difference; the 8-core 1124 run only has shots 2-9.
