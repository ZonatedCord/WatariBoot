<!-- SPDX-License-Identifier: MIT -->
# tools/usb-install

Host-side tools for the USB install path (design: `docs/design/watari-usb/G5-ARCHITECTURE.md`).

- `make-scratch-image.py`: builds the G3/G5a stick image as a **regular file** (GPT, data partition with the seeded pattern, 1 MiB tag partition, scratch partition). Refuses `/dev/*` and existing files. It never writes to a disk; writing a stick is a separate reviewed step.
  - Test image: `python3 -I tools/usb-install/make-scratch-image.py --out /tmp/x.img [--size 16 --data-mib 4 --seed 0x57415241]`
  - Real size: `--full` (1603 MiB, sparse scratch).
  - `--check IMAGE`: classify with `wtag.py`; exit 0 only for `DiskApproved`.
- `wtag.py`: tag and GPT validator (protective MBR, both GPT copies, CRCs, type allow-list, tag line). Reference for the C classifier of U-32.
- Tests: `python3 -I tools/usb-install/test_make_scratch_image.py`
