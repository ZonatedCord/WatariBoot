<!-- SPDX-License-Identifier: MIT -->
# M3a: make the USB port see a device (the ladder, F-56)

Status: **run on the M1 on 2026-12-27: `RESULT rung A (u-boot order) shows a device`** (F-56). Design: `docs/adr/draft-usb-host-ladder.md`. Replaces steps 6 and 6b of `m3a-day7.md`. Host: the Arduino UNO Q (`m3a-host-unoq.md`).

**In one jump** the firmware tries up to three ways of starting the USB controller and stops at the first that sees a device: **A** as U-Boot, **B** as our G2 plus Linux extras, **C** as B after power-cycling the USB2 PHY in host mode. With a USB stick it then reads it, **without writing to it**.

## Marco's yes, twice, that day
1. **The jump:** controller running with DMA by DART bypass (provisional terms of 2026-12-11: bypass can reach all RAM until power-off).
2. **Rung C:** the first writes ever to the USB2 PHY and the pipehandler of controller 1. Volatile registers; m1n1 writes the same blocks at every boot.

Recommended: both, so that one jump tries everything. With only the first yes the ladder ends after B.

## Before
- Backup of the M1 done today. M1 charged: its charger port is used by the stick.
- USB **G1** (`ehw3.py`) on both controllers the same day: `CanSetBypass` on controller 1, and **controller 1 is not the proxy port**. Not clear: do not go on. **G1b** (`day7b-usbprobe`) passed.
- A stick with a light and nothing important on it, best directly or through a plain adapter. **With only a hub (Marco, 2026-12-27):** allowed: the stick alone in it, no charger, no HDMI, no mouse receiver; note the hub's light too. The hub is itself a device, so `CCS=yes` counts in full; a `CCS=no` keeps a small doubt on the hub (it works on this port under macOS without a charger). Plug it into the M1's second port **before power-on and do not touch it**: a replug proves nothing.
- `usbport.py --ctl 1 --cd3217` with the stick in (step 5 of day 7), also Marco's yes: it says whether the port chip gives 5 V.

## Commands
Bundle `day7b-usbladder`, in Marco's terminal on the board, M1 freshly booted in m1n1:
```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/work/day7b-usbladder" && sha256sum -c SHA256SUMS
export M1N1DEVICE=/dev/serial/by-id/<name ending in -if00>
L="--edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1"
C="--usb-phy-host --confirm-usb-phy-write"            # leave C empty without the second yes: C=""
python3 watari-load.py --rung D2 $L $C --dry-run --args wel2.hold=1        # no device
logged ladder-d0 python3 watari-load.py --rung D0 $L $C                    # preview, never jumps
```
The `boot arguments` line must hold `wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=1 wel2.usb.powered=0x7`, and with C also `wel2.usb.phy=host`. Then, after Marco's "go", with the camera already running:
```sh
logged ladder-jump python3 watari-load.py --rung D2 $L $C --go --args wel2.hold=1
```

## What to film and read
Film **from the jump to the reset**, whole panel. The block is at the bottom. Write down whether the stick's light is on, and when it changes. At the end the result stays about 60 s: at least four sharp photos.

| Line | Meaning |
|---|---|
| `USB: rung A (u-boot) CCS=yes at N ms` | this way sees the device |
| `USB: rung A (u-boot) CCS=no in 10 s, halted` | it does not; the next one starts |
| `USB: phy ... sig=`, `phy after sig=` | PHY before and after rung C |
| `USB: dev vvvv:pppp speed= class=` | the device answered: it is really enumerated |
| `USB: h1=`, `h2=`, `h3=` | three reads of the first 64 MiB; they must be equal |
| `USB: stop ... halted` | controller stopped: good |
| **`USB: RESULT ...`** | **the answer** |

| RESULT | Next |
|---|---|
| `rung A (u-boot order) shows a device` | solved for the firmware: A becomes the Windows profile |
| `rung B` or `C shows a device: confirm alone` | new power cycle, new yes, same command plus `--usb-rung B` or `C`. Only if it wins alone it counts |
| `rung X saw CCS but NOTHING enumerated: stopped` | port alive, data path not: read the `change` lines and the DART lines |
| `not fixed by these sequences: no CCS on ...` | not these three. With the light off or no 5 V in the `usbport.py` output: port chip (CD3217) first. With 5 V: repeater, ATC core block |
| **`NOT HALTED: POWER OFF (...)`** | **power off at once.** The firmware stays there on purpose and will not reset |
| `none worked, STOP on rung X: <reason>` | a safety rule stopped it; no retry that day |

## Stop at once
- `NOT HALTED: POWER OFF`, a frozen screen, or no `RESULT` line 3 minutes after the jump: photograph, hold the power button about 10 s.
- A layer `FATAL` or an unexplained reset: photograph, power off, no retry that day. An abort right after `RUNG B` points at the vendor registers, never touched before on this M1; C uses them too, so on another day only `--usb-rung A` can run until the firmware changes.
- **After every outcome power off fully** before anything else: the DART bypass stays set until then.
