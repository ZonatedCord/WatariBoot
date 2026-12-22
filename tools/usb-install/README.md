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
