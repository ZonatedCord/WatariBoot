<!-- SPDX-License-Identifier: MIT -->
# tools/usb-install

Host-side tools for the USB install path (design: `docs/design/watari-usb/G5-ARCHITECTURE.md`).

- `make-scratch-image.py`: builds the G3/G5a stick image as a **regular file** (GPT, data partition with the seeded pattern, 1 MiB tag partition, scratch partition). Refuses `/dev/*` and existing files. It never writes to a disk; writing a stick is a separate reviewed step.
  - Test image: `python3 -I tools/usb-install/make-scratch-image.py --out /tmp/x.img [--size 16 --data-mib 4 --seed 0x57415241]`
  - Real size: `--full` (1603 MiB, sparse scratch).
  - `--check IMAGE`: classify with `wtag.py`; exit 0 only for `DiskApproved`.
- `wtag.py`: tag and GPT validator (protective MBR, both GPT copies, CRCs, type allow-list, tag line). Reference for the C classifier of U-32.
- Tests: `python3 -I tools/usb-install/test_make_scratch_image.py`
- `verify-write-test.py snapshot|check IMAGE`: off-machine judge of the G5a write proof (U-38). Snapshot before, check after (`--seed` from the screen, chosen by the firmware at run time): the written region equals the pattern, differs from the snapshot, and everything outside it is unchanged. Regular files by default; `--device-read-only` opens a device node `O_RDONLY` (Marco only, `docs/procedures/m3a-usb-g5.md` 6). Tests: `python3 -I tools/usb-install/test_verify_write_test.py`.
- `write-image.py IMAGE <target> [--write]`: guarded writer of a prepared image (U-37). **Dry run by default**; a real write needs `--write` AND the typed confirmation (size and model typed back). Accepts only a blank target (first and last MiB zero; the confirmation then says that only those were checked and that data further on may be recoverable and will be destroyed) or a target with a valid Watari tag; refuses everything else with no override (NTFS, exFAT, Linux, any Apple partition even with a tag: Q5-2 pending, default refuse), plus internal, boot, synthesized, mounted, non-USB disks, more than one external disk, and a disk smaller than the image. Exit codes: 0 done / dry run passed, 1 refused or failed, 2 usage. Writes go through one guarded function with a byte allow-list, then the target is read back and compared by hashes and re-classified. **Agents never run it against a physical disk**; the real steps (with the unmount and blanking steps done by hand) will be in the U-43 procedure after review, not here.
- Tests: `python3 -I tools/usb-install/test_write_image.py` (fixture files only; `diskutil` is replaced by fake plists, never called).

## Install image (U-30, U-31)

- `make-image.sh [--iso FILE] [--out FILE] [--bench-flow]`: from a blank file to an applied, bootable Windows 11 Pro ARM64 image, unattended, in QEMU/HVF. Refuses `/dev` paths, existing outputs and an ISO whose SHA-256 differs from the recorded one. Windows PE from the ISO runs `winpe/watari-apply.cmd` (answer file on a second CD): it picks the one disk with the image's GPT disk GUID and size, formats ESP and Windows, `dism /Apply-Image`, `bcdboot /f UEFI`, copies the first-boot answer file. Windows Setup is never run on the disk. Writes `FILE.manifest.txt`; the image is left read-only.
- Layout (fixed GUIDs, host-written GPT, `wtag.py` approves it): ESP 300 MiB, MSR 16 MiB, Windows, 1 MiB tag.
- The apply uses an NVMe target with `cache=unsafe` (usb-storage was about ten times too slow on the data disk); the image does not depend on the bus.
- `usbimage.py boot IMG --case NAME [--dev storage|removable|uas] [--input]`: boot a throw-away overlay as the only disk, screenshots and `meta.txt` in `$WATARI_DATA/run-u30/`.
- Small sticks: `--size-gib 14 --compact` (system files compressed by DISM); `--mem 4G` when the Mac is short of memory.
- First boot: account and autologon of `tools/autounattend` (test credentials, bench), `watari-boot.cmd` at each logon: read-only `chkdsk`. Only an image built with `--bench-flow` (marker `C:\watari\bench-flow.txt`, `bench_flow=1` in the manifest) restarts after the first desktop and shuts down after the second.
- **Warning:** the image built on 2026-12-22 (SHA-256 `f35f4fa6...`) predates that gate and restarts and shuts down unconditionally. Do not write it to any real disk; use `win11-usb-v2.img` (SHA-256 `27ccf5f5...`, `bench_flow=0`, booted only as far as first-boot setup).
- Tests: `python3 -I tools/usb-install/test_make_image.py`

## Setup stick of the combined USB + keyboard run (gate G5K)
`make-setup-stick.py` makes an image FILE (1 GiB by default) from a setup image of `tools/spi-kbd/make-setup-media.sh` and a driver
package: GPT the disk guard approves, the 1 MiB pattern partition of the G3 ladder's coherency probe at LBA 2048 (all 0x55, so one
stick serves the ladder and the combined run), one FAT32 partition, the Watari tag, `watari-check/check.bin` and a check window in Windows PE (disk
and volume list, SHA-256 of `check.bin` read by our own `sha256chk.exe` against the expected value, keyboard device report; Windows PE
has no `certutil` or `findstr`, seen on the bench). The image holds Microsoft files and stays
under `$WATARI_DATA`. Decision and risks: `docs/adr/draft-usb-keyboard-combined-run.md`.

    source tools/env.sh
    python3 -I tools/usb-install/make-setup-stick.py --source "$WATARI_DATA/setup-media-<tag>/winram-spihid.img" \
        --driver-pkg <driver package dir> --out "$WATARI_DATA/usb-stick-<tag>/watari-setup.img"
    python3 -I tools/usb-install/test_make_setup_stick.py

Writing it to the stick is a separate, manual step on the real device (`write-image.py`, dry run first). The stick then goes on the Mac's
port through a passive adapter, or behind hubs only with a `--usb-hubs` firmware (default off: the disk guard refuses a hub). The same
firmware passes over a USB-C billboard function without endpoints (F-59). A card reader, keyboard or network function of an adapter
refuses the disk in both cases.

The day: first the coherency line with the ladder firmware (`--bgr8 --usbg3-ladder`, `WATARI_M1_USBG3_OK=1`; it must say
`USB: coherency coherent ... PASS`), then the combined firmware.

    python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G3 --usb-ctl 1 --go --args wel2.hold=1

Build, bundle and load (the loader accepts nothing else for this firmware):

    WATARI_M1_USB_CID=PNP0D10 WATARI_M1_USB_CCA=1 WATARI_M1_SPIKBD_REFCLK_HZ=120000000 WATARI_M1_SPIKBD_BUS_HZ=8000000 \
        WATARI_M1_SPIKBD_INPUTS_G2_PROVEN=1 \
        tools/build-edk2-m1.sh --bgr8 --usbboot-spikbd-win      # add --usb-hubs behind hubs
    WATARI_M1_USBKBD_OK=1 WATARI_M1_EFI=<the .fd> tools/m3a/build-m1-payload.sh <new directory>
    python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G5K --spi poll --usb-ctl 1 \
        --cpuif trap-notc --smp --go --args wel2.hold=1

The bundle step applies the clock rule of gate G4 (see the ADR, "Clock inputs").
