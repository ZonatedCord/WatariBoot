<!-- SPDX-License-Identifier: MIT -->
# watari-usb: bench part 3 status (U-9, U-10)

Date: 2026-12-14. Task B-1 of `ralph/TASKS-g3prep.md`. Scope: what exists of the M1-like bench for TASKS.md U-9 (model items) and U-10 (checks U1-U11 of TEST-STRATEGY.md section 3). Host only: nothing was run on QEMU or hardware for this table; "ran" below cites earlier runs. A bench PASS is bench-consistent, never a statement about the real M1.

Legend: **exists** (written and, where it needs QEMU, already run), **partial** (a judge or model exists, a named piece is missing), **missing**. "Host-only judge" = a pure function in `tools/m1bench/checks.py` with a test in `tools/m1bench/tests/test_usb_bench.py`. The new judges of B-1 are not wired into any run script (they cannot be tested without QEMU); the scripts keep their own grep judges.

## U-9 model items

| Item | State | Evidence | Next step |
|---|---|---|---|
| DART initial states (unlocked-bypass, unlocked-translate-empty, locked-translate-empty, locked-bypass, error-pending, no-bypass-support), two instances | exists, ran | variant HF-33 in patch 0010 (`tools/qemu-watari/patches/0010-hw-arm-add-wm1-dart-and-dwc3-xhci.patch`, ledger rows listed in `tools/m1bench/variants.conf`); 29 P3 scenarios as declared on 2026-11-28 (`docs/sessions/2026-11-28-marco-01.md:52`) | none |
| Lock / error / no-bypass variants (HF-33 locked, HF-47 write-raises-error, HF-46 stuck-busy, HF-61 stream-disabled) | exists, ran | patch 0010 variant table (HF-46/47/61); judged in `checks.py` `expected_usb`/`judge_usb` (U4, U6) | none |
| AC64 option | exists, ran | patch 0010 line 174 (`HF-53` ac64-on/off), line 883 (`wm1-ac64` property), line 959 (`DEFINE_PROP_BOOL`) | none |
| xHCI/DWC3 at 0x382280000 behind the DART | exists, ran | patch 0010 line 45 (`WM1_DWC3_BASE 0x382280000ULL`); G2 registers, write log, exit counters in patch 0011 (line 88, 96, 154); `run-usb-g2.sh` ALL PASS (`ralph/PROGRESS-g2.md`, G2-5 entries) | none |
| AIC 777 (xHCI) and 781 (DART, two lines ORed) | exists, ran | patch 0010 lines 44-49 (`WM1_DWC3_IRQ 777`, `WM1_DART_IRQ 781`); levels read by the probe and judged by U8 | the layer side (vSPI 809) is not observable on the bench, see U8 |
| Per-register DWC3 write log, USBCMD R/S watch (G2) | exists, ran | patch 0011 (`WM1-DWC3 W off=`, `WM1-DWC3 USBCMD-WRITE`, counters `usbcmd_writes`, `rs_set`, `dwc3_writes`); judged by shell in `run-usb-g2.sh` `common()`, and now by `checks.judge_g2_invariants` | wire `judge_g2_invariants` into a G2 report after the next QEMU slot (untested on QEMU) |
| Stale doc line "0010/0011 only syntax-checked" | fixed | `docs/design/m1-like-bench/TASKS.md` row P3-1/P3-2 now cites the runs | none |

## U1-U11 (TEST-STRATEGY.md section 3)

| Check | State | Evidence | Next step |
|---|---|---|---|
| U1 `wel2.usb=off` (tables byte-equal, no node, no `USB win` line) | partial | `run-usb-g1b.sh` case `off` (line 49, judge `halt:0x382280000`) and `edk2-off` (line 64): the window is unmapped and the driver finds no node. Byte-equal stage-2 tables are not compared by any script | needs a QEMU run for a table dump diff, or a layer host test comparing the built tables with and without the option |
| U2 window modes; `host`/`dma` without gate fatal | partial | `run-usb-g1b.sh` `write-dart0`, `write-dwc3` (halt on permission fault), `refuse-host`, `refuse-dma`; `run-usb-g2.sh` `refuse-dma`, `host-nogate`, `host-ok`. **New:** `judge_refusal(uart, "dma"\|"host-nogate")` (host-only, texts checked against `el2/boot/usb_windows.c:133,180`). Missing: the `dma` mode "all allowed" half (G3 not implemented, refused by design) and "the log lists each window with its permission" | the allowed-writes half of `dma` waits for gate G3 code |
| U3 FDT node `/watari-usb@382280000` | partial | `run-usb-g1b.sh` `edk2` reads the node through the driver; no golden dtc dump compare in the bench | host test: golden text for the node and byte-identical blob with the option off (layer host test, no QEMU) |
| U4 DART verdict matrix | exists, ran | `checks.py` `judge_usb` U4; tests `test_usb_bench.py` (`JudgeRules.test_u4_*`, `DeclaredOutcomes`) | none |
| U5 DWC3 host init variants | partial to exists | probe strings judged in `judge_usb` U5 (unsupported, timeout dwc3-reset, timeout xhci-halt, timeout xhci-ready; the run ended). **New:** `judge_host_fail` (host driver FAIL lines, early, no hang, no USBCMD write, no DWC3 write before the id check) and `judge_no_ssdt`. Note: the host driver has one xHCI wait, so HF-55 `hch-never-set` and `cnr-stuck` both read `timeout xhci-ready` there (`WatariDwc3HostCore.c:361`); only the probe says `timeout xhci-halt`. No SSDT driver exists in the tree (the only SSDT text is `WatariM1RamDiskDxe`, NVDIMM, not USB), so `judge_no_ssdt` is a guard for the day one appears. "The ready protocol carries the error" has no source yet | G2 QEMU cases `reset-stuck`, `bad-id` already exist (`run-usb-g2.sh`); add `hch-never-set`/`cnr-stuck` cases and wire the judges after the next QEMU slot |
| U6 bypass width matrix | exists, ran | `judge_usb` U6, B10, B11; 29 P3 scenarios | none |
| U7 `HCCPARAMS1.AC64` | exists on the probe, partial on the driver | `judge_usb` U7 (the early line, probe side). **New:** `judge_ac64` standalone, covers AC64=0 fail-early, AC64=1 proceeds, and reads the driver's `AC64=n` line. The G2 host driver does no DMA, so it has no "fail early" line of its own | the driver-side fail-early belongs to G3 code (`WatariDartDxe`/DMA path); until then the AC64 judge on a driver-only log reports SKIP ("not decisive") for AC64=0 |
| U8 interrupt route (AIC 777/781, storm) | partial | `judge_usb` U8 reads levels at 777 and 781 and the DART storm counter. **New:** `judge_irq_storm` (model-side storm counter from `qemu.err`, shared `dart_storm`). Not observable on the bench: guest SPI 809 delivered as a level vSPI, masked from ack to EOI, "no storm over 10 000 injected fires", 778-780 and 736 denied | **layer work:** a counter or log line for denied/masked lines in `pirq_aic.c`/`intr_map.c` and an injection path; then a layer host test (no QEMU) for the 10 000-fire claim |
| U9 window hides globals (B12) | missing | no script reads at +0xc110 through a 0x8000 mapping. `run-usb-g1b.sh` `u9-gctl` (line 52) covers the four-granule configuration (the read at +0xc110 works, usbreader.c line 171) | **layer work:** the release call (TASKS U-19, `WEL2_USB_RELEASE`, not written; Marco's approval Q-5), then a bench case for the 0x8000 configuration; needs a QEMU run |
| U10 EDK2 `usb-kbd` / `usb-storage` behind the DART | missing | the only QEMU usb-kbd/usb-storage use is `tools/run-qemu-windows.sh` (stock xHCI, not the modelled controller). No EDK2 USB stack on the M1 package | **EDK2 work:** an xHCI + mass-storage test build for the modelled controller (gate G3 scope), plus QEMU `-device usb-kbd,usb-storage` on `wm1-usb` and a monitor key test; needs a QEMU run |
| U11 quiesce at ExitBootServices | missing | no quiesce code in `WatariDwc3HostDxe` or `WatariUsbProbeDxe` (grep of ExitBoot/quiesce, no hit). The G2 driver never sets USBCMD.R/S, so `HCH` stays 1 trivially | **layer/driver work:** quiesce path (G4 scope), then a bench check of `USBSTS.HCH=1` after ExitBootServices and a no-op second call |

## Host-only judges added by B-1

All in `tools/m1bench/checks.py`, section "Part 3b", tests in `HostOnlyJudges` of `tools/m1bench/tests/test_usb_bench.py`:

| Judge | Check | Reads |
|---|---|---|
| `judge_refusal(uart, which)` | U2 (dma and host-without-gate refusals, G2 invariant "wel2.usb=dma refused") | FATAL and halted lines of the layer; no USB line afterwards |
| `judge_g2_invariants(qemu_err)` with `dwc3_counters` | G2 invariant (USBCMD.R/S never set in host mode) | `WM1-DWC3 xhci_reads=...` exit line, `USBCMD-WRITE` lines |
| `judge_host_fail(uart, qemu_err, want, timed_out)` | U5 "fails early, no hang" | `USB: dwc3 host FAIL <why>` |
| `judge_no_ssdt(uart)` | U5 "no SSDT in a test build" | whole log; line pattern is a [hypothesis] until an SSDT driver exists |
| `judge_ac64(uart, above4g)` | U7 both AC64 cases | probe `xhci ... ac64=` or driver `AC64=` line, `reason=ac64-0-fail-early`, dma line |
| `judge_irq_storm(qemu_err)` with `dart_storm` | U8 storm counter (model side) | `WM1-DART inst=N ... irq_rises=K` |

`judge_usb` now calls `dart_storm` instead of its inline copy (same limit, 3).

## What still needs a QEMU run, the layer, or EDK2

- QEMU run (the single slot): wire and calibrate the B-1 judges on real logs; G2 cases for `hch-never-set` and `cnr-stuck`; U1 table diff; U9 0x8000 configuration once the release call exists; U10; the U12 Windows binding run (TASKS U-11).
- Layer work: U9 release call (U-19), U11 quiesce, U8 vSPI observation (injection and a denied-line counter).
- EDK2 work: U10 xHCI and mass-storage driver on the modelled controller; U12 SSDT (`WatariUsbSsdtDxe`, TEST-STRATEGY 4.5).
