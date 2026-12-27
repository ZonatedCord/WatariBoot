<!-- SPDX-License-Identifier: MIT -->
# M3a: an Arduino UNO Q as the m1n1 host

Status: **written 2026-12-27. Nothing has yet run from this board against m1n1.** The Linux changes of the host tools are tested on a Mac with the platform faked, not on the board. Repository text is English; **talk to Marco in Italian.** Claims are tagged **[verified: source]** or **[hypothesis]**. On the test day, the Claude session on the board reads `m3a-board-claude-brief.md` first.

The board replaces the second Mac of `m3a-host-setup.md`. It runs Debian 13 and Python 3.13 (ARM64).

## Wiring
| From | To |
|---|---|
| Charger | the adapter's USB-C input (powers the board) |
| Adapter HDMI | monitor |
| Adapter **blue USB-A** port | A-to-C **data** cable to the M1's **left port nearest the hinge** (the m1n1 cable) |
| Adapter's other USB-A port | mouse |
| M1's other port | M1 charger, or the stick in the USB steps |

- Marco plugged the A-to-C cable into the blue USB-A port and it works [verified: board, 2026-12-27].
- The left port nearest the hinge is where the m1n1 cable went on the earlier days [verified: `m3a-day2-hardware.md` section 4, `re/m3a-ehw0-measurements.md`], and the host cable was on controller 0 [verified: `docs/sessions/2026-12-22-marco-01.md`]. That this port **is** controller 0 is an inference [hypothesis].
- **Before the USB jumps (day-7 steps 4 to 6), the G1 table of step 3 must confirm that controller 1 is not the proxy port** (`m3a-day5-ciani.md` section 3: the controller that holds m1n1's live device-mode state is the proxy port). If it does not show that clearly, do not run them.
- In the USB steps the stick takes the M1's second port, so the M1 has no charger then: **charge the M1 first**.

## Facts
| Fact | Source |
|---|---|
| Through adapter and cable the board, as USB host, enumerates the M1 running macOS as `05ac:1902` at 480 Mbit/s: the cable carries data and the hub works | [verified: board, 2026-12-27] |
| No `/dev/ttyACM*` in that test: m1n1 was not running | [verified: board, 2026-12-27] |
| The `arduino` user is in the group `dialout` | [verified: board, 2026-12-27] |
| 1.7 GB of RAM, about 1 GB available; about 1.9 GB free in `/home`, 2.9 GB on `/` | [verified: board, 2026-12-27] |
| m1n1 shows two serial (ACM) ports and the proxy is the first, `-if00` | [hypothesis]: macOS uses the name ending in `1` (`m3a-day1-hardware.md` 4) |
| ModemManager, if installed, may open a new `ttyACM` port and send it modem commands. Look with `systemctl is-active ModemManager`; if it is `active`, decide with Marco before plugging in m1n1 | [hypothesis] |

Step 6c of `m3a-day7.md` (`unoq-usb-probe.md`, the board as the M1's USB device) is **impossible** while the board is the host.

## Packages on the board
| Package | State |
|---|---|
| `gcc`, `libc6-dev`, `make`, `python3-venv` | installed 2026-12-27 [verified: board]; recorded in `docs/INSTALLED.md` |
| Python `pyserial`, `construct` (and `asn1`, `enum-compat` from m1n1's `requirements.txt`) | **not installed yet** [hypothesis: check with the import line below] |
| m1n1 checkout, same pin as `m3a-host-setup.md` section 6 | **not on the board yet** [hypothesis]; copy it from the Mac |
| `dtc` | optional; without it the loader skips one extra printout |

Nothing is downloaded or installed without Marco's backup confirmation and his yes (`CLAUDE.md`).

## Folder
```sh
mkdir -p ~/WatariBoot-host/{work/photos,native}
cat > ~/WatariBoot-host/env.sh <<'ENVEOF'
# Sourced in every terminal that runs a command of this page or of the brief (bash).
export HOSTDIR="$HOME/WatariBoot-host"
export MONDAY_OUT="$HOSTDIR/work/monday-board"      # outside the bundles, so that removing a bundle keeps the logs
export WATARI_HOST_TOOLS="$HOSTDIR/native/day7"
export M1N1_DIR="$HOSTDIR/work/m1n1-main"
export PYTHONPATH="$M1N1_DIR/proxyclient"
export PYTHONUNBUFFERED=1                           # lines reach the screen and the log at once
mkdir -p "$HOSTDIR/work/photos" "$MONDAY_OUT"
if [ -f "$HOSTDIR/venv/bin/activate" ]; then . "$HOSTDIR/venv/bin/activate"; fi
logged() {   # logged <step> <command...>: output, errors and exit code, on screen and in a timestamped file
    local log="$HOSTDIR/work/photos/$(date +%Y%m%d-%H%M%S)-$1.txt"; shift
    "$@" 2>&1 | tee "$log"
    echo "exit=${PIPESTATUS[0]}" | tee -a "$log"
}
ENVEOF
python3 -m venv ~/WatariBoot-host/venv
source ~/WatariBoot-host/env.sh                     # python3 is now the venv's
```
The four Python packages go into this venv. After they and m1n1 are there:
```sh
source ~/WatariBoot-host/env.sh
python3 -c 'import serial, construct; from m1n1.proxy import UartInterface; from m1n1.proxyutils import ProxyUtils; print("proxyclient import OK")'
```
[hypothesis] m1n1's proxyclient imports on Linux without a cross compiler; this line tests it.

## Bundles: rebuild them first
**The existing `day7-*` bundles hold the old tools.** Their `gfdt_dump` and `fdt_m1_dump` are Mach-O and their `monday.py` does not know Linux.

| With an old bundle on the board | What works |
|---|---|
| `monday.py preflight` | FAILs (macOS architecture check, 2 GiB floor) |
| `monday.py rung E`, `rung W1a` | should work: they need no dump tool [hypothesis] |
| `monday.py rung D0`, `D2`, `W2` | refused after the target is prepared: the Mach-O tool cannot run |
| `watari-load.py` directly with `--fdt-dump` and `--gfdt-dump` | works with native tools [hypothesis]; old `fdt-dump-src/build.sh` takes no directory, so copy that folder out of the bundle and run it there |

So **rebuild the bundles** with `tools/m3a/build-m1-payload.sh` on Marco's Mac (new `SHA256SUMS` hashes; write them down) before using the board.

## Copy, one Windows bundle at a time
Space is short. The bundle with `winram/` (`day7-j293`) is about 750 MB; the others are about 5 MB each. Copying the Windows image to another machine needs Marco's yes (`m3a-day7.md` part A item 7).

```sh
# on Marco's Mac, after `source tools/env.sh`; check `ssh arduino@<board>.local df -h /home` first
scp -r "$WATARI_DATA/day7-j293/bundle" arduino@<board>.local:WatariBoot-host/work/day7-j293
# on the board
cd ~/WatariBoot-host/work/day7-j293 && sha256sum -c SHA256SUMS && (cd winram && sha256sum -c winram.img.sha256)
```

## Native dump tools
Built on the board from the bundle's own verified sources, **outside** the bundle:
```sh
source ~/WatariBoot-host/env.sh
cd "$HOSTDIR/work/day7-j293" && sha256sum -c SHA256SUMS && sh fdt-dump-src/build.sh "$WATARI_HOST_TOOLS"
```
The directory holds the two tools and `SOURCES.sha256`. The loader and `monday.py` refuse it if it is relative, inside the bundle, or built from other sources than the bundle's `SHA256SUMS` lists, and they write each tool's SHA-256 in the log. Bundles built from one commit have the same sources and share the directory.

**Compare with the Mac before any use.** Same input, same options, on both; the two `diff` outputs must be empty.
```sh
# on the board and on the Mac, inside the same bundle; T = "$WATARI_HOST_TOOLS" on the board, "." on the Mac
"$T"/fdt_m1_dump j293-minimal.dtb > /tmp/fdt.txt
"$T"/gfdt_dump j293-minimal.dtb --layer 0x800000000 --entry 0x840000000 --image-size 0x300000 > /tmp/gfdt.txt
# then copy the two files from the board and diff them with the Mac's
```
After the first D0 preview from the board, run both tools on the saved `prepared-fdt.dtb` on the Mac too and compare with the board's log, before any jump. That file holds the M1's serial number: never commit or paste it.

## Port
```sh
ls -l /dev/serial/by-id/ /dev/ttyACM*
export M1N1DEVICE=/dev/serial/by-id/<the name ending in -if00>
```
Nothing picks the port for you. A target running macOS shows no `ttyACM` at all.

## Memory
Run the loader, the `ehw` and `usbport` tools and `monday.py` in a **terminal of their own**, not as a child of Claude, so that Claude being killed for lack of memory does not cut a transfer [hypothesis: that is what the kernel would kill]. Close the browser. Claude reads the log file.

## Order of trust
Stop at the first failure.

1. **Tests on the board.** Copy `tools/`, `el2/`, `docs/` and `edk2-apple/` of the repository, once these changes are committed (for example `git archive <commit> tools el2 docs edk2-apple`), then:
   ```sh
   for t in tools/m3a/test_*.py; do python3 -I "$t" > /tmp/t.log 2>&1 || { echo "FAIL $t"; tail -n 5 /tmp/t.log; }; done
   ```
   (`test_fallback_guard.sh` is for the build Mac only.)
2. **Dry runs**, no device: `python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --dry-run` in the bundle, the comparison above, and `python3 monday.py preflight` (PASS; `no /dev/ttyACM*` is normal without the M1).
3. **A read-only step on the M1:** rung E (the `ehw2.py` dump). It writes nothing on the target.
4. **W1a** (writes RAM only, no jump).
5. Only then anything that jumps.

**Every run on the M1 needs Marco's yes on that day.**

## After the tests
Bundles are removed from the board only after: the logs (`$MONDAY_OUT`, `$HOSTDIR/work/photos`, `<bundle>/out`) are copied to the Mac and checked there, Marco has seen the list of what will go, and he says yes. Deletion cannot be undone.
