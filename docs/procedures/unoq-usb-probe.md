<!-- SPDX-License-Identifier: MIT -->
# Arduino UNO Q as an instrumented USB device (F-56)

Written 2026-12-26. **Status: plan.** The probe's tests run on a Mac against a fake sysfs tree. On 2026-12-26 its read-only mode ran on the board (stage 0 step 1). The toggle ran there too, over SSH (stage 0 steps 2 and 3). The background form (step 4) has not been run, and nothing has run on the M1. Every run on the M1 needs Marco's yes on that day.

## Purpose
F-56: G2 reaches host mode but reads `CCS=0`. A stick with a light answers one question (is there power). The board is a USB device that also keeps a timestamped log of its own side, can be reached over Wi-Fi while its only USB-C port is in the M1, and can disconnect and reconnect on command. Tool: `tools/unoq/usb_probe.py` (tests: `python3 -I tools/unoq/test_usb_probe.py`).

## Limits
- While the board is the m1n1 host (`m3a-host-unoq.md`) it cannot also be this probe: day-7 step 6c is then impossible.
- It cannot run Watari EL2: its kernel starts at EL1, with no HYP mode and no `/dev/kvm` [verified: board, boot log].
- No VBUS reading was found on the board: sysfs exposes no `/sys/class/power_supply` entry [verified: board, sysfs].
- It does not replace the stick with the light: that stick stays the control.
- **G2 never resets a port and never enumerates**, so the board is not expected to see a reset, and seeing none proves nothing. G2 makes no write to any xHCI register, so neither `USBCMD` Run/Stop nor `PORTSC` port reset is written (its one write function allows DWC3 registers only) [verified: `edk2-apple/WatariM1Pkg/Drivers/WatariDwc3HostDxe/WatariDwc3HostDxe.c:10`, `WatariDwc3HostCore.c:67-85` and `365-405`, `WatariDwc3PortWatch.h:6`]; its firmware has no XhciDxe or UsbBusDxe [verified: `edk2-apple/WatariM1Pkg/WatariM1Pkg.dsc:643-663`].
- A state shorter than the gap between two polls can be missed; the summary prints the longest gap.

## Facts
| Fact | Source |
|---|---|
| UNO Q 2 GB, Debian 13, kernel 7.2.11-arduino1+, Python 3.13.5, stdlib only, no compiler; GICv3, 4 KB pages | [verified: board, 2026-12-26] |
| One UDC, `/sys/class/udc/4e00000.usb`: `state`, `current_speed`, `maximum_speed` readable by all; `soft_connect` root only, write only | [verified: board, sysfs] |
| `soft_connect` accepts `connect` / `disconnect` | [verified: kernel UDC sysfs ABI; board, 2026-12-26] |
| Gadget `g1` (ACM + adb) is bound by the system; plugged into the Mac: `configured`, `high-speed` | [verified: board, sysfs] |
| `typec/port0`: `data_role` `host [device]`, `power_role` `[sink]`, `power_operation_mode` `default`; no `port0-partner` even while connected | [verified: board, sysfs]; [hypothesis] these values are static, so read `state` and `current_speed` |
| `usb_role/4e00000.usb-role-switch/role` = `device` | [verified: board, sysfs] |
| Wi-Fi up, sshd active; `sudo` asks for a password | [verified: board] |
| Power inputs: USB-C 5 V (requests 5 V / 3 A), 7-24 V DC, `5V_SYS` pin; USB VBUS and the 7-24 V buck output are diode-ORed onto `5V_SYS` | [verified: datasheet ABX00162-ABX00173] |
| Linux console UART (SE4) on JCTL at 1.8 V; MCU header pins 3.3 V | [verified: datasheet ABX00162-ABX00173] |

## Stage 0: rehearsal on Marco's Mac (no M1)
Board plugged into the Mac, from the repository root.

1. Read-only run through adb. **Done 2026-12-26** [verified: board]: stdin passed through; 12 s, 3285 polls, longest gap 4.2 ms, `state` `configured`, no changes. `--toggle` without root was refused with exit 2.
   ```sh
   ADB=~/Library/Arduino15/packages/arduino/tools/adb/32.0.0/adb
   "$ADB" shell python3 - --seconds 20 < tools/unoq/usb_probe.py
   ```
2. Toggle run over SSH. The user types the passwords. Stdin cannot carry both the script and the password, so copy the file first.
   ```sh
   scp tools/unoq/usb_probe.py <user>@<board>.local:
   ssh -t <user>@<board>.local 'sudo python3 usb_probe.py --seconds 40 --toggle-delay 10 --toggle 5000,5000'
   ```
3. Meanwhile, on the Mac, run a few times: `"$ADB" devices; ls /dev/cu.usbmodem*`. PASS: the board disappears and reappears in step with the `soft_connect <-` lines, and is present after the summary.
4. Rehearse the background form used on the M1 (stage 2), including the stop command and the copy of the file, and check the board is back on the Mac afterwards.

**Toggle run done 2026-12-26 on the Mac** [verified: probe log, board journal, `ioreg` polled every 0.2 s on the Mac], steps 2 and 3, with `--toggle 5000,5000`:

| Cycle | `disconnect` written | board `not attached` | Mac: absent | board attached again | Mac: present |
|---|---|---|---|---|---|
| 1 | 09:42:30.978 | 30.992 | 31.248 | 32.723 | 32.887 |
| 2 | 09:42:41.045 | 41.060 | 41.181 | 42.721 | 42.853 |
| 3 | 09:42:51.109 | 51.118 | 51.312 | 52.971 | 53.220 |

- The Mac saw every disconnect and every return; the board ended `configured`. Longest gap between two polls: 45.3 ms.
- **The board comes back by itself after 1.7 to 1.9 s, before the probe writes `connect`.** `adbd` exits when the link drops, systemd restarts it (`Restart=always`, `RestartSec=1`) and its start script activates the gadget again [verified: board journal, `adbd.service`]. So the OFF time asked for is not the real one: here the real OFF was under 2 s, not 5.
- On the M1 nothing enumerates the board, so `adbd` may not exit and OFF may last as long as asked [hypothesis]. Never assume the OFF time: take it from the probe log **and** the `adbd` journal.
- Step 4 (background form) has not been run yet.

If any of this fails, fix it before the day. A board that stays disconnected recovers with a reboot [hypothesis].

## Stage 1: day 7, read-only, in the G2 port
**After** the planned stick run of `m3a-day7.md` step 6, not instead of it. Same bundle (`day7-usbhost`), same port (controller 1), its own Marco's yes.

- The board is powered **only by the M1 port**: nothing on the DC input, on `5V_SYS` or on a second cable.
- Do not leave the board plugged into the host Mac: its serial port also appears as `/dev/cu.usbmodem*` and can be taken for m1n1.
- Use the same path as the stick where possible, and write down the cable or adapter used for each run. An A plug adapter and a C-to-C cable give a different CC/role path, so a result with one does not carry over to the other [hypothesis].
- Plug it in where the stick was, before power-on. It takes tens of seconds to boot, so wait for it before the jump.

1. Power on the M1 into m1n1. Note whether the board lights up, and when. Whether it powers up at all answers "is there 5 V", with the reservation in the table.
2. Wait for SSH (give it 3 minutes), then start the probe so that it survives a lost SSH session. Film a clock synchronised with the network next to the M1 screen; check the board's `date` against it.
   ```sh
   ssh <user>@<board>.local
   date
   nohup python3 usb_probe.py --seconds 900 --out ~/g2-stage1-$(date +%H%M%S).txt > /dev/null 2>&1 &
   ```
3. Jump to G2 and film as in step 6. Note the clock time of the jump.
4. After the hold, while the M1 is still on: stop the probe and let it write its summary, copy the file, then shut the board down.
   ```sh
   # on the board
   pkill -TERM -f '[u]sb_probe.py'; sleep 2; tail -n 4 g2-stage1-*.txt      # the summary lines must be there
   exit
   # on the host
   scp '<user>@<board>.local:g2-stage1-*.txt' .
   ssh -t <user>@<board>.local sudo poweroff
   ```
   Only then cut the M1's power.

If SSH is lost after the probe has started, it keeps running; the file written with `--out` (flushed after every line) shows after a power cycle until when it ran. If SSH never answers, the probe was never started and there is no file; only the board's boot journal may help [hypothesis: it persists across the power cycle].

## Stage 2: same, with connects on command
Only if the board was alive in stage 1, after a fresh power cycle, with its own Marco's yes. It gives G2 connect events at known times during the hold, to compare with the filmed `PORTSC` lines.

```sh
ssh -t <user>@<board>.local
sudo -b nohup python3 usb_probe.py --seconds 600 --toggle-delay 0 --toggle 5000,3000 --out ~/g2-stage2-$(date +%H%M%S).txt > /dev/null 2>&1
tail -n 3 g2-stage2-*.txt        # it must be running and writing soft_connect lines
```
[hypothesis] this form of `sudo` works on the board (rehearse it in stage 0). Asked for: connected 5 s, disconnected 3 s. If `adbd` restarts as on the Mac, the real OFF is about 1.7 s, still longer than the about 1 s between two G2 reads. Jump while the 600 s run is going.

After the hold, before cutting the M1's power:
```sh
# on the board
sudo pkill -TERM -f '[u]sb_probe.py'; sleep 2; tail -n 4 g2-stage2-*.txt    # a last `soft_connect <- connect`, then the summary
exit
# on the host
scp '<user>@<board>.local:g2-stage2-*.txt' .
ssh -t <user>@<board>.local sudo poweroff
```

Before powering the board off, save the `adbd` journal too, because a restart of `adbd` also reconnects the board: `ssh <user>@<board>.local 'journalctl -b -u adbd -o short-iso-precise --no-pager' > g2-stage2-adbd.txt`.

Photograph the `portN ...` lines and `ports read ... longest not sampled`. `ccs-seen`, `csc-seen`, `change@<ms>ms` count from host init; the board's log has wall-clock times. Match them through the filmed clock.

## Reading the result
| Board | G2 port | What it supports | What it does not |
|---|---|---|---|
| dead (never lit, no SSH) | any | compare with the stick: stick light also off: [hypothesis] no power on the port. Stick light on: [hypothesis] the port cannot feed this board | "No 5 V": the board draws more than a stick |
| alive through the hold | `CCS=0` on all ports, stage 1 | the port powered the board. If its log starts before the jump, it was up before host init, and [hypothesis] timing and power are not the cause. Causes not separated, see below | that the board presented its pull-up to the M1; which cause it is |
| alive | `CCS=0` in stage 1, `CCS=1` only after a toggle (stage 2), times matching | [hypothesis] a connect is seen only if it happens after host init | why; that a stick or hub behaves the same |
| alive | `CCS=0` in stage 2 across several toggles | [hypothesis] the host does not see connects at all in this state. Causes not separated, see below | that the toggles reached the wires: check the `soft_connect <-` lines, and that stage 0 showed them working |
| alive | `CCS=1` from the first read | the port detects this device without a toggle. [hypothesis] the earlier `CCS=0` was timing or the devices used | that transfers work |
| alive | `CCS` 1 -> 0 -> 1 in step with the log | connect detection follows the device | enumeration, speed, data |

**Causes not separated by a `CCS=0`:**
- Run/Stop = 0: that `CCS` is visible on a halted controller is only a [hypothesis] (`docs/adr/draft-usb2-phy-host-window.md`, "Context and evidence").
- `SUSPHY` or another step of the DWC3 sequence.
- CD3217 routing or port role.
- The USB2 PHY.

This does not by itself lead to D-2: the ADR puts the DWC3-only trials first (its "Recommendation").

On the board side `state` is expected to stay `not attached` [hypothesis]. A change to `default` or later means a host reset the port: record it, and do not attribute it to G2. A speed or `CCS` reading here says nothing about DMA (G3).

## Abort rules
- The stop rules of `m3a-day7.md` apply.
- Board or M1 unusually hot, or any smell: unplug the board, power off.
- The board restarts again and again: unplug it, note it ([hypothesis] not enough power), go back to the stick.
- Exit 2 from the probe: read the message; do not work around it.
- No second supply at the same time as the M1 port. Powering the board from the DC input to remove the current-draw doubt is a later option, **not verified**: it needs a look at the datasheet for back-feed into the M1 port first.
