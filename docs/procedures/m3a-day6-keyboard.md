<!-- SPDX-License-Identifier: MIT -->
# Day 6, keyboard blocks: how the internal-keyboard steps fit into `m3a-day6.md` (task N-9)

> **Run on 2026-12-22** (`docs/sessions/2026-12-22-marco-01.md`). Kept for the record.

Status (as written before the run): **prepared 2026-12-16, bundles rebuilt 2026-12-21, NEVER RUN ON HARDWARE, nothing in it is approved.** This file is an addendum to `m3a-day6.md`; where they differ for a USB step, `m3a-day6.md` wins, and for a keyboard step the keyboard procedures win (`m3a-spikbd-g1-readonly.md`, `m3a-spikbd-g1b.md`, `m3a-spikbd-g2.md`). **Marco decides on the day whether any keyboard block is added.** Keyboard **G2 and G3 are NOT part of this day**: they need Marco's separate scope decision (`m3a-spikbd-g2.md`). Facts are tagged **[verified: source]** or **[hypothesis]**. Talk to Marco in Italian. Time estimates are **[hypothesis]**: they are not measured.

## What the keyboard adds, and what it does not
| Block | What it does | Jump? | Writes to the Mac? | Own procedure |
|---|---|---|---|---|
| **K-G1** | reads the host's ADT copy (A0, A2..A5) and then 32-bit PMGR power words (A1, the only hardware read) with `ehw4.py` | no | no | `m3a-spikbd-g1-readonly.md` |
| **K-G1b first run** | `--spi probe --gate G1b`: reads the **pin levels only** (two pins) from the read-only windows | yes | **no** (the guard counts attempts; none expected) | `m3a-spikbd-g1b.md` |
| K-G1b later run (13 words) | the same with the 13-word whitelist compiled in | yes | no | `m3a-spikbd-g1b.md`; **not on this day by default**: only after Marco has seen the first run and says yes |
| **K-G2 / K-G3** | enable-pin reset, SPI3 writes, discovery, key echo | yes | **yes** | **not on this day**; `m3a-spikbd-g2.md` |

Hard rules of `m3a-day6.md` apply unchanged: backup confirmed today, the data disk never attached, nothing downloaded or installed, one change per power cycle, photos listed on the host before any power off, no retry after a hang or an unexplained reset.

## Where the blocks sit in the day
Order of `m3a-day6.md` (its numbering): 0 (backup, go, bundles, preflight, rung E), **1 soak**, **2 USB G1 again** (no jump), **3 USB G1b**, **4 USB G2**, 6 collect.

1. **K-G1 right after step 2** (both are read-only, no jump). Step 2 ends with a power cycle; K-G1 is then two more power cycles: S1 (the ADT) and S2 (PMGR). The order of the whole day is the table at the top of `m3a-day6.md`. About **35 min** for both with the power cycle in between **[hypothesis]**. Run it from the `day6b-spikbd-g1b` bundle folder: the bundle carries `ehw4.py`, `ehw3.py` and `ehw2.py` together, covered by its `SHA256SUMS` [verified: `build-m1-payload.sh`]; the commands of the G1 procedure are the same with `cd "$HOSTDIR/work/day6b-spikbd-g1b"`. A hard stop of K-G1 (exit 2 or 3) does not stop the USB steps; **it stops every later keyboard block of the day**.
2. **Then the USB jumps, steps 3 and 4, unchanged.**
3. **K-G1b first run last, after step 4**, only if **all** of the following are true: K-G1 exit 0 with the A0 trust guard passed and `powered mask ... | 0xf`; Marco has read the K-G1 table (spi3 address and `reg`, the pin controller addresses, the pin numbers and roles; the nub address 0x23d1f0000 against the ADT, the enable pin 195 and the ready pin 13) and **confirms them in chat**; the USB steps ended without an unexplained reset; it is not late, and the camera, the phone and Marco's attention are still good. Otherwise **K-G1b moves to another day**. It is three power cycles in the procedure: S1 power state again (about 15 min), S2 preview (about 15 min), S3 the jump (about 25 min with photos) **[hypothesis]**: about **1 h 15** in all.
4. **Step 6 (collect)** of `m3a-day6.md` gains the keyboard files: the `.txt` of every ehw4 run, the photos with `spikbd` in the name, and the loader outputs.

Time budget on top of `m3a-day6.md`'s own: K-G1 about 35 min, K-G1b first run about 1 h 15 **[hypothesis]**. If the day runs past what Marco and the operator can do with full attention, **the keyboard blocks are the first to be dropped**.

## Rules specific to the keyboard blocks
1. **One step per power cycle** (S1, S2, S3 each on a fresh m1n1 boot after power off and one macOS boot). K-G1b S3 is a jump: it needs its own "go" in chat, like steps 1, 3 and 4.
2. **K-G1b first run = pins only.** The firmware of the first run is the one **without** `--spikbd-words` (manifest `spikbd_words=0`), unless K-G1 confirmed a register offset (then Marco decides the list in chat and the diary names it before the jump). The 13-word firmware stays in its own bundle and is **not** carried to the host in the same copy as the first-run bundle by default (it is on the data disk; copying it is Marco's yes).
3. **Never mix bundles.** The three keyboard bundles are separate folders; the G2 bundle is built and hashed but **stays on Marco's data disk**: it is not copied to the host unless Marco has taken the G2 scope decision (`m3a-spikbd-g2.md`).
4. **No edit of a command**, no hand-written `wel2.spi*` token, no bench override. A loader exit 2 before anything is sent is a result, not an error to work around.
5. After any hang, layer halt or unexplained reset on a keyboard step: stop all keyboard blocks, and repeat K-G1's S2 power read only on a later day.
6. The G2 USB firmware (`day6b-usbhost-p1b`) and every keyboard firmware are different bundles: never use a keyboard bundle for a USB step or the other way round.

## The photos
Name `HHMMSS-<step>-<what>.jpg` in `$HOSTDIR/work/photos/` with `<step>` = `spikbd-g1` or `spikbd-g1b` (the existing rule of `m3a-day6.md` section 0b: list and hash before any power off, nothing stays on the phone only). The G1b display lines to read are in `m3a-spikbd-g1b.md` ("Expected and abort").

## Bundles (built on Marco's Mac on 2026-12-21; nothing is built or downloaded on the day)
All three are **untagged** builds of a **clean tree** (manifest `dirty=0`, no `build_tag`, `commit=fe5b58ab`), bundled on purpose with `WATARI_M1_SPIKBD_OK=1` (and `WATARI_M1_SPIKBD_G2_OK=1` for G2). Inside each bundle the firmware is `WATARI_M1_EFI.fd`. The `-n4`, `-n4m`, `-n5f`, `-n5g` tagged files in `build-m1/` are earlier **tagged** builds: not for the Mac.

| Folder (`$WATARI_DATA/.../bundle`) | Manifest | Firmware SHA-256 | `SHA256SUMS` SHA-256 (65 files) | Goes to the host |
|---|---|---|---|---|
| `day6b-spikbd-g1b` | `spikbd=1 spikbd_words=0` | `56ee4266fa80cd65ca8055da6b885c214db3f7e7c523f786f01cd0c46db2db3f` | `46341eda99232e96d7f44c82608e09a9cd1e56ddebdd963d482b3eb9cc063d31` | yes, if Marco adds a keyboard block |
| `day6b-spikbd-g1b-words` | `spikbd=1 spikbd_words=1` | `dfd270b1c1fb4fdd341ccf73ae3222cc6494300d271a7e32d9980f25140cdb7e` | `86c226e5a907634e3b27821e05c58a7b9fdcf064c0521bca5020c29508fec6c4` | only on Marco's yes |
| `day6b-spikbd-g2` | `spikbd_g2=1`, `spikbd_refclk_hz=120000000`, `spikbd_bus_hz=8000000` (both **[hypothesis]**) | `fe79b8ec348bc160e8215d3768639927b44c3ef03ae8ab0816d4ca52209fdaaf` | `8e9a39a02c28b3204a6c9efeae56471024f15192d8cc93d3d7602d3db7b578de` | **no** |

Each bundle also holds the loader, `monday.py`, `ehw2.py`, `ehw3.py`, **`ehw4.py`**, `usb_power.py`, `spi_power.py` and the layer with `spi_windows` [verified: bundle listing]. The three differ from each other and from the other `day6b-*` bundles only in the firmware and its manifest [verified: `diff` of the `SHA256SUMS`, 2026-12-21]. Checked on Marco's Mac: sums OK, both dump tools universal, preflight fails only on `HOSTDIR: not set`, loader dry run of the gate exits 0 [verified 2026-12-21]. A keyboard bundle also gets the preflight line `keyboard test bundle files` [verified: `monday.py`, `test_monday.py`].

On the host each `bundle/` folder is copied to a folder named like its source (`$HOSTDIR/work/day6b-spikbd-g1b`). Per bundle: `shasum -a 256 -c SHA256SUMS`, then `python3 monday.py preflight` as in `m3a-day6.md` section 0.5.

## Open questions for Marco
1. Does the day get any keyboard block at all, and is it K-G1 only?
2. Is `~/WatariBoot-host` set up on the Intel MacBook Air (`m3a-day6.md` section 0.4)?
3. K-G2/K-G3 and the 13-word run: separate decisions, not asked on this day.
