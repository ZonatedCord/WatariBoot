<!-- SPDX-License-Identifier: MIT -->
# M3a: the evening run (USB first, then keyboard)

> **Done on 2026-12-27** (`docs/sessions/2026-12-27-marco-01.md`). Kept for the record.

Written 2026-12-27. Marco's order for this run: **USB, then keyboard**; no Windows step, so the `day7b-j293` bundle is not needed. This page only gives the order. The rules, the lines to read out and the stops are in `m3a-board-claude-brief.md`, which wins over this page.

Board: `BOARD READY`; host tests, native tools (same output as the Mac's) and the ladder dry run passed on it on 2026-12-27.

## Before
1. Backup of the M1 finished **today**, said by Marco. M1 charged: in the USB steps the stick takes the charger's port.
2. Board: charger, monitor, keyboard. Blue USB-A to the M1's **left port nearest the hinge**, data cable. Stick with a light, nothing important on it, in the M1's other port **before power-on**.
3. Camera ready. Each numbered step below starts from a fresh power-on into m1n1; do not power off before the photos have a name.

## Order
| # | Brief step | Bundle | What | Marco's yes |
|---|---|---|---|---|
| 1 | 3 | `day7b-usbladder` (it has the same `ehw3.py`) | G1 on both controllers, read only | yes for the reads |
| 2 | 4 | `day7b-usbprobe` | G1b, read-only jump | yes for the jump |
| 3 | 5, stick case only | `day7b-usbhost` | port reads | yes for the reads |
| 4 | 6 | `day7b-usbladder` | **the USB ladder** | **two**: the jump with DMA; rung C |
| 5 | 7 | `day7c-spikbd-g1b-words` | keyboard, read only | D-3 |
| 6 | 8 | `day7c-spikbd-g2` | **the keyboard: first writes, type `watari boot`** | D-4 |

- Step 1 not clear on which controller is the proxy port: skip 2, 3 and 4. The keyboard steps do not depend on USB.
- A hang or a reset in 2, 3 or 4: no more USB today. Boot macOS once, then the keyboard steps may still run if Marco agrees.
- Step 5 shows `WRONG` on any pin function, or values that do not match: **no step 6**.
- **Between steps 5 and 6** the M1 boots macOS anyway: Marco opens the session on the Mac and sends it the photos of step 5. It compares the 13 words with our register table (`m3a-spikbd-g2.md`, precondition 4). Step 6 only after its written OK, then Marco's D-4.
- Late or tired: stop after any step. Each result stands alone.

## Not tonight
Windows, USB writes, installing anything, a second try of a failed jump.
