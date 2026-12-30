<!-- SPDX-License-Identifier: MIT -->
# G1 day: read-only measurement for the internal keyboard (ADT and PMGR, `ehw4.py`)

> **Run on 2026-12-22** (`docs/sessions/2026-12-22-marco-01.md`). Kept for the record.

Status (as written before the run): **prepared 2026-12-14, never run on hardware.** Gate **G1** of `docs/design/watari-spi-kbd/` (PRD FR-1, DESIGN-IN-THE-SMALL 2.8, TASKS K-11). Writing this approves nothing: **Marco's go of the day is required.** Facts are tagged **[verified: source]** or **[hypothesis]**. Repository text is English; talk to Marco in Italian.

## What this step does and does not do
- The host Mac runs `tools/m3a/ehw4.py` over the m1n1 proxy. The target stays in m1n1: **no jump**, no firmware, no layer.
- Steps A0, A2, A3, A4, A5 use only the host's copy of the ADT. **Only A1 reads hardware**, and only 32-bit PMGR power-state words [verified: `tools/m3a/test_ehw4.py`, on a synthetic ADT].
- It never writes a register, never reads the SPI3 controller or a pin controller, and never imports `m1n1.setup` [verified: same test]. Connecting to the proxy uses m1n1's own library, as `ehw3.py` does.
- **Not done:** any PMGR write. **If a power domain is off, this procedure does not power it.** Powering SPI3 is its own gate with its own procedure and Marco's yes on the day (DESIGN-STATUS Q-4).

## Rules (safety and abort)
1. **Backup first (absolute rule, `CLAUDE.md`).** Marco confirms in chat that Time Machine finished today, before anything. Nothing here downloads or installs anything on any Mac; if the host setup (`~/WatariBoot-host`, venv, m1n1 checkout) is missing, stop.
2. The data disk "Arthur Fonzarelli" is never attached to the M1. macOS and recovery are never touched.
3. Show every command before running it. A command that is not in this file is not run.
4. **One step per power cycle:** S1, power off (hold about 10 s), boot macOS once, boot m1n1 again, then S2.
5. No edit of a script on the day. No retry of a step that ended with exit 2 or 3.
6. Never copy the serial device name or any serial number into notes, photos or the repository.

## Before the day (Marco's Mac)
```sh
source tools/env.sh
python3 -I tools/m3a/test_ehw4.py
mkdir -p "$WATARI_DATA/spikbd-g1"
cp tools/m3a/ehw2.py tools/m3a/ehw3.py tools/m3a/ehw4.py "$WATARI_DATA/spikbd-g1/"
( cd "$WATARI_DATA/spikbd-g1" && shasum -a 256 ehw2.py ehw3.py ehw4.py > SHA256SUMS && python3 -I ehw4.py --dry-run )
```
The three files must travel together: `ehw4.py` loads `ehw3.py`, which loads `ehw2.py`. The payload bundler copies `ehw4.py` since 2026-12-16 [verified: `tools/m3a/build-m1-payload.sh`, `test_monday.py`], so a keyboard bundle (`m3a-day6-keyboard.md`) carries it and the commands below also work from its folder; this standalone folder stays valid. Copy the folder to `$HOSTDIR/work/spikbd-g1` on the host. **On the day-6 plan of 2026-12-22 skip this block:** use the bundle folder `$HOSTDIR/work/day6b-spikbd-g1b` and write it wherever the commands below say `$HOSTDIR/work/spikbd-g1`.

## Checklist
| # | Item |
|---|---|
| A | Backup confirmed by Marco today; Marco's go for G1 |
| B | On the host: `shasum -a 256 -c SHA256SUMS` OK |
| C | Target booted into m1n1 proxy mode (as `m3a-day2-hardware.md` section 4), no earlier jump in this boot |
| S1 | ADT only (no hardware read) |
| S2 | PMGR power state (the only hardware read), after a power cycle |
| D | Files listed, hashed and stored |

## Host setup
**Repeat this whole block after every boot of the target into m1n1 (so before S1 and again before S2) and in every new terminal:** the device may come back under another name.
```sh
source ~/WatariBoot-host/env.sh                       # on Marco's Mac as host: source tools/env.sh and set HOSTDIR
mkdir -p "$HOSTDIR/work/photos"
cd "$HOSTDIR/work/spikbd-g1"                      # day 6 (2026-12-22): cd "$HOSTDIR/work/day6b-spikbd-g1b"
shasum -a 256 -c SHA256SUMS
python3 -I ehw4.py --dry-run                          # no device: prints the plan
export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)            # only once the target is in m1n1 proxy mode
[ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
```

## S1: the ADT (A0, A2, A3, A4, A5)
```sh
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw4.py --step A2 --step A3 --step A4 --step A5 2>&1 | tee "$HOSTDIR/work/photos/ehw4-s1-adt-$(date +%H%M%S).txt"
echo "exit=${pipestatus[1]}"                          # zsh; in bash: set -o pipefail first, then echo $?
```
`python3 -I` is **not** used for a real run: it ignores `PYTHONPATH`. A0 always runs.

Expected:
- `spi3 @0x2_3510_c000 adt=match`. The ADT showed `spi3` `reg` 0x23510c000+0x4000, one clock-gate (52), `compatible` `spi-1,spimc` [verified: `ehw2` output of 2026-11-17, `$WATARI_DATA/m3a-1117/`, not in the repo].
- `AP pin controller @0x2_3c10_0000 = ... adt=match` [hypothesis: the address is from the Linux device tree, never checked in our ADT].
- `steps not run: A1`, then `exit=0`.

## S2: power state (A0, A1), after a power cycle
First the "Host setup" block again.
```sh
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" \
  python3 ehw4.py --step A1 2>&1 | tee "$HOSTDIR/work/photos/ehw4-s2-pmgr-$(date +%H%M%S).txt"
echo "exit=${pipestatus[1]}"
```
Each read is announced on a `[read]` line **before** it is issued: after a hang the last such line is the register that was read.

Expected: `A1 PS ...` lines for `sio`, `sio_cpu`, `spi_p`, `spi3`, `gpio` and every clock-gate, all `ACTIVE`; `powered mask ... | 0xf`; `exit=0`. The five named words read ACTIVE under m1n1 on 2026-11-17 [verified: same `ehw2` output]; the state on the day is what counts.

## Exit codes
| Exit | Meaning | What to do |
|---|---|---|
| 0 | done | go on |
| 1 | no connection to the proxy | check cable and `M1N1DEVICE`; no register was read |
| 2 | refused: a block not confirmed ACTIVE, a pin controller that cannot be resolved or found, the ADT disagrees with the expected addresses (`HARD STOP`, no register read), PMGR table not trusted, a gate not derivable, or `spi3`/`ipd` missing | keep the `.txt`, **no retry, no edit**, tell Marco. A block that is off stays off: this is Q-4's gate, not this day's |
| 3 | a read faulted, or something failed after the connection (timeout, lost link, bug) | **stop the day**, power off, do not repeat; registers may have been read: see `register read last` and the last `[read]` line |

Abort also on: a hang (power off, record the last `[read]` line), an unexplained target reboot, or anything asking for a command not in this file.

## Photo lines
The `.txt` files are the primary record (a time stamp in the name, so nothing is overwritten). Photograph the host screen as a second copy:
1. S1: the `== A0` block, the `== G1 table` block (several photos if long), `done:` and `exit=`.
2. S2: all `A1 PS` lines, `powered mask`, `done:` and `exit=`.

Name `HHMMSS-spikbd-g1-<what>.jpg` in `$HOSTDIR/work/photos/`, then list and hash:
```sh
ls -l "$HOSTDIR/work/photos/"
shasum -a 256 "$HOSTDIR/work/photos/"* | tee -a "$HOSTDIR/work/photos-manifest.txt"
```
Store on Marco's Mac under `$WATARI_DATA/hw-photos/<date>-spikbd-g1/`.

## After the day (result: `re/m3a-spikbd-measurements.md`)
**Before copying anything from a `.txt` or a photo into the repository (a quote, a fixture, a whole file), read it through for identifying data** (serial numbers, MAC addresses, unique calibration or ID values, the serial device name). The tool redacts by property name only, so a value under an unexpected name can slip through. Record, each with `[HW]`, hypothesis or missing:

| Value | From | Used by |
|---|---|---|
| `spi3` `reg` (window length), `compatible`, `interrupts` | A2 | layer window table; H-9 |
| `ipd` GPIO function properties: controller, pin, tag | A3 | pin numbers and roles (H-5); if the roles are swapped, the window permissions change **before G2** |
| nub pin controller node name, address, length | A3 | layer window table (the G1b build needs it) |
| interrupt numbers, in order, and interrupt parents | A2, A3 | numbers only; the trigger is G5 / Q-12 |
| layout or country property, if any | A2 | `wel2.spi.layout` |
| `dockchannel-mtp` present or not | A4 | expected absent [hypothesis] |
| reference clock candidate | A5 | stays a **hypothesis** (the `clock id - 0x100` rule is unverified) until G1b reads the divider |
| power state of `sio`, `sio_cpu`, `spi_p`, `spi3`, pin controllers | A1 | precondition of G1b |

The decoding of `function-*` properties is a hypothesis: check it against the raw value printed in A2 before using a pin number.
