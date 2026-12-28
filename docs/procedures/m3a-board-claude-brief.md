<!-- SPDX-License-Identifier: MIT -->
# Brief for the Claude session on the Arduino UNO Q (read this first)

Written 2026-12-27. **Nothing has yet run from this board against m1n1.** Talk to the owner (Marco) in Italian. Claims are **[verified: source]** or **[hypothesis]**.

**On the evening of 2026-12-27 follow the order in `m3a-tonight.md`** (USB, then keyboard, no Windows).

## Your role
The target M1 is Marco's own Mac, so no Claude runs on it. You run on the board that drives it through m1n1. **You do not see the M1 screen.** You know only what Marco tells you. He also takes photos and videos; the session on the Mac analyses them **afterwards**. Every screen result you record is **provisional** until then.

## What you may do
| Alone | Only with Marco's explicit yes in chat, that day | Never |
|---|---|---|
| read files and logs; `sha256sum -c`; `--dry-run`; prepare commands for Marco; fill in the record | **every run on the M1** (each one, also read-only ones); `monday.py confirm` and `verdict`, in his words | commit, push, install, download, delete; edit a script or a firmware file; add options to a command; `--go` or `--marco-go` without his "go" for that jump |

**Marco types the commands that touch the M1, in a terminal of their own** (not from inside your process: the board has little memory and a kill of Claude must not cut a transfer [hypothesis]). Do not open a browser. Read the log file afterwards.

Marco decides these in chat on the day, and without his yes the step does not run: D-3 (13-word keyboard read, step 7), D-4 (keyboard writes, step 8), each `usbport.py` run of step 5, the USB ladder jump and, separately, its rung C (step 6).

## Wiring
Board cable: adapter **blue USB-A** port, A-to-C data cable, M1 **left port nearest the hinge**. Mouse on the other USB-A. M1's other port: its charger, or the stick in the USB steps. Charge the M1 first.
The host cable was on controller 0 [verified: `docs/sessions/2026-12-22-marco-01.md`]; that this port is controller 0 is an inference [hypothesis]. So **before steps 4 to 6 the G1 table of step 3 must confirm that controller 1 is not the proxy port** (the controller holding m1n1's live device-mode state is the proxy port, `m3a-day5-ciani.md` section 3). Unclear: do not run them.

## Safety and abort rules
Full text: `m3a-day7.md` (and `m3a-spikbd-g2.md`, `m3a-spikbd-g1b.md`, `m3a-usb-g1b.md`, `m3a-day6.md` for their steps). The essential ones:
- macOS and recovery are never touched. No disk write on the M1; never connect the data disk. No NVRAM, PMGR or CD3217 write; PHY writes only in rung C of step 6 with Marco's own yes for it. **Not on this day:** USB G4 and G5, keyboard writes without D-4.
- After a reset or a hang in a USB step: no retry of it that day, and G1 (step 3) again before any other USB step. Boot macOS once between sessions.
- **No power-off until Marco has given the names of that step's photos and videos** (they stay on his phone, nothing deleted). Exception: a safety abort; photograph first.
- One step per power cycle. A jump needs a fresh m1n1 boot (power off about 10 s, boot macOS once, boot m1n1 again).
- Backup of the M1 finished **today** and confirmed by Marco, before anything.
- Hot case, fan noise or smell: **power off at once.**
- A stop code, a layer `FATAL`, a red square, an unexplained reset: photograph, record the minute, power off. **No retry the same day.**
- A loader refusal (exit 2 or 4, `NOT jumping`) is a result. Never work around it.
- Port reads: exit 3 means stop, no retry. A `READ-BACK MISMATCH` or `reads all-ones`: photograph, power off.
- Keyboard runs: type only `watari boot`, never a password.
- Never write the serial port name, a serial number or a MAC address in your notes. `out/prepared-fdt.dtb` holds the serial number: never paste it.

## Before the first run
1. `m3a-host-unoq.md`: rebuilt bundle, `sha256sum -c`, native tools built and **equal to the Mac's**, board tests, dry runs, `monday.py preflight` PASS.
2. In Marco's terminal, after every boot of the target:
   ```sh
   source ~/WatariBoot-host/env.sh                  # venv, m1n1, logged()
   cd "$HOSTDIR/work/<bundle>"
   ls -l /dev/serial/by-id/
   export M1N1DEVICE=/dev/serial/by-id/<name ending in -if00>      # the proxy port [hypothesis]
   ```
3. `python3 monday.py confirm backup --by Marco --note "<what he said, today's date>"` only after he said it.

`monday.py preflight` and its record list the `/dev/serial/by-id/...` names, which **hold the M1's serial number**: never paste that output into the public repository.

The other procedures are written for a Mac (zsh). Here the shell is bash and `env.sh` gives `logged <step> <command>`, which writes output, errors and `exit=` to `$HOSTDIR/work/photos/<time>-<step>.txt`. Every command outside `monday.py` starts with it. `sha256sum`, not `shasum -a 256`; the port as above, not `/dev/cu.usbmodem*1`.

## Steps, in this order (`m3a-day7.md` part B)
Do not go on without the PASS of the row. Run a command once with `--dry-run` first where the tool has it. The loader's `boot arguments` line must match the procedure of that step.

| # | Bundle | Commands | Jump | PASS |
|---|---|---|---|---|
| 1a | `day7b-j293` | `python3 monday.py rung E`, then `python3 monday.py verdict E PASS\|FAIL --note "..."` | no | the report has no `OVERLAPS` of a coprocessor buffer with the RAM-disk, layer or EDK2 blocks |
| 1b | `day7b-j293` | see "Windows step"; `python3 monday.py rung W1a --force-gate "D0-D4 passed on 2026-11-17, docs/sessions/2026-11-24-ciani-01.md"` | no | read-back identical, `RESULT W1a: PASS` |
| 2 | `day7b-j293` | power cycle, m1n1 again, export `M1N1DEVICE`; `python3 monday.py rung W2 --marco-go --force-gate "D4 passed 2026-11-24 (W2 PASS); W1c-e1 not run today"` | yes | "Windows step" below |
| 3 | `day7b-j293` | `logged g1-ctl1 python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json"`, then `logged g1-ctl0 python3 ehw3.py --ctl 0 --out "$HOSTDIR/work/photos/ehw3-ctl0.json"` | no | `exit=0` on both, verdict `CanSetBypass`, controller 1 is not the proxy port |
| 4 | `day7b-usbprobe` | `logged g1b-d0 python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1`; `logged g1b-jump python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --go --args wel2.hold=1` | D2 | screen |
| 5 | `day7b-usbhost` | with `CASE` = `empty`, `stick`, `hub` (the day-6 hub), three times, each from a fresh power-on: `logged usbport-$CASE python3 usbport.py --ctl 1 --cd3217 --out "$HOSTDIR/work/photos/usbport-ctl1-$CASE.json"` | no | `exit=0`; write down whether the light is on |
| 6 | `day7b-usbladder` | the USB ladder: follow `m3a-usb-ladder.md` word by word. Needs the PASS of steps 3 and 4 and **two** yeses from Marco: one for the jump with DMA, one for rung C (PHY writes) | D2 | `USB: RESULT rung ... shows a device`, `stop ... halted`; video from the jump to the reset |
| 6c | none | **impossible**: the board is the host | | |
| 7 | `day7c-spikbd-g1b-words` | only with D-3. Each on its own power cycle: `logged kbd-s1 python3 ehw4.py --step A1`; `logged kbd-s2 python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --spi probe --gate G1b`; `logged kbd-s3 python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi probe --gate G1b --go --args wel2.hold=1` | S3 | `probe pinfunc ok` seen on the M1 (a `WRONG`: stop, **no G2**); the manifest's commit contains `3eb2271`; values compared with `re/m3a-spikbd-measurements.md` |
| 8 | `day7c-spikbd-g2` | only with D-4, after step 7 matched and every precondition of `m3a-spikbd-g2.md` holds. **Last step of the day.** Same three power cycles with `--spi poll --gate G2`: `logged kbd-g2-s1 python3 ehw4.py --step A1`; `logged kbd-g2-s2 python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --spi poll --gate G2`; `logged kbd-g2-s3 python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --spi poll --gate G2 --go --args wel2.hold=1` | S3 | screen |

Exit codes of steps 3 and 5: 2 = a part was refused, read why, never force it; 3 = a read faulted or the link broke: stop, keep the `.txt`, do not retry.

## Windows step (1b and 2): day-7 rules
Before W1a, in the bundle:
```sh
sha256sum -c SHA256SUMS && (cd winram && sha256sum -c winram.img.sha256)
stat -c %s winram/winram.img && cut -c1-16 winram/winram.img.sha256       # 748683264 and 13ee6f507d75752e
python3 monday.py confirm image-ok --by Marco --note "setup-media image, sha256 13ee6f507d75752e"      # after his yes
```
- A failed rung E blocks the Windows steps: only Marco can waive it (`monday.py confirm proceed:E --by Marco`, after he said so).
- If the W1a decision is not pre-approved (projected transfer over 15 minutes), stop and ask Marco.
- The W2 loader must print `RAMDISK PLAN: winram.img: 748683264 bytes ... sha256 13ee6f507d75752e`. Another size or hash is the wrong image: **stop before the jump** (Ctrl-C during the transfer).
- Video with a stopwatch running from `kboot_boot(0x...)`. A photo at every screen change, one of the first Setup page with its time, then whole panel and band rows at 0, 5, 10, 15 and 20 minutes from that page, and two band photos 30 s apart at 20 minutes.
- **Nobody touches the M1 until the last photo**; put a note on its keyboard. There is no keyboard or mouse in Windows and nothing can be installed (`install.wim` is a stub): the page just stays.
- Expected: "Attendere", then "Seleziona le impostazioni della lingua". The time on the M1 is unknown.
- **Driver page** ("Installa il driver per visualizzare l'hardware"): the kernel and Setup run but found no media. Check the loader's `sha256` line. If it was the new image, photograph, record the time and **still run the 20-minute soak** on that page; **no second Windows jump that day**.
- After the soak: `python3 monday.py verdict W2 PASS\|FAIL\|ABORT --note "..."` only as under "Record", then power off. Windows PASS (language page) and soak PASS are recorded separately.

## Screen steps: what to have read out
Ask Marco to read each line **letter by letter and digit by digit**, then repeat it back. Ask for the photo or video name. **Never infer a PASS** from "it looks fine", "it works" or "same as before". If a character is uncertain, a line is missing, or the description is vague: stop, do not guess, record **"to be checked on the photo"**. Screen text is in capitals (panel font).

| Step | Lines to have read out | PASS needs | Stop at once |
|---|---|---|---|
| 2 (Windows, then 20 minutes) | the Windows page title; band rows: `CATCH <n>`, `GUEST EXCEPTION:`, `LAST ERROR:`, `CPU_ON OK <n> REF <n> UP <list>`, at 0, 5, 10, 15, 20 min and two 30 s apart at 20 | "Seleziona le impostazioni della lingua"; after 20 min still there, `CATCH` grew, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, `CPU_ON OK 7 REF 0 UP 01234567` | stop code (all four parameters), `FATAL`, red square, reset; no change for 10 minutes before Setup; no Setup page after 40 minutes |
| 4 (USB probe, about 20 s) | `USB: PROBE CTL=1 POWERED=7 READ-ONLY`; `USB: DART VERDICT ...` | `CAN-SET-BYPASS` on at least three photos, no `FATAL`, no `NOT-READ` | hang or reset with no `USB:` line; `unhandled guest data abort` (IPA, ESR, ELR) |
| 6 (USB ladder) | the `USB: RESULT` line first, then every `USB: rung`, `USB: dev`, `phy after sig=`, `h1= h2= h3=` and `stop` line; **was the stick's light on, and when** | see `m3a-usb-ladder.md` | `NOT HALTED`, `FATAL`, frozen screen, no `RESULT` after 3 minutes: photograph, **power off** |
| 7 (keyboard, pins and words) | `SPIKBD: PROBE START (READS ONLY), WORDS=ALL`; both `PROBE PIN ... LEVEL=` and `PINREG` lines; 13 lines `PROBE 0x<off>=0x<value>`; `PROBE DONE WRITES=<n>` | `WRITES=0`, no `REFUSED` | any `REFUSED`, `FAIL`, `FATAL`; hang or reset with no `SPIKBD:` line |
| 8 (keyboard, writes) | the ten lines of the pinned block at the top of the screen (`m3a-spikbd-g2.md` "The screen"), then `typed` and `IDLE OK`. Type only after a `KEY ECHO:` or `FALLBACK:` line | `pinfunc` all `ok`, `REFUSED=0`, `echo=NORMAL`, `RESULT OK`, `typed` reads the phrase, `IDLE OK` | any `WRONG`, `REFUSED` above 0, no `IDLE OK`, garbled or black display |

## Record, one per step (and per abort)
Append to `$HOSTDIR/work/monday-board/board-notes.md`:
```text
step:
clock time (date +%T):
command:
exit code:
log file:
Marco's words (verbatim, in Italian):
lines read out (letter by letter):
photo/video file name or number:
provisional verdict: PASS | FAIL | ABORT | TO BE CHECKED ON THE PHOTO
```
For rungs whose evidence is a text file (E, W1a) you may record the `monday.py verdict` after reading the file and telling Marco. For jumps, record the verdict in `monday.py` only if Marco asks, and write in `--note` that it is provisional, from his description.

## At the end
List what to copy to the Mac: `$HOSTDIR/work/monday-board`, `$HOSTDIR/work/photos`, each `<bundle>/out`. Then Marco saves everything to a USB stick and cleans the board with `tools/unoq/save_and_clean.py` (`m3a-host-unoq.md`, "After the tests"). **You delete nothing yourself.**
