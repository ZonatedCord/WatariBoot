# tools/m3a: m1n1 proxyclient scripts for the real M1 (M3a)

Run from the host Mac with the m1n1 proxyclient on the path and the target in m1n1 proxy mode:
`M1N1DEVICE=$(ls /dev/cu.usbmodem*1) PYTHONPATH=<m1n1>/proxyclient python3 <script> [out.txt]`.
The scripts import the external m1n1 proxyclient (GPL-2.0, not vendored here); run them from a separate m1n1 checkout as described in `docs/procedures/m3a-day1-hardware.md`.
None of them imports `m1n1.setup` (it writes the PMU). Results: `re/m3a-ehw0-measurements.md`.

| Script | What it does | Writes on the target |
|---|---|---|
| `ehw0.py`, `ehw0b.py` | E-HW0 rows 1-14: system registers, ADT nodes, AIC reads (never EVENT) | none |
| `ehw0c.py` | starts the secondaries, MPIDR/MIDR/WHOAMI on all 8 cores | secondary start (volatile) |
| `daif_check.py`, `el1_ctrl.py`, `ping.py` | DAIF per core, EL1 entry control, is m1n1 alive | none |
| `e2h_test.py` | HCR_EL2.E2H write-0 test on cpu7, restores | HCR_EL2 (volatile) |
| `aic_qd5.py` | AIC SW_SET / mask / EVENT behaviour on unused IRQ 891 routed to core 7, restores | AIC registers (volatile) |
| `vgic_test.py`, `vgic_test0.py`, `vgic_masked.py` | vGIC list-register delivery to EL1 (hangs m1n1 afterwards: power cycle) | ICH_* (volatile) |
| `build-m1-payload.sh`, `watari-load.py`, `test_watari_load.py`, `j293-minimal.dts` | day-2 bundle (layer, guest, minimal DTB, loader, `fdt_m1_dump` source, SHA256SUMS), the host loader (rungs L0-L5, `--dry-run`), its fake-proxy test (`python3 -I tools/m3a/test_watari_load.py`); see `README-m1-payload.md` | RAM only: DTB, images, m1n1's FDT copy; the jump rungs leave m1n1 |
| `ehw3.py`, `test_ehw3.py` | G1 USB/DART read-only measurement of one controller (`--ctl 0` or `1`), per-block ADT power guards, DART verdict, `--dry-run`; see the section below | none (proxy wrapper whose write methods raise) |
| `colour_gate.py`, `test_colour_gate.py` | automatic colour gate (F-44): `shot-NNNN.png` against an 8-bit reference, PASS/FAIL + JSON, exit 1 on FAIL; see the section below | none (reads two PNG files) |
| `usbport.py`, `test_usbport.py` | state of one USB-C port: USB2 PHY and pipehandler words, with `--cd3217` also CD3217 status; see the section below; each run needs Marco's yes | none by default; with `--cd3217` the I2C0 controller (volatile) |
| `ehw2.py`, `test_ehw2.py` | E-HW2 read-only inventory of the state the firmware leaves (PMGR, ASC, SART, DART, DWC3); USB2 PHY only with `--phy` | none |
| `ehw4.py`, `test_ehw4.py` | internal keyboard read-only measurement (gate G1); see the section below | none |
| `usb_power.py`, `test_usb_power.py` | read-only PMGR power check the loader runs before `--usb` | none |
| `spi_power.py` | read-only PMGR power check the loader runs before `--spi` | none |
| `make-stub-wim.py` | host only: writes the empty stub `install.wim` used by `build-winram-image.sh --setup-media` | none (host file) |
| `demo/scimmietta.py` | screen demo of 2026-11-10: dancing monkey in a nappy eating bananas | framebuffer RAM |

## `build-winram-image.sh`: WinPE/Setup disk image for the RAM-disk boot (T22/T23)

Builds a raw disk image from the Windows 11 ARM64 ISO for the "Windows from RAM" path (no storage driver on the M1: EDK2 holds the image in RAM). Host-only, macOS built-ins (`hdiutil`, `diskutil`, `newfs_msdos`, `cp`, `shasum`); the ISO is attached read-only and only copied, never analysed.

- Contents by default: `efi\`, `boot\`, `bootmgfw.efi`, `bootmgr.efi` and `sources\boot.wim` only (no `install.wim`/`install.esd`, no other `sources\` files, no `setup.exe`/`support\`). `--setup-media` (below) adds `sources\SetupHost.exe` and a stub `sources\install.wim`.
- `winpe-answer/autounattend.xml`: answer file tried in QEMU only, not part of the built image (`re/driver-page-tests.md`).
- Layouts: `--gpt` (default; GPT, one FAT32 partition typed as EFI System Partition), `--mbr` (MBR + one FAT32 partition), `--superfloppy` (FAT32 directly on the disk, no partition table).
- Options: `--iso PATH`, `--out PATH` (default `$WATARI_DATA/winram/winram.img`; any path inside the repo is refused), `--force` (overwrite; otherwise an existing output is an error), `--verify-only`.
- `--setup-media` (off by default, GPT only): Windows Setup passes the "load driver" page (`re/driver-page-tests.md`, 2026-12-22): basic-data partition type, `sources\\SetupHost.exe` from the ISO, stub `sources\\install.wim` (`make-stub-wim.py`). Pass it with `--verify-only` too.
- Size is computed from the copied files plus slack, rounded up to 1 MiB, and printed. Writes `<out>.sha256` and `<out>.manifest.txt` (relative paths and sizes only); finishes by re-attaching the image read-only, listing it and checking `sources\boot.wim` and `efi\boot\bootaa64.efi`.
- macOS does not auto-mount ESP-typed partitions from `hdiutil attach`; the script attaches with `-nomount` and mounts the partition by hand. All `diskutil` commands target only the `/dev/diskN` of the script's own image (checked against `hdiutil info` and "Disk Image").
- Output images are Microsoft content: they stay under `$WATARI_DATA`, never in the repo.

```
tools/m3a/build-winram-image.sh                                   # winram.img (GPT)
tools/m3a/build-winram-image.sh --superfloppy --out "$WATARI_DATA/winram/winram-sf.img"
```

## `colour_gate.py`: objective PASS/FAIL for the panel colours (F-44)

A bench run gets a verdict instead of a person looking at pictures. Host only, reads two PNGs, runs no QEMU.

```
python3 -I tools/m3a/colour_gate.py "$WATARI_DATA/logs/winram/<TAG>/shot-0007.png" <reference.png> --serial-log "$WATARI_DATA/logs/winram/<TAG>/serial.log"
python3 -I tools/m3a/test_colour_gate.py        # host tests, synthetic images
```

- **Candidate:** only `shot-NNNN.png` (the 10-bit decode). A file named `*-as8.png` is refused with exit 2: it is the same memory read as 8-bit pixels, the image that made the colours look right on the bench and wrong on the panel.
- **Reference:** an 8-bit PNG of the same width, either the whole panel or only the guest part (height minus the band), for example a shot of `el2/boot/run-winram-ref.sh` at the same resolution.
- **Band height:** `--serial-log` (the layer's `band rows = N` line), `--band-rows N` (0 for `wel2.fb=guest`), or 360 for a 2560x1600 panel.
- **Checks:** Windows area pixel-equal to the reference (`--tol`, `--max-bad-pixels`, default 0); band pixels all in the layer's palette (the colours of `el2/vgic/fb.c`, tested against the sources), status background present; the F-44 signature (orange desktop (252,128,20), cyan dialog (3,255,255)) is named when 90% of the mismatches are 8-bit pixels read as x2r10g10b10.
- **Output:** one `PASS|FAIL colour-gate: ...` line, then one JSON line (`--json-out FILE` also writes it). Exit 0 PASS, 1 FAIL, 2 refused input or usage error.
- **Limits:** it does not know what Windows should draw (a reference that shares the error passes); it cannot read the band's text; palette colours in the wrong place pass; it says nothing about timing, cache coherence on the real M1, or the real panel (it sees the QEMU dump only). Never run against hardware photos.

## `ehw3.py`: USB / DART read-only measurement (gate G1, task U-13)

Design: `docs/design/watari-usb/` (PRD FR-1, DESIGN-IN-THE-SMALL 4, TEST-STRATEGY 4.4, RISKS R-13). Reads one controller over the m1n1 proxy; **nothing is written**:
the proxy is wrapped by `ReadOnlyProxy`, whose only methods are `read32`, `set_exc_guard`, `get_exc_count` (any other attribute raises `WriteForbidden`).

```
ehw3.py --ctl 0|1 [--step M0|M1|M2|M3|M5|M4|M6|M7|M8 ...] [--out report.json] [--dry-run]
```
- Steps run in the fixed order M0 M1 M2 M3 M5 M4 M6 M7 M8 (`--step` selects a subset; M0 always runs). M5 (GSNPSID, GCTL/PRTCAPDIR, GHWPARAMS0..8) comes before M4 (xHCI), which is read only if PRTCAPDIR = host, otherwise the report says `not valid in device mode`.
- **Power (M0):** one gate per block, from the ADT `clock-gates` of `usb-drd<N>`, `dart-usb<N>`, `atc-phy<N>` through the PMGR device table (same method as `ehw2.py`); each must read ACTIVE. DART reads need the dart-usb gate, DWC3/xHCI the usb-drd gate, the pipehandler (M6) the atc-phy gate and `atc<N>_common`. **Refusal policy (hybrid):** a block that is merely not ACTIVE (or whose gate word has PARENT_OFF/DEV_DISABLE set) is `REFUSED`: none of its registers is read, the other powered blocks are still read, exit 2 at the end. A gate that cannot be derived, an untrusted PMGR table, or an ADT address that disagrees with the table (the two DARTs must be among the `/arm-io/dart-usb<N>` reg entries; the DWC3 must be `usb-drd<N>` reg[0]; the pipehandler must be `usb-drd<N>` reg[3] = 0x3_82a8_4000 for ctl0 / 0x5_02a8_4000 for ctl1 with size >= 0x24) is a **HARD STOP**: no further hardware read, only M0, M7 and M8 still run, exit 2. If the named domains `atc<N>_usb`/`_usb_aon` disagree with the ADT gate state, M0 prints a WARNING (not a refusal).
- **Report:** text on stdout (stable: no timestamps), JSON with `--out`. Row: `M1 DART0 CONFIG @0x3_82f0_0060 = 0x00000000 [HW|state-independent] lock=0`. Tag `state-independent` = valid whatever m1n1 did (DART CONFIG/lock bit and PARAMS, hardware ID/config words); `pre-shutdown` = valid only before m1n1's USB shutdown at hand-over (TCR, TTBR, STREAMS_ENABLE, ERROR, GCTL, xHCI operational, pipehandler); the post-hand-over values come from G1b. Tags other than the DART ones are **[hypothesis]**. Rows whose register offset is itself a [hypothesis] (GHWPARAMS0..7 at 0xc140..0xc15c, GHWPARAMS8 at 0xc600, every xHCI row) carry `[offset: hypothesis]` in the report and `hypothesis: true` in the JSON; 0xc160 is GDBGFIFOSPACE and is not read.
- **DART verdict:** `AlreadyBypass` / `CanSetBypass` / `LockedTranslating` / `ErrorPending` / `NoBypassSupport` / `NoEnabledStream` (neither stream 0 nor 1 enabled in STREAMS_ENABLE; enabled streams above 1 are listed; `Unmeasured` if a DART was not read; the in-guest G1b reader prints `not-read` for the same case), computed from M1+M2 with the precedence of DESIGN-IN-THE-SMALL 3.2; it is the pre-shutdown verdict.
- **M7** dumps the ADT nodes `dart-usb<N>`, `usb-drd<N>`, `atc-phy<N>` (properties named like serial/mac/uuid/ecid/key are printed by name and length only); **M8** answers whether any RAM lies below 4 GB (ADT `/chosen` `dram-base`, `memory-map`).
- **Every read is announced on stderr first** (`[read] 0x3_82f0_0060 DART0 CONFIG`): after a hang the last stderr line is the register read last. A faulting read stops the run (exit 3). Exit codes: 0 ok, 1 no proxy, 2 refused (soft or hard) or usage, 3 fault. The xHCI CAPLENGTH must be 0x20..0x100 and a multiple of 4, else the operational registers are not read.
- Never read by `ehw3.py`: I2C/tipd, PHY power-up registers, the Apple vendor block, `STREAM_COMMAND`/`STREAM_SELECT`. A closed list of PHY and CD3217 status registers is read by `usbport.py` only (below, ADR `docs/adr/draft-usb-port-reads.md`).
- Host test: `python3 -I tools/m3a/test_ehw3.py` (fake proxy and ADT; golden files `testdata/ehw3-dry-run-ctl{0,1}.txt`, regenerate with `EHW3_UPDATE_GOLDEN=1`).

Day sequence. **Runs only on a G1-approved day with the Time Machine backup confirmed by Marco** (CLAUDE.md; no download or install is involved). Target in m1n1 proxy mode, bundle in `$HOSTDIR/work/m3a-payload`, same environment as `ehw2.py` (`docs/procedures/m3a-day2-hardware.md` section 4, `docs/procedures/m3a-ehw2-rung.md`). zsh:
```sh
source ~/WatariBoot-host/env.sh && cd "$HOSTDIR/work/m3a-payload"
export M1N1DEVICE=$(ls /dev/cu.usbmodem*1)
[ -e "$M1N1DEVICE" ] && echo "device found" || echo "NO DEVICE: do not continue"
python3 -I ehw3.py --ctl 1 --dry-run
PATH="$HOSTDIR/venv/bin:/usr/bin:/bin:/usr/sbin:/sbin" PYTHONPATH="$HOSTDIR/work/m1n1-main/proxyclient" python3 ehw3.py --ctl 1 --out "$HOSTDIR/work/photos/ehw3-ctl1.json" 2>&1 | tee "$HOSTDIR/work/photos/ehw3-ctl1.txt"
echo "exit=${pipestatus[1]}"      # zsh; in bash: set -o pipefail first, then echo $?
```
Run `--ctl 1` **first**, then `--ctl 0` (the same block with `ctl0` in the file names; on day 6 the proxy cable was on controller 0 [verified: read from m1n1, `docs/sessions/2026-12-22-marco-01.md`], still check each time; if it is in use by m1n1, its values are the live device-mode state; the reads are still plain reads). After exit 3 (a faulting read) or a hang: stop, power-cycle into m1n1 (section 4), do not repeat the same read. **The `.txt` is the primary record**; the JSON is written only after exit 0 or 2 (never after exit 1, exit 3 or an exception). The stderr trail (`[read] <address> <register>`) is inside the `.txt` because of `2>&1`: after a hang its last line is the register read last. Show Marco the `.txt`, never the device name.

## `ehw2.py --phy`

`ehw2.py` reads the USB2 PHY words only with `--phy` (off by default; without it: `PHY: not read (needs --phy and Marco's yes)`). Ask for Marco's yes before every such run.

## `usbport.py`: state of one USB-C port before the jump (F-56)

ADR: `docs/adr/draft-usb-port-reads.md` (registers, every write, what stays [hypothesis]). Reads the USB2 PHY and pipehandler words; with `--cd3217` (off by default) also five CD3217 status registers over I2C0. **An I2C read is not passive**: it writes the I2C controller and sends the register address on the bus. **Ask for Marco's yes before every run (PHY reads included); without it, do not run.**

```
usbport.py --ctl 0|1 [--cd3217] [--out report.json] [--dry-run]
```
Exit codes as `ehw3.py`: 0 ok, 1 no proxy, 2 refused (gate off, ADT address differs or does not cover the PHY, HPM absent or different, I2C bus not idle) or usage, 3 faulted read, NACK, time-out, short read, CD3217 answer not accepted or Ctrl-C (stop, no retry; no JSON). Every read and write is announced on stderr first. Host test: `python3 -I tools/m3a/test_usbport.py` (golden files `testdata/usbport-*.txt`, regenerate with `USBPORT_UPDATE_GOLDEN=1`).

## `watari-load.py --gate G5` and `--repeat N` (watari-usb G5, U-36)

- **`--usb-ctl` is required with `--usb host` and `--usb dma`** (no default): the DWC3 of that controller is reset and handed to the guest. The loader also refuses the controller that carries the m1n1 proxy when `iodev_whoami` can tell it, and says `cannot tell` otherwise [never run on the M1].
- **Gates of `--usb dma`:** `--gate G3` or `--gate G5`. Both need a bundle whose `wel2-chain.bin` carries the test-build marker (`WEL2-USB-G3-TEST-BUILD`; the G5 gate is accepted by the same test build of the layer [verified: source: branch `ralph/kbd-night-u35g5`, `el2/boot/usb_windows.c`]). With `--gate G5` the loader adds `wel2.usb=dma wel2.usb.gate=G5 wel2.usb.ctl=<n> wel2.usb.powered=<mask>` (after the same read-only PMGR power check) and refuses a `wel2.usb*` token in `--args`.
- **`--gate G5` needs `usbboot=1` strictly:** the loader reads `<--edk2 file>.build.txt` (a file of the bundle, covered by `SHA256SUMS`) and requires exactly one line `usbboot=1`. A missing manifest, no field (an older build), `usbboot=0`, any other value or a conflicting repeat is refused with exit 2 before anything is sent. The layer cannot check this; the loader is the only check [verified: G5-ARCHITECTURE]. `--gate G5` with anything but `--usb dma` stays refused.
- **`--repeat N`:** N pushes of the same payload, `1..5` (default 1, anything else is exit 2). N > 1 needs `--usb dma --gate G5` and rung D2. Each push is a full run; the payload identity is the SHA-256 of the files sent plus the `wel2.usb*` tokens (not the heap addresses). The run stops at the first push that fails or whose payload differs from push 1. The identity (file hashes, firmware manifest, `wel2-chain.bin`, RAM-disk hash, the full boot-argument string with address-valued tokens masked) is checked before the first write of each push, so a differing push sends nothing. On a real device pushes 2..N need m1n1 back on the proxy first (a manual power cycle by the operator); the loader then reconnects, and a failed reconnect exits 1 [hypothesis: not exercised, only the fake proxy and `--dry-run` were run]. The G5 manifest is also checked before the proxy is opened.
- **`--allow-usb-write` (U-38, gate G5a):** required with a firmware whose manifest says `usbwrite=1` (the `--usbboot --usbwrite` TEST build, which **writes** to the scratch partition); such a firmware is refused in every other run (G2, G3, no `--usb`, G5 without the flag), and the flag is refused with any other firmware or with `--repeat`. A manifest without the field counts as `usbwrite=0` only when it does not say `usbboot=1`: with `usbboot=1`, G5 and the bundler require exactly one `usbwrite=0` or `usbwrite=1` line (missing, duplicated or other values are refused). The bundler needs `WATARI_M1_USBWRITE_OK=1` as well as `WATARI_M1_USBBOOT_OK=1`.
- Test: `python3 -I tools/m3a/test_usb_load.py` (fake proxy).

## `watari-load.py` with the G3 ladder firmware (F-56, `docs/adr/draft-usb-host-ladder.md`)

Firmware: `tools/build-edk2-m1.sh --bgr8 --usbg3-ladder` (manifest `usbg3_ladder=1`); bundle: `WATARI_M1_USBG3_OK=1 WATARI_M1_EFI=$WATARI_DATA/build-m1/WATARI_M1_EFI-bgr8-usbg3-ladder.fd tools/m3a/build-m1-payload.sh <new dir>`. Every run needs Marco's yes that day; rung C its own explicit yes.

- Always `--usb dma --gate G3 --usb-ctl 1` (given explicitly; anything else is refused).
- `--usb-rung A|B|C|all` (default `all`) runs one rung alone or the ladder.
- `--usb-phy-host --confirm-usb-phy-write` (both, rung `all` or `C`) allows rung C, which writes the USB2 PHY and pipehandler; the loader first requires the atc-phy1 power gates ACTIVE and the ADT to cover both windows.

Bench: `tools/m1bench/run-usb-g3.sh ladder` (QEMU with patch 0013).

## `ehw4.py`: internal-keyboard read-only measurement (watari-spi-kbd gate G1)
Steps A0..A5: PMGR power state of the SPI3 chain and pin controllers (A1, the only hardware reads: PMGR words), then the ADT facts of `/arm-io/spi3`, the `gpio` nodes, `dockchannel-mtp`, `/options` (names only) and the reference-clock candidate. No write primitive; it loads `ehw3.py` and `ehw2.py` from its own folder. `--step`, `--dry-run`, `--out`; exit 0 ok, 1 no proxy, 2 refused, 3 fault. Procedure: `docs/procedures/m3a-spikbd-g1-readonly.md`. Host test: `python3 -I tools/m3a/test_ehw4.py` (synthetic ADT).

## `watari-load.py --spi probe|poll`: the internal keyboard windows (watari-spi-kbd K-5, K-6)

- `--spi probe --gate G1b` (guest reads only) or `--spi poll --gate G2` (SPI3 and `pinctrl_ap` writable). Needs `--edk2`; not together with `--usb`; `irq` is refused (no interrupt route yet).
- Before anything is sent the loader reads (never writes) the PMGR state of `spi3`, `sio`, `sio_cpu`, `spi_p`, `gpio` (`spi_power.py`); all must be ACTIVE. If one is not, it exits 2: powering it is a separate gate (design Q-4).
- It then appends `wel2.spi=`, `wel2.spi.gate=`, `wel2.spi.powered=0xf` and, when the ADT property is known (after G1; today it is not), `wel2.spi.layout=`. A hand-written `wel2.spi*` token in `--args` is refused.
- The layer logs one `SPI win <name> <pa> <len> RO|RW` line per window. `pinctrl_nub` is `NOT MAPPED` until G1 gives its address. These commands do not approve a hardware step: each gate needs Marco's yes on the day.
