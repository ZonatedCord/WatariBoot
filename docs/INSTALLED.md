# What was installed on the Mac (Gate B)

Time Machine backup confirmed by the user before the downloads. State verified on 2026-10-13.

## Homebrew packages added
Requested: `qemu acpica llvm lld nasm`. The others are automatic dependencies.

| Package | Version | Role |
|---|---|---|
| qemu | 11.1.2 | emulator (test bench) |
| acpica | 20260408 | `iasl`, the ASL/ACPI compiler |
| llvm | 23.1.3_1 | clang + llvm-objcopy for the CLANGDWARF toolchain (keg-only, not added to the PATH) |
| lld | 23.1.3 | linker |
| nasm | 3.02 | assembler (not needed for AARCH64, kept for x86 targets) |
| capstone, dtc, libslirp, openssl@4, vde, z3 | 5.0.9, 1.8.1, 4.9.5, 4.0.3, 2.3.3, 5.1.0 | dependencies of qemu/llvm |

Reference list "before": `/Volumes/Arthur Fonzarelli/WatariBoot-data/brew-prima.txt`.
Space (Cellar): qemu 696M, llvm 1.8G, lld 5.8M, nasm 2.9M, acpica 3.3M.

## Toolchain
EDK2 `CLANGDWARF` (documented in `BaseTools/Conf/tools_def.template`: "Linux, Windows, Mac", requires Clang >= 9) with Homebrew's LLVM/lld. Target `-target aarch64-linux-gnu`.

## Downloaded data (external disk only)
Root: `/Volumes/Arthur Fonzarelli/WatariBoot-data/` (total ~1.0G)
- `src/edk2/`: clone of `tianocore/edk2` tag `edk2-stable202608` (commit 2970e56, `--depth 1`, submodules included), 695M before the build.
- `src/edk2/Build/`: output of the ArmVirtQemu build, 355M.
- `logs/`: build and QEMU logs (`b2-uefi.log`, `b2-uefi-tcg.log`, `b2-uefi-hvf.log`, `b2-build.log`).
- `run/`: 64M copies of the firmware used by QEMU (`efi.img`, `vars.img`).
- `vm/` (Gate B, V0): `win11.qcow2` (NVMe disk of 64G virtual, sparse), `win11-efi.img` and `win11-vars.img` (64M pflash each; the variables are recreated by deleting the file). Order of magnitude of the space: qcow2 a few MB until installation, 128M for the two pflash files (sparse).
- `logs/screens/`: screenshots (PNG) of the headless tests; `logs/win-cmd.txt` (QEMU command), `win-qemu.log`, `win-serial.log`.
- `run/qemu-mon.sock`, `run/qemu.pid`: QEMU monitor and pid of the headless test.
- `vm/unattend.iso` (small, ~1 MB): contains `autounattend.xml` (from `tools/make-unattend-iso.sh`); it is attached with `run-qemu-windows.sh --unattend`.
- `iso/`: Windows 11 ARM64 it-it ISO (8.4G) + SHA256.txt.
- `brew-prima.txt`: brew packages present before.

Outside the external disk: only the symbolic link `/tmp/watari-data` -> data folder (created by `tools/env.sh`; it is needed because EDK2 does not accept spaces in paths; it disappears on reboot).

## Scripts
`tools/env.sh`, `tools/build-edk2.sh`, `tools/run-qemu-uefi.sh`, `tools/run-qemu-windows.sh`, `tools/test-qemu-windows.sh`, `tools/uninstall-watari.sh`.

## How to remove everything
With the script (default is dry-run, it deletes nothing):
```
tools/uninstall-watari.sh          # shows what it would do
tools/uninstall-watari.sh --yes    # runs it (asks for confirmation for the data folder)
```
By hand:
```
brew uninstall qemu acpica llvm lld nasm
brew autoremove        # check the proposed list before confirming
rm -f /tmp/watari-data
rm -rf "/Volumes/Arthur Fonzarelli/WatariBoot-data"
```
To compare: `comm -13 <(sort brew-prima.txt) <(brew list --formula | sort)` must return empty.

## On the Arduino UNO Q (the board, not the Mac)
The M1 host of `docs/procedures/m3a-host-unoq.md`. Installed 2026-12-27 [verified: board]:
- With `apt`: `gcc`, `libc6-dev`, `make`, `python3-venv`, and their dependencies.
- Claude Code 2.1.358 under `~/.local`, with a `PATH` line added to `~/.bashrc`.
- 2026-12-29, by `tools/unoq/setup-host.sh --install`, all inside `~/WatariBoot-host`: m1n1 source at the pinned commit, a Python venv with `asn1` 3.3.0, `construct` 2.10.70, `enum-compat` 0.0.3 and `pyserial` 3.5. Goes away with that folder.

Removal (`tools/uninstall-watari.sh` does not cover the board): remove the four packages with `apt` and then the dependencies it reports as no longer needed, checking the proposed list first; delete the Claude Code files under `~/.local`; take the added `PATH` line out of `~/.bashrc`.

## Night of 2026-10-14 (N3/N4)
- Repo: `edk2-apple/WatariQemuPkg/`, `tools/build-edk2-watari.sh`, `tools/acpigen/src/{fadt,dbg2,qemu_virt_model}.c`.
- External disk: `WatariBoot-data/vm/QEMU_EFI-watari.fd`, `/tmp/watari-data/build-watari/` (separate EDK2 workspace), `win11.qcow2` (~14 GB, Windows 11 installed). Removal: delete these paths.

## Arm specifications (task M0-A, 2026-10-15)
The user (Marco) authorized downloading the official Arm reference documents (Time Machine backup confirmed beforehand). Nothing else was downloaded or installed: text was extracted with `pdftotext`, which was already present on the Mac.

Folder: `~/WatariBoot-specs/` (internal disk, outside the repository; ~192 MB including `txt/`, the plain-text extraction made with `pdftotext -layout`, ~62 MB).

| File | Size | Document | Source URL (via `documentation-service.arm.com`) |
|---|---|---|---|
| `DDI0487M_d_arm_arm.pdf` | 129 MB (129,014,701 bytes) | Arm Architecture Reference Manual for A-profile, DDI 0487 M.d | `https://documentation-service.arm.com/static/6abbec2a6db85c5e6614a4a1` (listed at `https://developer.arm.com/documentation/ddi0487/latest`) |
| `IHI0069H_b_gic.pdf` | 9.9 MB (9,941,288 bytes) | Arm GIC Architecture Specification v3/v4, IHI 0069 H.b | `https://documentation-service.arm.com/static/67eaa4d098aa3c3b6eea7351` (listed at `https://developer.arm.com/documentation/ihi0069/latest`) |
| `DEN0022F.b_PSCI.pdf` | 2.1 MB (2,085,288 bytes) | Arm Power State Coordination Interface, DEN0022 F.b | `https://documentation-service.arm.com/static/6703a8b8d7e4b739d817e10d` (listed at `https://developer.arm.com/documentation/den0022/latest`) |
| `DEN0028_SMCCC_1_7_H.pdf` | 330 KB (330,194 bytes) | SMC Calling Convention, DEN0028 1.7 H | `https://documentation-service.arm.com/static/6a671847ec643d218065cdd5` (listed at `https://developer.arm.com/documentation/den0028/latest`) |

The PDFs are the property of Arm and are **not** redistributed: they stay out of the repository. The check made with them is in `re/el2-m0-register-check.md`.

How to remove: `rm -rf ~/WatariBoot-specs` (or `tools/uninstall-watari.sh --yes`, which also removes it).

## M1-4 (2026-10-20): EDK2 `ArmVirtQemuKernel` build
Nothing downloaded or installed. `tools/build-edk2-kernel.sh` compiles the already-present EDK2 sources (same CLANGDWARF toolchain, `tools/edk2-hvf-gicv3.patch` already applied) on the external data disk:
- `WatariBoot-data/src/edk2/Build/ArmVirtQemuKernel-AArch64/` (EDK2 build tree, ~200 MB), log `WatariBoot-data/logs/m1-4-build-kernel.log`.
- `WatariBoot-data/build-kernel/QEMU_EFI-kernel.fd` (3 MB, the image loaded into RAM by `el2/boot/run-m1-4.sh`).
Removal: delete those paths. In the repo, `el2/boot/build-chain/` is a git-ignored build output (`make -C el2/boot clean`).

## #42 QEMU source build with a Watari AIC (2026-11-03)
Time Machine backup confirmed by Marco on 2026-11-02, who authorized exactly these downloads/installs. Nothing else was downloaded.

| What | Version | Size | Where | Remove |
|---|---|---|---|---|
| QEMU source tarball `qemu-11.1.2.tar.xz` (from `https://download.qemu.org/`), same version as the Homebrew QEMU | 11.1.2 | 135 MB (141,815,216 bytes) | `$WATARI_DATA/qemu-watari/dl/` | with the data folder |
| Its detached signature `qemu-11.1.2.tar.xz.sig` | - | 310 bytes | same folder | same |
| Homebrew `ninja` (QEMU build prerequisite; QEMU bundles meson, `configure --disable-download` so nothing else is fetched) | 1.13.2 | 438 KB | `/opt/homebrew/Cellar/ninja` | `tools/uninstall-watari.sh --yes` (ninja is not in `brew-prima.txt`, it was NOT installed before: checked with `which ninja` and `grep ninja brew-prima.txt`) or `brew uninstall ninja` |
| Work image `work.sparseimage` (12 GB sparse APFS image, attached at `/private/tmp/watari-qemu`; QEMU's configure refuses paths with spaces); it holds the source trees and the build (about 2-3 GB when built) | - | grows with use | `$WATARI_DATA/qemu-watari/work.sparseimage` | `hdiutil detach /private/tmp/watari-qemu` (done by `tools/uninstall-watari.sh --yes`), then the data folder |
| Second work image `work-g2.sparseimage` (G2-5a, 2026-12-14; 12 GB sparse APFS image attached at `/private/tmp/watari-qemu-g2`; same layout as the first; holds the series 0001-0011 build so the build in use is not overwritten). Built by `WATARI_QEMU_IMG=... WATARI_QEMU_WORK=/private/tmp/watari-qemu-g2 tools/qemu-watari/build.sh`; binary `/private/tmp/watari-qemu-g2/build/qemu-system-aarch64`. No download (same tarball, same ninja) | - | grows with use (about 3 GB built) | `$WATARI_DATA/qemu-watari/work-g2.sparseimage` | `hdiutil detach /private/tmp/watari-qemu-g2` (done by `tools/uninstall-watari.sh --yes`), then delete the image file or the data folder |
| Third work image `work-n5.sparseimage` (N-5, 2026-12-16; 12 GB sparse APFS image attached at `/private/tmp/watari-qemu-n5`; it holds the series 0001-0012 build (SPI3, pin controllers, fake SPI keyboard) so the G2 build stays usable). **The image file moved on 2026-12-16 to the data disk, `$WATARI_DATA/qemu-watari/work-n5.sparseimage`**; the file it was copied from, `/private/tmp/work-n5.sparseimage` (internal disk, a copy of the 4 GB G2 image onto the data disk had run at about 2 MB/s and was abandoned; this one was built from the tarball in about 4 minutes), may still exist there as a second copy, so **both locations are listed for removal**. Attach it with `hdiutil attach "$WATARI_DATA/qemu-watari/work-n5.sparseimage" -mountpoint /private/tmp/watari-qemu-n5 -nobrowse`. Built by `WATARI_QEMU_IMG=<image> WATARI_QEMU_WORK=/private/tmp/watari-qemu-n5 tools/qemu-watari/build.sh`; binary `/private/tmp/watari-qemu-n5/build/qemu-system-aarch64`. No download (same tarball, same ninja) | - | about 3 GB each | `$WATARI_DATA/qemu-watari/work-n5.sparseimage` and `/private/tmp/work-n5.sparseimage` | `hdiutil detach /private/tmp/watari-qemu-n5` (done by `tools/uninstall-watari.sh --yes`), then delete both image files (the one on the data disk goes with the data folder) |
| Fourth work image `work-ladder.sparseimage` (G3 ladder, 2026-12-27; 12 GB sparse APFS image attached at `/private/tmp/watari-qemu-ladder`; same layout as the first; holds the series 0001-0013 build). Built by `WATARI_QEMU_IMG="$WATARI_DATA/qemu-watari/work-ladder.sparseimage" WATARI_QEMU_WORK=/private/tmp/watari-qemu-ladder tools/qemu-watari/build.sh`; binary `/private/tmp/watari-qemu-ladder/build/qemu-system-aarch64`. No download (same tarball, same ninja) | - | about 3 GB | `$WATARI_DATA/qemu-watari/work-ladder.sparseimage` | `hdiutil detach /private/tmp/watari-qemu-ladder` (done by `tools/uninstall-watari.sh --yes`), then delete the image file or the data folder |

`build/pyvenv` and `pyshim/` (a 2-line tomli shim) also live in the image, created by `build.sh` (T9, no download); removed with the image.

Integrity: sha256 of the tarball `731b5681e4bb18be313231579b8efd0296c5b015fa36dc533874b639ba838016` (pinned in `tools/qemu-watari/build.sh`, checked on every build; `xz -t` ok). **The GPG signature was NOT verified**: the QEMU release key is not on this Mac and importing it would be one more download. Side effect: `gpg --verify` created an empty `~/.gnupg` (keyring only, no keys) on 2026-11-03; harmless, `rm -r ~/.gnupg` removes it (the uninstall script only reminds about it).
Not touched: the Homebrew QEMU (`/opt/homebrew/bin/qemu-system-aarch64`). Our binary is `/private/tmp/watari-qemu/build/qemu-system-aarch64`, used by explicit path (`QEMU=`). Details: `tools/qemu-watari/README.md`.

## N-6 (2026-12-21): Windows ARM64 driver build VM
The project owner accepted the Enterprise WDK licence and authorized this one download. Nothing was installed on the Mac (the toolchain lives only inside the VM, mounted from a CD image). Details: `docs/design/watari-spi-kbd/BUILD-ENV.md`.

| What | Size | Where | Remove |
|---|---|---|---|
| Enterprise WDK ISO `EWDK_26H2_28000.iso` (VS 2026 Build Tools 18.8.3 + Windows SDK + WDK), from `https://download.microsoft.com/download/42228203-843f-451a-ad05-6d00871ce61f/EWDK_br_release_svc_prod1_28000_261009-2239.iso` | 19,560,370,176 bytes (18.2 GB), complete 2026-12-21 21:53, SHA-256 `cc193f9c38930f56b12bd9c17f9ff62472b0733c3f33fa2a6b90ffec16fbd3d6` (in `EWDK_26H2_28000.iso.sha256` beside it; Microsoft publishes no hash) | `$WATARI_DATA/ewdk/` | `tools/uninstall-watari.sh --yes` or delete the file |
| Source ISO `watari-src.iso` (the sample KMDF driver, built by `tools/spi-kbd/make-src-iso.sh`) | < 1 MB | `$WATARI_DATA/ewdk/` | same |
| VM overlay `build-vm.qcow2` (backing `win11.qcow2`, which is never written) plus its own `build-vm-efi.img` and `build-vm-vars.img`. The WDK test certificate and the build output exist only inside this overlay | grows with use (about 1-3 GB) | `$WATARI_DATA/vm/` | same |
| Run state: `build-vm.pid`, monitor socket; logs `n6-*.log`, screenshots `screens/` | small | `$WATARI_DATA/run/`, `$WATARI_LOGS` | with the data folder |

Not installed: no brew, pip or npm package, no driver samples from the web (the sample driver is our own code).

## N-8 (2026-12-21): Windows setup media with the keyboard driver
Nothing downloaded or installed. `tools/spi-kbd/make-setup-media.sh --out $WATARI_DATA/setup-media-n8` writes a COPY of the winram image (about 700 MB, contains Microsoft boot files, so it stays on the data disk and never in the repo) plus the answer-file fragment, `dism-fallback.cmd` and BCD copies. Details: `tools/spi-kbd/README.md`.

| What | Size | Where | Remove |
|---|---|---|---|
| `winram-spihid.img` (+ `.sha256`), `autounattend.xml`, fragment, `bcd-from-image/`, `dism-fallback.cmd`, `NEXT-STEPS.txt` | about 700 MB | `$WATARI_DATA/setup-media-n8/` | `tools/uninstall-watari.sh --yes` or `rm -rf` the folder |

## U-30 (2026-12-22): USB install image
Nothing downloaded or installed. `tools/usb-install/make-image.sh` applies Windows from the ISO already present.

| What | Size | Where | Remove |
|---|---|---|---|
| `win11-usb.img` (raw, sparse, 40 GiB virtual, read-only) with its `.manifest.txt`, and the `build-<UTC>/` work folders (contain Microsoft boot files in firmware variables and logs, never in the repo) | about 15-25 GB used | `$WATARI_DATA/usb-image/` | `tools/uninstall-watari.sh --yes` or delete the folder |
| Bench runs: overlays, screenshots, serial and trace logs | a few GB per case | `$WATARI_DATA/run-u30/` | same |
