<!-- SPDX-License-Identifier: MIT -->
# Tools

Run `source tools/env.sh` first; it checks the data disk. Everything installed is listed in [docs/INSTALLED.md](../docs/INSTALLED.md).

| Path | What |
|---|---|
| [acpigen/](acpigen/) | ACPI table generator, with host tests |
| `build-edk2*.sh` | EDK2 builds: stock, our QEMU platform, kernel image, M1 platform |
| `run-qemu-uefi.sh`, `run-qemu-windows.sh`, `test-qemu-windows.sh` | the plain QEMU bench: run and smoke test |
| [m1bench/](m1bench/), [qemu-watari/](qemu-watari/) | the M1-like bench and our QEMU patches |
| [m3a/](m3a/), [unoq/](unoq/) | host-side tools for the runs on the real M1; the Arduino UNO Q as host |
| [spi-kbd/](spi-kbd/) | how to build and rehearse the Windows keyboard driver in Windows PE |
| [usb-install/](usb-install/) | make, check and write the Setup stick |
| [autounattend/](autounattend/), `make-unattend-iso.sh` | unattended Windows install for the test VM |
| `check-*`, `test-*`, `test_*`, `fill-usb-ssdt.py` | checks of tables and firmware flavours |
| `token-usage.py` | cost counter shown in the main README |
| `install-hooks.sh`, `uninstall-watari.sh` | git hooks; remove what the project installed (dry run by default) |
