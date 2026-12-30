<!-- SPDX-License-Identifier: MIT -->
# M3a: set up a new Intel Mac as the m1n1 host (`~/WatariBoot-host`)

Status: **written 2026-12-21, never run.** Target of this text: a borrowed Intel MacBook Air (its owner is "the owner" below), macOS version and model **unknown**, assumed never used as a host. Use it the evening before `m3a-day6.md`. Repository text is English; **talk to Marco in Italian.** Claims are tagged **[verified: source]**, **[hypothesis]** or **[check]**.

To use an Arduino UNO Q (Linux) as the host instead, see `m3a-host-unoq.md`.

The host needs **no repository checkout, no Homebrew, no Command Line Tools, no compiler and no external disk "Arthur Fonzarelli"**. Do **not** source the repository's `tools/env.sh` on it: that file is for Marco's Mac (it needs the data disk and `brew`) [verified: `tools/env.sh`].

## Summary

**Download on the host: about 25 MB** (about 2.5 MB if a usable Python is already there). Disk use after setup, with the bundles: about 1 GB [hypothesis]; keep at least 10 GB free for the day.

| # | What | Source | Size | When |
|---|---|---|---|---|
| D1 | CPython 3.12.16, standalone, x86_64 (only if step 3 finds no usable Python) | github.com/astral-sh/python-build-standalone, release 20261215 | 22.4 MB [verified: GitHub API] | step 5 |
| D2 | m1n1 source archive, commit `f41fa7b` | github.com/AsahiLinux/m1n1 | about 2 MB [check]; 5.5 MB unpacked [verified: GitHub API tree] | step 6 |
| D3 | 4 Python packages: `asn1` 3.3.0, `construct` 2.10.70, `enum-compat` 0.0.3, `pyserial` 3.5 | pypi.org (through `pip`) | about 0.2 MB [verified: PyPI, wheel sizes] | step 7 |

The bundles (about 0.7 GB) are copied from Marco's Mac and are not a download.

**Consents, all asked once before starting:**
1. The owner: use of the Mac, a Time Machine backup of it, one folder `~/WatariBoot-host`, the downloads D1-D3, `xattr` on two files if needed (step 8), and removal at the end.
2. Marco: the backup of **that** Mac is finished (absolute rule of `CLAUDE.md`), then "yes" to D1-D3. Without both, nothing is downloaded.

**Order for the evening:** 1 look → 2 backup (start it first, it can take hours) → 3 decide Python → 4 folder → 5-7 downloads → 8 bundles → 9 checks.

## 1. Look at the Mac (read-only, with the owner's OK)

Open Terminal and run these. None of them installs anything or opens an installer. Run the first line alone, so that zsh accepts the `#` comments.

```sh
setopt interactivecomments 2>/dev/null
uname -m                      # must print x86_64 (Intel); arm64 means this is not the expected Mac
sw_vers -productVersion       # macOS version; 10.13 or newer is needed
sysctl -n hw.model            # model identifier, e.g. MacBookAir8,1
df -h /System/Volumes/Data 2>/dev/null || df -h /    # free space
xcode-select -p; echo "exit=$?"                      # exit 0: Command Line Tools (or Xcode) present
ls -l /Library/Developer/CommandLineTools/usr/bin/python3 /usr/local/bin/python3 2>/dev/null
ls /Library/Frameworks/Python.framework/Versions 2>/dev/null
ls -ld ~/WatariBoot-host 2>/dev/null                 # expected: nothing
echo "$0"                                            # -zsh or -bash
```

Do **not** run `/usr/bin/python3` or `git`: without the Command Line Tools they are stubs that open the installer [verified: `m3a-day1-hardware.md` 2.2]. If `$0` is `-bash`, run `zsh` first: the day procedures use zsh (`${pipestatus[1]}`) [verified: `m3a-day6.md`].

Minimum macOS 10.13: the x86_64 slices of `gfdt_dump` and `fdt_m1_dump` in the `day6b-*` bundles [verified: `otool -l`, 2026-12-21]; `monday.py preflight` checks it again.

**Model, ports and cable.** Intel MacBook Air 2018-2020 (`MacBookAir8,x`, `9,1`) has USB-C ports only, so a **USB-C to USB-C data cable**. Older ones (`MacBookAir7,x` and before) have USB-A ports, so a **USB-A to USB-C data cable** [hypothesis for the port layout; verified: Asahi tethered-boot page, C-to-A works with the A end on the host, quoted in `m3a-day1-hardware.md` 1.2]. A USB stick may then need an adapter. Bring the charger.

**DFU safety net (tell Marco now).** Apple asks for **macOS 14 or newer** on a Mac that revives an Apple silicon Mac [verified: https://support.apple.com/108900]. The newest macOS for the 2017 and older MacBook Air is Monterey (12) or earlier, for 2018/2019 it is Sonoma (14), for 2020 Sequoia (15) [verified: https://support.apple.com/102869]. The revive host also needs an internet connection, at least 60 GB free and a USB-C data cable that is **not** Thunderbolt 3 [verified: https://support.apple.com/108900]. **If this Mac runs a macOS older than 14, do not count on it to revive the M1.** Marco then decides whether to run the day without a revive host or to have another one reachable. Do not update the owner's macOS for this.

**The two cases.** (a) Air from 2018 or later on macOS 14 or newer: it can also revive the M1 by DFU. (b) Older Air or older macOS: the day's steps themselves are the same (they run from memory over USB and write nothing to the M1's disk or NVRAM, so a power cycle is the normal way back), but if the M1 ever failed to start there would be no revive host at hand; recovery would wait for another Mac with macOS 14 or newer [hypothesis: no such failure has been seen in our hardware days].

## 2. Time Machine backup of this Mac

1. The owner connects their own backup drive (never "Arthur Fonzarelli", which holds project data) and runs Time Machine: System Settings (or System Preferences) → Time Machine → Back Up Now.
2. It is finished when the Time Machine panel shows today's date and time as the latest backup.
3. Marco confirms in chat. No download before this.

This backup is about the host. The `monday.py confirm backup` of day 6 is a different one (Marco's M1): do not record this one there.

## 3. Decide the Python

`monday.py`, the loader and the tools use the standard library; the venv adds the four packages of D3 [verified: imports in `tools/m3a/*.py`].

| What step 1 found | Use as `PY` in step 5 | Download |
|---|---|---|
| python.org Python 3.9 or newer in `/Library/Frameworks` | `/Library/Frameworks/Python.framework/Versions/<v>/bin/python3` | none; 3.12 is the version used on the earlier hardware days [verified: `2026-11-10-ciani-01.md`] |
| Command Line Tools present | `/Library/Developer/CommandLineTools/usr/bin/python3` (3.9 on current tools) | none. The bundle scripts, preflight and a loader dry run work with 3.9.6 [verified on Marco's Mac, 2026-12-21]; the m1n1 proxyclient with 3.9 is [hypothesis], step 9 tests it |
| Neither | D1, standalone Python in the folder | 22.4 MB |

If the step 9 import check fails with a 3.9 or other old Python, take D1. Do **not** install the Command Line Tools or Homebrew for this. The python.org installer (`python-3.12.10-macos11.pkg`, 43.6 MB, macOS 10.13 or later [verified: https://www.python.org/downloads/release/python-31210/]) is the last resort: it writes outside the folder and needs an administrator password.

## 4. Folder and environment file

```sh
mkdir -p ~/WatariBoot-host/{tmp,cache,pyc,work/photos,downloads}
touch ~/WatariBoot-host/.start-marker
cat > ~/WatariBoot-host/env.sh <<'ENVEOF'
# Sourced per shell session only. Never add this to ~/.zshrc.
export HOSTDIR="$HOME/WatariBoot-host"
export TMPDIR="$HOSTDIR/tmp"
export PIP_CACHE_DIR="$HOSTDIR/cache/pip"
export PIP_NO_CACHE_DIR=1
export PIP_DISABLE_PIP_VERSION_CHECK=1
export PYTHONPYCACHEPREFIX="$HOSTDIR/pyc"
export PYTHONDONTWRITEBYTECODE=1
export XDG_CACHE_HOME="$HOSTDIR/cache"
export HISTFILE=/dev/null
unset PYTHONHOME PYTHONPATH
if [ -f "$HOSTDIR/venv/bin/activate" ]; then . "$HOSTDIR/venv/bin/activate"; fi
# No Homebrew or llvm-config on the PATH (F-32): see below.
export PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin"
if [ -n "$ZSH_VERSION" ]; then setopt interactivecomments; fi
ENVEOF
echo "- ~/WatariBoot-host (whole folder), created $(date). Remove: see m3a-host-setup.md section 10" > ~/WatariBoot-host/INSTALLED-host.md
source ~/WatariBoot-host/env.sh
```

`interactivecomments` lets the procedure blocks with trailing `# ...` comments be pasted into zsh [hypothesis: the default zsh of macOS has the option off].

**Cross toolchain: an Intel host needs none.** At the pinned commit, `proxyutils.py` imports `asm.py`, which imports `toolchain.py`; at import `toolchain.py` only looks for `llvm-config` or `brew` on `PATH` and, if it finds one, runs it with a 2 s timeout [verified: m1n1 `f41fa7b`, `proxyclient/m1n1/toolchain.py`, `asm.py`, `proxyutils.py`]. A compiler runs only when `ProxyUtils.exec()` gets assembly **text** [verified: same files]. The loader, `ehw2.py`, `ehw3.py`, `ehw4.py`, `idregs.py` and `hacr_probe.py` reach it only through `mrs`/`msr`, which pass a computed instruction word [verified: `sysreg.py` `sysreg_encode`; `tools/m3a/`]. So nothing is assembled on the host. The reduced `PATH` above avoids the `brew` timeout that once aborted the loader (F-32, `m3a-day2-hardware.md` 2.3). A new script that passed assembly text would need LLVM, and that is a new install: stop and ask.

## 5. Python and venv

Only for D1 (skip the first block if step 3 chose an existing Python):

```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/downloads"
curl -fL -o python.tar.gz "https://github.com/astral-sh/python-build-standalone/releases/download/20261215/cpython-3.12.16%2B20261215-x86_64-apple-darwin-install_only.tar.gz"
echo "b97d29d167d50b9e266b853edfcf8a2ff7923fb063cdf72c7e8f62e4ea9fc2f6  python.tar.gz" | shasum -a 256 -c - && tar -xzf python.tar.gz -C "$HOSTDIR"    # must say OK; creates $HOSTDIR/python
PY="$HOSTDIR/python/bin/python3"
```

The SHA-256 is the digest GitHub publishes for that asset [verified: GitHub API, 2026-12-21]. The minimum macOS of this build is not stated in the pages read [check]: if `"$PY" -V` fails on an old macOS, use the python.org installer of step 3.

For an existing Python, set `PY=<path from step 3>`. Then, in both cases (to redo the venv with another Python, add `--clear` to the `venv` line, or the old interpreter stays):

```sh
"$PY" -m venv "$HOSTDIR/venv"
source ~/WatariBoot-host/env.sh
python3 -c 'import sys; print(sys.executable, sys.version)'     # must be inside ~/WatariBoot-host/venv
```

## 6. m1n1, pinned

The pin is commit `f41fa7b4837337f43ef89701f65cc59f5b104d5b`, used on the hardware days since 2026-11-16 [verified: `docs/sessions/2026-11-16-ciani-02.md`, `2026-11-24-ciani-01.md`; `m3a-day5-ciani.md`]. The m1n1 on the M1 is v1.6.1 from the Asahi installer [verified: `re/m3a-ehw0-measurements.md`]. Nothing is built. If `work/m1n1-main` is already there, do not run this block: check which commit `INSTALLED-host.md` or the diaries record for it.

```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/downloads"
curl -fL -o m1n1.zip https://github.com/AsahiLinux/m1n1/archive/f41fa7b4837337f43ef89701f65cc59f5b104d5b.zip
echo "c6a8f6115e08de74dc715dc72d777e72e578391c6896eafec4ec1d5a33ce7464  m1n1.zip" | shasum -a 256 -c - &&
unzip -q m1n1.zip -d "$HOSTDIR/work" &&
mv -n "$HOSTDIR/work/m1n1-f41fa7b4837337f43ef89701f65cc59f5b104d5b" "$HOSTDIR/work/m1n1-main"
```

Recorded SHA-256 of this archive on 2026-11-17 and 11-24: `c6a8f6115e08de74dc715dc72d777e72e578391c6896eafec4ec1d5a33ce7464` [verified: ciani diaries]. If the check says `FAILED`, nothing is unpacked: stop and tell Marco (GitHub may repack an archive [hypothesis], but that is Marco's call).

## 7. Python packages

```sh
source ~/WatariBoot-host/env.sh
python3 -m pip install --no-cache-dir --only-binary=:all: -r "$HOSTDIR/work/m1n1-main/requirements.txt"
python3 -m pip list
```

Expected: `asn1` 3.3.0, `construct` 2.10.70, `enum-compat` 0.0.3, `pyserial` 3.5 [verified: `requirements.txt` at `f41fa7b`]. Append to `INSTALLED-host.md`: the Python used, the m1n1 commit and zip hash, these four packages.

## 8. Bundles

Sizes on Marco's data disk [verified: `du -sh`, 2026-12-21]:

| Bundle | Size | Copy |
|---|---|---|
| `day6b-j293` (with `winram/`, 663 MB) | 668 MB | yes |
| `day6b-usbprobe`, `day6b-usbhost-p1b`, `day6b-spikbd-g1b` | 4.6 MB each | yes |
| `day6b-spikbd-g1b-words` | 4.6 MB | only if Marco wants the words run available |
| `day6b-spikbd-g2` | 4.6 MB | no (never on day 6) |

On **Marco's Mac**, to a USB stick with at least 1 GB free (nothing on it is erased):

```sh
source tools/env.sh                       # from the repository checkout
STICK="/Volumes/<name of the stick>"
for b in j293 usbprobe usbhost-p1b spikbd-g1b; do cp -R "$WATARI_DATA/day6b-$b/bundle" "$STICK/day6b-$b"; done
```

The `ehw3.py` dry run of `m3a-day6.md` section 2 compares with two files that are not in any bundle. Copy them too:

```sh
cp tools/m3a/testdata/ehw3-dry-run-ctl0.txt tools/m3a/testdata/ehw3-dry-run-ctl1.txt "$STICK/"
```

On the **host**:

```sh
source ~/WatariBoot-host/env.sh
STICK="/Volumes/<name of the stick>"
for b in j293 usbprobe usbhost-p1b spikbd-g1b; do cp -R "$STICK/day6b-$b" "$HOSTDIR/work/day6b-$b"; done
for b in j293 usbprobe usbhost-p1b spikbd-g1b; do (cd "$HOSTDIR/work/day6b-$b" && echo "== $b" && shasum -a 256 -c SHA256SUMS | grep -v ': OK$'; shasum -a 256 WATARI_M1_EFI.fd SHA256SUMS); done
```

Then the two dry-run reference files (they stay outside the bundle folders):

```sh
cp "$STICK"/ehw3-dry-run-ctl0.txt "$STICK"/ehw3-dry-run-ctl1.txt "$HOSTDIR/work/"
```

Expected: no line with `FAILED`, and the hashes of the table in `m3a-day6.md` section 0.4. AirDrop works too: the folder lands in `~/Downloads` and is then moved as `m3a-day6.md` section 0.4 says.

**Quarantine.** A file that came by AirDrop or a browser carries `com.apple.quarantine`, and macOS may then kill the two dump tools (exit -9) [verified: `m3a-day2-hardware.md` 2.2]. A `cp` from a stick is not expected to add it [hypothesis]. Look with `xattr gfdt_dump fdt_m1_dump` inside a bundle folder; if the attribute is listed or preflight reports "killed", with the owner's OK and on those two files only: `xattr -d com.apple.quarantine gfdt_dump fdt_m1_dump`, then `shasum -c` again.

## 9. Checks, until everything passes

**a. Proxyclient import** (preflight does not do it: it only checks that the m1n1 folder exists and that `serial` and `construct` import [verified: `monday.py` `cmd_preflight`]). No device is opened.

```sh
source ~/WatariBoot-host/env.sh
PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" python3 -c 'from m1n1.proxy import UartInterface, M1N1Proxy, GUARD; from m1n1.proxyutils import ProxyUtils, bootstrap_port; from m1n1.sysreg import DAIF; print("proxyclient import OK")'
```

**b. Preflight, in each bundle:**

```sh
source ~/WatariBoot-host/env.sh
for b in j293 usbprobe usbhost-p1b spikbd-g1b; do (cd "$HOSTDIR/work/day6b-$b" && echo "== $b" && python3 monday.py preflight --no-record); done
```

**Expected after this setup: `PREFLIGHT PASS`, no `FAIL` line.** The `INFO USB device: no /dev/cu.usbmodem* yet` line is normal without the M1. Read `host architecture: x86_64, ...`.

| `FAIL` line | Meaning |
|---|---|
| `HOSTDIR: not set` | `env.sh` not sourced in this window |
| `venv imports serial, construct` | step 7 |
| `m1n1 checkout` | step 6 (folder name `work/m1n1-main`) |
| `... runs: exit -9` | quarantine, step 8 |
| `host architecture` | macOS older than 10.13, or an old bundle: only `day6b-*` |
| `SHA256SUMS`, `bundle files`, `winram` | copy that bundle again |
| `free disk space` | under 2 GB on this disk |

**c. Loader dry run** (no device):

```sh
cd "$HOSTDIR/work/day6b-usbprobe"
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb probe --usb-ctl 1 --dry-run --args wel2.hold=1
echo "exit=$?"                                   # expected 0
```

The bundles have never run on a real Intel Mac (only under Rosetta) [hypothesis], so this evening is their first test. A failure here goes to Marco's Mac the same evening, not to the day.

**At the day:** the proxy port appears as `/dev/cu.usbmodem<serial>1` [verified on an Apple silicon host, `m3a-day1-hardware.md` 4; same on Intel: hypothesis]; `export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)` as in `m3a-day6.md`. Keep the charger connected and stop the Mac from sleeping: in a second window run `caffeinate -dims`, stop it with Ctrl-C.

**Open: who types.** This text assumes Marco types the commands on the host. Running Claude Code there is another install and another account on the owner's Mac: not part of this setup.

## 10. Removal, after the day

First copy the results (`work/photos`, the `monday-day6` folder, `INSTALLED-host.md`) to Marco's Mac and check them there. Then show the owner what will go (`ls -la ~/WatariBoot-host`) and ask. The deletion cannot be undone. Type by hand, after the yes:

```text
rm -rf ~/WatariBoot-host
```

That removes the Python of D1, the venv, m1n1, the packages, the caches and the bundles. Outside the folder, check and remove only what this work created:

| Place | What to do |
|---|---|
| `~/Downloads` | bundle folders received by AirDrop and not moved |
| `~/.zsh_sessions`, `~/.zsh_history` | may keep this session's commands [check]; remove only ours, with the owner's OK |
| `~/Library/Caches` | look for new `pip` or `python` entries [hypothesis: none] |
| `Python 3.12` from python.org, only if the last resort was used **and** step 1 showed no 3.12 there before | move `/Applications/Python 3.12` to the Trash; then, as administrator, remove `/Library/Frameworks/Python.framework/Versions/3.12` and the links in `/usr/local/bin` that point into it [check]. The installer may also add lines to `~/.zprofile` (or `~/.bash_profile`): remove only the block it added [check] |
| The owner's Time Machine backup | stays; it is theirs |

Note in the session diary what was installed and removed (from `INSTALLED-host.md`).
