<!-- SPDX-License-Identifier: MIT -->
# G1b day: `wel2.usb=probe` on the M1 (USB windows read-only, DART verdict on the screen)

> **Run on 2026-12-11 and 2026-12-22** (`docs/STATUS.md`). Kept for the record.

Status (as written before the run): **prepared, not run on hardware.** Written 2026-11-29 for gate **G1b** of `docs/design/watari-usb/` (TASKS U-13b, TEST-STRATEGY section 7 row G1b). Nothing in this procedure is approved by being written: **Marco's go of the day is required**, and so is the G1 read-only day (stage S3) before it.
Facts and tags: **[verified: source]** / **[hypothesis]**. What the bench shows is "bench-consistent", never "works on the M1".

**Day 6 (2026-12-22):** do not build anything and do not use `m3a-payload-g1b` (arm64-only host tools, F-47). The bundle is `day6b-usbprobe` and the commands are those of `m3a-day6.md` section 3; the Build and Dry-run sections below are history.

## What this step does and does not do
- The layer maps the DWC3 window (0x1_0000 bytes) and the two DART windows (0x4000 each) of **one** controller into the guest's stage 2 as **read-only Device** memory, and describes them in the guest FDT (`/watari-usb@<base>`). It does not trap or emulate any of those registers.
- The EDK2 test firmware (`--usbprobe`) contains one extra driver, `WatariUsbProbeDxe`, that **only reads**: the DART status registers (PARAMS1/2, ERROR, CONFIG lock, STREAMS_ENABLE, TCR of the controller's stream) and the DWC3 identification (GSNPSID, GCTL with PRTCAPDIR, GHWPARAMS0). It prints the verdict (`already-bypass`, `can-set-bypass`, `locked-translating`, `no-bypass-support`, `error-pending`, `no-enabled-stream`, and `not-read` when a DART was not read) on the hypercall console (layer log and panel ticker) and, once more, on the screen just before the boot manager starts the self-test, then holds for 20 s so the screen can be photographed.
- **No write path exists**: the reader's only accessor reads 32 bits, and a guest write into a window is a stage-2 permission fault that **halts the layer with its fatal dump** (bench: `write-dart0`, `write-dwc3`). `wel2.usb=dma` is refused at boot and by the loader. `wel2.usb=host` is accepted by the layer only with `wel2.usb.gate=G2` and `wel2.usb.powered=0x7` (DWC3 read/write, DARTs still read-only), and the loader sends it only for `--usb host --gate G2` (G2 still needs Marco's yes on the M1 day).
- Not done: anything on PMGR, I2C, the PD controller, the PHY; no DMA; Windows is not started (the self-test runs and resets).

## Rules (as every hardware day)
1. **Backup first** (Time Machine, finished today, confirmed in chat) before any download, install or hardware step (`CLAUDE.md`). Nothing here downloads or installs anything on the M1 or on Ciani's Mac; the firmware and the bundle are built on Marco's Mac from local sources.
2. The data disk "Arthur Fonzarelli" is never attached to the M1.
3. The loader is the only program that talks to the target; every command is shown before it is run.
4. **One controller per run**, the controller whose port is **not** the proxy port (the port the host cable uses; `[hypothesis]` which one that is on the day: read it from the G1 table). `--usb-ctl 0|1`.
5. No RAM post-mortem is planned (`m1-dram-not-retained`): results are the screen/photo and, with the serial kit, the UART.

## Build (Marco's Mac, before the day)
```
source tools/env.sh
tools/build-edk2-m1.sh --usbprobe          # $WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd (+ .build.txt with usbprobe=1)
WATARI_M1_EFI="$WATARI_DATA/build-m1/WATARI_M1_EFI-usbprobe.fd" WATARI_M1_USBPROBE_OK=1 \
  tools/m3a/build-m1-payload.sh "$WATARI_DATA/m3a-payload-g1b"
( cd "$WATARI_DATA/m3a-payload-g1b/bundle" && shasum -a 256 -c SHA256SUMS )
```
- The production firmware is **unchanged**: `tools/build-edk2-m1.sh` without `--usbprobe` does not contain the driver, and its forbidden-module check now also fails if `WatariUsbProbe` appears in it. The bundler **refuses** a `usbprobe=1` firmware unless `WATARI_M1_USBPROBE_OK=1` is set on purpose.
- The bundle gets `usb_power.py` next to `ehw2.py` and `watari-load.py`.

## Dry run (no device) and the numbers to check
```
cd "$WATARI_DATA/m3a-payload-g1b/bundle"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 0 --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
```
Expected: a line `boot arguments: "... wel2.abi=fdt wel2.gfdt=build wel2.fb=band wel2.usb=probe wel2.usb.ctl=0 wel2.usb.powered=0x7 wel2.hold=1"` (the dry run reports every gate ACTIVE; it reads nothing). The boot-argument string must stay under 250 characters (the layer reads at most 255 and would cut a token): the loader refuses a longer one.

## The run (target in m1n1 proxy mode, after the G1 table says the controller's blocks are powered)
```
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl <N> --m1n1 "$M1N1"        # preview: reads the 3 PMGR gates, sends no wel2.usb argument, never jumps
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl <N> --go --args wel2.hold=1 --m1n1 "$M1N1"
```
- The loader reads the PMGR power-state register of each block (the same sources as `ehw2.py`: the ADT clock-gate of `usb-drd<N>` / `dart-usb<N>`, cross-checked with the static table, e.g. `atc<N>_usb` = PMGR1 + 0x98 / 0xa0), also checks that the ADT `reg` of `usb-drd<N>` is the address the layer maps, and **exits 2 before it sends anything** if any block is not ACTIVE. It refuses `--usb dma` always, `--usb host` unless it comes with `--gate G2` (gate G2, not part of the G1b day), and any hand-written `wel2.usb*` token in `--args`.
- The layer's log (UART/ticker) shows, in this order: `wel2.usb = probe, controller N`, `powered mask = 0x7`, three `USB win ... RO` lines, `stage-2 tables used before/after`.

## Expected on the screen (photo) and abort rules
| Where | Line (at most 80 characters) | Meaning |
|---|---|---|
| layer ticker / UART | `USB win dwc3 0x...382280000 0x...10000 RO`, `... dart0 ... 0x...4000 RO`, `... dart1 ...` | what the guest may touch |
| EDK2 console (screen, ~20 s before the self-test) | `USB: probe ctl=N powered=7 read-only` | header |
| | `USB: dartK cfg=<hex> tcr0=<hex> tcr1=<hex>` and `USB: dartK regs p1=.. p2=.. se=.. err=..` | per DART instance K = 0, 1 (TCR of streams 0 and 1) |
| | `USB: dart verdict <v> (both DARTs, enabled streams)` | **the verdict Marco looks at** (same precedence and names as `ehw3.py`: already-bypass, locked-translating, error-pending, no-bypass-support, no-enabled-stream, can-set-bypass; only streams 0/1 enabled in STREAMS_ENABLE count; `locked-translating`, `no-bypass-support` or `error-pending` means route (a) of the ADR dma-route is closed or needs a look; `already-bypass` / `can-set-bypass` are the open cases, `no-enabled-stream` needs a look) |
| | `USB: dwc3 id=<GSNPSID> core=dwc3 gctl=<hex> mode=<none/host/device/otg> hwp0=<hex>` | the identity and the mode after the hand-over; `FAIL unsupported id=...` if GSNPSID is not 0x5533xxxx / 0x3331xxxx |
- **Abort and next action:** a hang or a reset with no `USB:` line: stop the day, power-cycle, record the last line on the ticker. The most likely cause is `[hypothesis]` that a block lost its power between the loader's check and the read (m1n1's shutdown), which is what G1b measures: then the read path needs an ADT-gated step, not a retry. A layer halt with `unhandled guest data abort` and an IPA inside a window is a **permission/translation fault the reader caused**: record the IPA, do not repeat. Any unexpected `FATAL` line: photo, stop. No retry the same day; Marco sees the verdict before G2 is considered.
- **A halt with an IPA inside a USB window during EDK2, before the reader prints anything,** may be a cache-maintenance operation on the read-only window issued by EDK2's MMU code when it maps the range (stage-2 permission fault on a write-type access) [hypothesis], not a reader bug: record ESR (WnR bit, DFSC 0x0f) and ELR, do not repeat. The bench (QEMU, no caches) cannot show this.
- **The proxy-port controller must be excluded by hand.** The power check cannot tell which controller carries the m1n1 proxy cable (both blocks read ACTIVE); choose `--usb-ctl` from the G1 table and the physical cable, never from the loader's PASS.
- After any reset not explained by the protocol, the G1 reads of that controller are repeated before the next step (a reset may change PMGR, PHY or DART state).

## Bench evidence (QEMU, `-M virt,m1-like=on,wm1-usb=on`, TCG without caches): `tools/m1bench/run-usb-g1b.sh <case>`
Bench-consistent only; it proves what the layer maps and permits and that the reader's lines work against the model, **not** what the real DART/DWC3 hold. Cases and the run logs of the day this was written are in `docs/sessions/2026-11-29-marco-g1b.md`.
