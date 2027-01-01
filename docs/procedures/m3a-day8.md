<!-- SPDX-License-Identifier: MIT -->
# M3a day 8: Windows Setup from the USB stick, with the internal keyboard

Status: **first try 2026-12-29: section 1 PASS, section 2 stopped by our own disk guard before Windows (F-59, fixed). Second try 2026-12-29: Windows Setup starts, the stick is not seen (F-60, fixed). Third try 2026-12-30: Windows reads the stick, the keyboard does not type (F-61). Fourth try 2027-01-01: PASS, keyboard and trackpad work in Windows Setup (`docs/sessions/2027-01-01-marco-01.md`).** The soak is still open. Claims are tagged **[verified: source]** or **[hypothesis]**. Talk to the owner in Italian. Host: the Arduino UNO Q (`m3a-host-unoq.md`); for this day follow this page, not the day-7 table of `m3a-board-claude-brief.md`. The brief's role and consent rules still apply.

**Goal:** (a) Windows Setup starts from the USB stick on the real M1, (b) Windows sees the stick, (c) the internal keyboard types.

**What was new in the fourth try:** the keyboard driver with the fixes F-61 to F-63, and the trackpad as a mouse [verified: `docs/sessions/2026-12-30-marco-01.md`].

**This run skips the earlier gate order.** `m3a-usb-g5.md` wants G4 and the G5a write proof before Windows uses a USB disk. Neither has run. Windows may write to the stick, over DMA that was never tested for writes. Treat the whole stick as disposable. The owner's yes of the day must say that they accept this.

## Rules
- One jump per power cycle. Power cycle: hold the power button until off (about 10 s), boot macOS once **with the stick unplugged**, shut down, plug the stick in, start m1n1.
- After any hang, reset, `FATAL`, red square or stop code: photograph, record the minute, power off. **No retry the same day.**
- Hot case, fan noise or smell: power off at once.
- A loader refusal (`NOT jumping`, exit 2 or 4) is a result. Never work around it, never type a `wel2.` token by hand beyond the commands below.
- Never type a password on the M1.
- **Film only the M1.** Keep the board's monitor out of every photo and video: serial port names hold the M1's serial number.

## 0. Before

| # | Do | OK when | Stop if |
|---|---|---|---|
| 0.1 | Owner's **yes of today**, in chat: the jump (section 2), DMA by DART bypass (the controller reaches all RAM until power-off), and the skipped gate order above | written yes | no yes |
| 0.2 | **Time Machine backup of the M1, finished today**, confirmed by the owner. Nothing is downloaded or installed today without it | confirmed | not confirmed |
| 0.3 | **Charge the M1.** The board gives it only 3 W and the stick takes the charger's port [verified: `docs/sessions/2026-12-27-marco-01.md`] | well charged | low battery |
| 0.4 | Copy the new bundle to the board and check it (below) | hash equal | any mismatch |
| 0.4b | On the Mac, before copying: bench cases `g5-hub-bill` and `g5-hub-bill-second` with `FD=` the bundle's own firmware | both PASS (done 2026-12-29 for `m3a-g5k-1229b`) | anything else |
| 0.5 | The stick is written and checked (below) | `done: written, read back, hashes equal, target classifies as DiskApproved` | anything else |
| 0.6 | Wiring and G1 (below) | controller 1 is free of the proxy | not clear |

### 0.4 Bundles
| Folder in `$WATARI_DATA` | SHA-256 of `SHA256SUMS` |
|---|---|
| `m3a-usbladder-final-1228/bundle` | `d421b66a4f6e19c595ea3d8627d683193b60ec235db04d8e33a2463723af26cc` |
| **`m3a-g5k-1229b/bundle`** (use this one) | `502597a49cc38525f357ce3c959f1503b631ba9b1204aaefa4bc35f31f84fae9` |
| `m3a-g5k-1229/bundle` (**do not use**: Windows binds no USB driver, F-60) | `2ccf9ebd5f48f861dd3f9fbe96301199550a8830bc761a3f3da7eae70ad874b2` |
| `m3a-g5k-final-1228/bundle` (**do not use**: it refuses the owner's adapter, F-59) | `42460cfd9e4205027d937ef4c529c80cdf72db51ec86fffa52a66a91e1e6f4fe` |

On the Mac, in the repository, with the data disk plugged in. The script copies the repository and the bundle, never overwrites a bundle and checks every hash:
```sh
source tools/env.sh
tools/unoq/copy-to-board.sh <user>@<board> m3a-g5k-1229b
```
On the board (`~/WatariBoot-host/env.sh` must exist; if not, `m3a-host-unoq.md` "Folder, m1n1 and Python packages" comes first):
```sh
source ~/WatariBoot-host/env.sh
for n in m3a-usbladder-final-1228 m3a-g5k-1229b; do
  ( cd "$HOSTDIR/work/$n" && sha256sum --quiet -c SHA256SUMS && sha256sum SHA256SUMS )
done
```
The two printed hashes must equal the table. The ladder bundle is already on the board and serves G1 only. **Rebuild the dump tools** after copying this bundle: `wel2_diag.h` changed (`DV=`), so the loader refuses the tools built on 2026-12-29 [verified: dry run on the board, 2026-12-30]. On the board:
```sh
cd "$HOSTDIR/work/m3a-g5k-1229b" && sh fdt-dump-src/build.sh "$WATARI_HOST_TOOLS"
```
Then run the `--dry-run` line of section 2: it must end without `ERROR`.

### 0.5 The stick (the owner only, at their own keyboard)
The image is `$WATARI_DATA/usb-stick-final-1230d` (1 GiB), SHA-256 `60751372bb6fa6bb8a0fddbe9b1bc2ba4a94851cfc7e7d8445d021d9e09b64c4` [verified: file and bench runs `run-8e`, `run-8f`, 2026-12-30]. It erases nothing by being on disk; writing it **destroys what is on the stick**.

No write command is given here, on purpose. In words: the owner copies the image to the writing Mac's internal storage and checks its SHA-256, ejects the data disk, leaves the target stick as the only external disk, unmounts its volumes by hand, and writes it with `tools/usb-install/write-image.py`: **first without the write flag** (dry run), then, only if the dry run accepts the target and it is the right disk by size and model, with it. The tool asks to type the size and model back. It accepts only a blank stick or one with our tag; a refusal is final. Details and checks: `m3a-usb-g5.md` section 5.

The stick of 2026-12-28 held the old keyboard driver (F-61): it **was written again** with this image on 2026-12-30 [verified: tool output, files compared]; do not rewrite it. It serves both runs: it holds the 0x55 block the ladder reads at LBA 2048 [verified: `make-setup-stick.py`].

### 0.6 Wiring and G1
- Board's **blue USB-A** port, A-to-C data cable, M1 **left port nearest the hinge**. The stick goes in the **other left port, farther from the hinge** [verified: `iodev_whoami` = controller 0 with this wiring, M1, 2026-12-29].
- **ONLY the stick on the adapter.** A card reader, keyboard, network or HID function in the adapter makes the firmware refuse the disk [verified: `tools/usb-install/README.md`]. Hubs and the USB-C billboard inside the adapter are passed over by the G5K firmware only (F-59). No mouse receiver, no charger, no HDMI.
- Plug the stick in **before** powering on, and do not touch it until power-off.

With the M1 in m1n1, in a terminal of its own on the board (repeat these lines after every power cycle):
```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/work/m3a-usbladder-final-1228"
ls -l /dev/serial/by-id/
export M1N1DEVICE=/dev/serial/by-id/<name ending in -if00>
logged g1-ctl1 python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json"
python3 "$HOSTDIR/repo/tools/m3a/which_usb_ctl.py"
```
**OK:** `exit=0` and verdict `CanSetBypass` from the first, `USB controller 0` from the second. The port nearest the hinge always carries the board's cable, so nothing is looked for there. The registers alone do not tell the two ports apart [verified: M1, 2026-12-29]. **Stop** if the proxy is on controller 1 (move the cable, not the number, then G1 again) or if it is not clear.

## 1. Ladder firmware: does the stick read correctly?
**Done: PASS on 2026-12-29** with this stick, this adapter and this port (rung A, `coherency ... PASS`, three equal hashes, halted) [verified: photos]. **Skip it** and go to section 2, unless the stick or the adapter changed.

Preview, then jump. The first line sends nothing to the M1.
```sh
L="--rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1"
python3 watari-load.py $L --dry-run --args wel2.hold=1
logged day8-ladder python3 watari-load.py $L --go --args wel2.hold=1
```
The `boot arguments:` line must hold `wel2.usb=dma wel2.usb.gate=G3 wel2.usb.ctl=1`. No `wel2.usb.phy=host`: rung C is not allowed today. Rung B runs only if A sees nothing.

Start the camera before the jump. Film until the end of the hold.

| Expected line (M1 screen) | Meaning |
|---|---|
| `USB: rung A (u-boot) CCS=yes at <n> ms` | the port sees the stick |
| `USB: stick <vid:pid> ...` | it was enumerated |
| `USB: coherency coherent cached 55=512 aa=0 inval 55=512 aa=0 PASS` | **the line that matters** (512 = block size [hypothesis for this stick]) |
| `USB: h1=`, `h2=`, `h3=` | three reads, equal |
| `USB: stop ... halted` | controller stopped |
| `USB: RESULT rung A (u-boot order) shows a device` | rung A worked |
| `USB: G3 DONE, HOLDING <n> S` | 60 s hold: take the photos now |

**Photograph:** the whole block, at least four sharp photos.

**Go on only if** `RESULT rung A`, `coherency coherent ... PASS`, three equal hashes and `halted` are all there.
**Anything else: stop. Do not start Windows from the stick today.** `NO-PATTERN` = wrong stick or image; `FAIL` = the data does not match; `SKIPPED` = not proven. `NOT HALTED: POWER OFF`: power off at once.

A PASS shows one block read correctly. It does not prove coherent DMA in general [hypothesis: see `docs/adr/draft-usb-boot-init-order.md`].

## 2. The combined firmware
In the same m1n1 session as G1 (after any power cycle, repeat the lines of 0.6 first):
```sh
cd "$HOSTDIR/work/m3a-g5k-1229b"
K="--rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G5K --spi poll --usb-ctl 1 --cpuif trap-notc --smp"
python3 watari-load.py $K --dry-run --args wel2.hold=1
logged day8-g5k python3 watari-load.py $K --go --args wel2.hold=1
```
**Before the jump the loader prints** [verified: `watari-load.py`]:
- `USB init order: u-boot (core and PHY soft reset as U-Boot does)`
- `USB hubs: ALLOWED by this test firmware (...)`
- `gate G5K: the layer is given wel2.usb.gate=G5 and wel2.spi.gate=G2`
- `boot arguments: "..."` with `wel2.usb=dma`, `wel2.usb.ctl=1`, `wel2.spi=poll`

**Camera: film the M1 without cuts from before the jump to the end.** Start a stopwatch in the picture. If it works, the video will be used in public.

### Stages on the M1 screen
| # | Stage | Expected | Photograph |
|---|---|---|---|
| a | firmware USB | `USB: g5 init order=u-boot`, `USB: g5 ctl=1 dwc3=502280000 dma-type=coherent`, `USB: dart verdict=can-set-bypass` (or `already-bypass`), `USB: bypass set, xhci registered Success` | yes |
| b | disk approved | `USB: hubs allowed by this TEST build (...)`, about 8 s of silence, `USB: disk approved`, then `BOOT: no RAM disk, source approved USB disk` | **yes** |
| c | ACPI tables | `USB: ssdt installed for Windows (ctl 1, PNP0D10)` (on the screen since 2026-12-29); `USB: ssdt installed (... ctl 1, ...)`, `SPIKBD: ssdt installed (..., mode poll, ...)` **[hypothesis: debug lines, they may not show; not a PASS condition]**. A line with `ssdt skipped` or `FAIL` is a finding | if seen |
| d | Windows boot | Windows logo; band rows `CATCH <n>` growing, `GUEST EXCEPTION: NONE`, `LAST ERROR: NONE`, `CPU_ON OK 7 REF 0 UP 01234567`, row `IRQ DV=<n>`: AIC device interrupts, **must grow once Windows uses the stick** | each change |
| e | script | `WATARI: loading WatariSpiHid`, `WATARI: drvload exit 0`, `WATARI: virtual keyboard driver exit 0` | yes |
| f | check window | title "Watari: checks, then type here": `==== WATARI USB CHECK (read only) ====`, disk and volume list, `expected <hex>`, `read     <hex>`, then `==== WATARI KEYBOARD DEVICE ====`, the `drvload exit` line again, the device report. It stays about 10 s, then the page is emptied | **the whole window, at once** |
| g | result | a keyboard of class `Keyboard`, started; `WATARI USB READ: PASS (check.bin on <letter>: against its SHA-256)`; the box `SCRIVI QUI` | **yes** |
| h | keyboard | type `watari boot`, then Enter; the letters appear once each, no key stays stuck, and the window shows the text back | video |
| i | trackpad | move a finger: does the arrow move? Then press the trackpad. **[hypothesis]** that it moves at all: the real report format is unmeasured. A trackpad that does nothing is a finding, not a FAIL of the day | video |
| j | Setup | type `setup`, Enter: only now does Windows Setup open its window. If the keyboard is dead Setup does not open: photograph and power off | yes |

The expected hash begins `87b4815e` [verified: stick manifest].

**Waiting.** All times on the M1 are **unknown**. Wait generously: give up only after **15 minutes with no change at all** (spinner, ticker, squares), or **40 minutes after the jump without the window**. Then photograph and power off.

**After success:** keep filming, type a little more, photograph the band, then power off. Windows PE runs from RAM: there is nothing to shut down, and nothing to install today. **Do not go through Setup.**

## 3. What a failure means

| You see | Likely meaning | Next step (not the same day) |
|---|---|---|
| `USB: g5 FAIL ...` or `USB: g5 STOP ...`, no `xhci registered` | the controller bring-up refused | photo of the line; compare with stage 1's run |
| `USB: disk REFUSED (no USB disk)` or `(not settled)`, then `BOOT: no RAM disk and no approved USB disk ... halting` | the stick was not seen in time | check the lamp, the adapter, the port; `m3a-usb-ladder.md` |
| `USB: disk REFUSED (hub)`, `(more than one USB device)`, `(not a single mass-storage interface)`, `(more than one unit)`, `(device appeared after the decision)` | something besides the stick, the hubs and the billboard. The line stays for **15 s** and counts what was seen: `hub=2 bill=1 disk=1 other=0` is this adapter | film or photograph the counts: they say what to fix; `(hub)` also means the wrong firmware |
| `USB: disk REFUSED (disk refused by the classifier)` | wrong or badly written stick | write it again (owner) |
| `BOOT: the approved USB disk failed to boot; no fallback to the RAM disk: halting` | the firmware could not start the boot file | check the stick on the Mac, off the M1 |
| `Booting ...` and then nothing, `CATCH` not growing | Windows boot manager stopped. Seen on the M1-like bench after its first PMCCNTR_EL0 read [verified: ADR combined run]; on the M1 the layer should route that access (F-43) **[hypothesis for USB boot]** | photograph the band, especially `CATCH` and `LAST` |
| Stop code | Windows bugcheck | **all four parameters**; `0x7B`: boot device lost after the handover |
| Language page or "Installa il driver..." page, **no Watari window** | the answer file or script was not found: Windows probably **does not see the stick** [hypothesis] (or the stick has a letter past H:) | **photo of the `IRQ DV=` row**: 0 = Windows' driver did not start or the interrupt does not arrive; growing = the interrupt works, look at the ports, hubs or `_CCA` |
| Window, but the stick is missing from the disk or volume list | the stick dropped after the script started | photo of the list |
| `WATARI USB READ: FAIL` with a `read` hash | **wrong data read over DMA** | power off; do not use the stick from Windows again until understood (`_CCA`, Q-4) |
| `sha256chk: cannot read the file`, then `FAIL` | the file could not be read | same caution as above |
| `drvload exit` not 0 | the driver was not loaded (signature or package) | photo of the number; check the image's testsigning BCD |
| Report shows a problem, **Code 10** | the driver refused to start. `0xC0000182` = configuration: `_DSD`, pins or register map [verified: `tools/spi-kbd/README.md` for the code] | photograph the status number |
| Device report fine, no letters | F-61, or no reports from the keyboard | photo of the page with the `Keyboard` class list: an empty list means the virtual device has no driver; then G4 |
| Letters repeat or stick | a lost release | video; power off |

**Splitting a failure.** The plan of the ADR is to repeat with one feature at a time. **Fallback for the keyboard: gate G4**, Windows from a RAM disk with `--spi poll --gate G4` and no USB. **Its bundle is not built**, there is no step list for it, and it does not run today. The single-USB G5 bundle for this commit is not built either.

## 4. End
1. Power off fully (the DART bypass stays set until then).
2. Boot macOS once with the stick unplugged.
3. Copy `$HOSTDIR/work/photos` and each `<bundle>/out` to the Mac. `out/prepared-fdt.dtb` holds the serial number: never commit or paste it.
4. Record photos and video names, the minute of each stage, PASS or FAIL for (a), (b), (c) separately. Screen results told by voice are provisional until the photos are read.
5. Diary, `docs/STATUS.md`, failures, token counter; branch and PR.
