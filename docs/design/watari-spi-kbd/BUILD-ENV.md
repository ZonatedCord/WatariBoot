<!-- SPDX-License-Identifier: MIT -->
# Windows ARM64 driver build VM (task N-6)

**Status 2026-12-21: scripts, sample driver and docs are ready; the first build has NOT been run.** The VM reaches the lock screen but the `watari` account is not logged in (see "Open issue").

## What it is
A persistent qcow2 overlay (`build-vm.qcow2`) on top of the bench base `win11.qcow2` (Windows 11 ARM64, local user `watari`, Italian locale and keyboard, test signing on) [verified: `tools/autounattend/README.md`]. It exists to build Windows kernel drivers (the future SPI keyboard driver, K-12) on the Mac, without Visual Studio or a network. The base image and its firmware files are never written; the overlay has its own `build-vm-efi.img` and `build-vm-vars.img`.

## Files on the data disk (`$WATARI_DATA`)
| File | Size |
|---|---|
| `ewdk/EWDK_26H2_28000.iso` (Enterprise WDK: VS 2026 Build Tools 18.8.3, Windows SDK, WDK) | 19,560,370,176 bytes |
| `ewdk/watari-src.iso` (our sample driver, from `make-src-iso.sh`) | about 0.9 MB |
| `vm/build-vm.qcow2`, `vm/build-vm-efi.img`, `vm/build-vm-vars.img` | grow with use |

## Start and use
```
tools/spi-kbd/make-src-iso.sh                      # sample-kmdf -> ewdk/watari-src.iso
BUILD_VM_ISO="$WATARI_DATA/ewdk/EWDK_26H2_28000.iso" \
BUILD_VM_ISO2="$WATARI_DATA/ewdk/watari-src.iso" tools/spi-kbd/build-vm.sh start
tools/spi-kbd/vm.py "$WATARI_DATA/run/build-vm-mon.sock" shot out.png   # screenshot (sends a shift key first)
tools/spi-kbd/build-vm.sh stop
```
Both CDs are attached as separate `usb-storage` devices on the xhci controller. Headless, HVF, one QEMU at a time. Keyboard input goes through the QEMU monitor (`vm.py key|type`, Italian layout mapping).

## How the EWDK is used
Mount the EWDK ISO in the guest and run `<drive>:\LaunchBuildEnv.cmd` from an administrator command prompt (UAC: Alt+S), then run `<src drive>:\build.cmd` from the source CD. It copies `tools/spi-kbd/sample-kmdf/` to `C:\watari\sample-kmdf`, runs msbuild (ARM64, Release, `WindowsKernelModeDriver10.0`, KMDF, TestSign) and writes `C:\watari\build-log.txt`; its last line is `BUILD-RESULT: OK` or `BUILD-RESULT: FAIL`. Steps from Microsoft's EWDK instructions [verified: task brief]; the project file layout is from public WDK documentation and is [hypothesis] until the first build succeeds.

## Why no network
Guest networking does not work: no NIC model offered by QEMU has an inbox Windows ARM64 driver (tested 2026-12-21) [verified: task brief]. Everything enters the guest on CD images, which also keeps the toolchain off the Mac.

## Secrets
The WDK's auto-generated test certificate is created inside the guest and lives only in the overlay image. It is never exported to the repo. Removing the overlay removes it.

## Open issue: guest login
The base image's AutoLogon was set to `LogonCount 1` and is already consumed [verified: `tools/autounattend/README.md`], so every boot ends at the lock screen with a `watari` password prompt [verified: screenshots `$WATARI_LOGS/screens/n6-a4.png`, `n6-a7.png`]. Sending `shift` (as `vm.py shot` does) during boot also cancels any pending AutoLogon. The project owner must log in once, or decide how the build VM should sign in (for example a persistent AutoLogon set up by the owner); the automation did not type the password.

## Removal
`tools/uninstall-watari.sh` (dry-run by default, `--yes` to act) lists and removes the EWDK ISO, the source ISO and the three build-VM files; everything is also inside the data folder. See `docs/INSTALLED.md`.

## First login (Marco, once)
The overlay stops at the `watari` password prompt (F-50). To log in with a window:
`BUILD_VM_DISPLAY=cocoa BUILD_VM_ISO="$WATARI_DATA/ewdk/EWDK_26H2_28000.iso" BUILD_VM_ISO2="$WATARI_DATA/ewdk/watari-src.iso" tools/spi-kbd/build-vm.sh start` (after `source tools/env.sh`). The script refuses to start while another QEMU runs. After the login, Windows keeps the session while the VM stays up; `tools/spi-kbd/build-vm.sh stop` shuts it down. Before the EWDK is used, Marco confirms its licence ("enterprise-wdk-license-2026", a separate licence from the VS Build Tools and WDK terms).

## First build (2026-12-21) [verified: screens `$WATARI_LOGS/screens/n6-m12.png`, `n6-build-ok.png`]
After Marco's login and his yes to the EWDK licence, the sample driver built in the VM with `D:\LaunchBuildEnv.cmd` (EWDK `br_release_svc_prod1.28000.3231`, VS 2026 Developer Command Prompt 18.8.3, WDK 10.0.28000.0) and `E:\build.cmd` (a normal, non-elevated prompt was enough): `msbuild exit code 0`, package `C:\watari\sample-kmdf\ARM64\Release\WatariSample\` with `WatariSample.sys` (9,976 bytes), `WatariSample.inf` and a test-signed `watarisample.cat`. The WDK generated its own test certificate inside the VM image (removed with the overlay).
Two fixes were needed, now in both our INFs/projects: the models section needs a `TargetOSVersion` decoration (`NTarm64.10.0...16299`, InfVerif error 1199 for DIRID 13 otherwise), and the project must list `<FilesToPackage Include="$(TargetPath)" />` (otherwise the package folder holds only the INF and Inf2Cat fails with 22.9.1).
Driving the guest from the host: `vm.py type` sends keys too fast for this guest (letters get swapped, a Windows key can stick); send one key every ~80 ms and wait for the screen, which lags by a few seconds. The CD image can be replaced while the VM runs: `eject -f cd2`, then `change cd2 <iso> raw read-only` in the monitor.
