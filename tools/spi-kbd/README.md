# tools/spi-kbd

Host tools for the SPI keyboard subsystem (`docs/design/watari-spi-kbd/`). Build VM tools (`build-vm.sh`, `vm.py`,
`make-src-iso.sh`): see `BUILD-ENV.md`.

## make-setup-media.sh (K-14)

Puts the built `WatariSpiHid` package on a **copy** of the winram setup image; the original is only read. macOS built-ins only.

    tools/spi-kbd/make-setup-media.sh --driver <package dir> --out $WATARI_DATA/setup-media-<tag> [--image IMG] [--bcd FILE] [--force] [--dry-run]

On the copy: `\watari-drivers\WatariSpiHid\` (the package), `\watari-drivers\load.cmd` and `\autounattend.xml`, whose windowsPE
`RunSynchronous` searches C: to H: for `load.cmd`. `load.cmd` runs `drvload`, then opens a window "Watari: type here" that shows
`pnputil /enum-devices /deviceid ACPI\WBHI0001` and stays in front of the language page: the report and the typed keys are both
on screen. `--bcd` replaces `\efi\microsoft\boot\bcd` on the copy. The package must hold all four files, none empty; each is
compared after the copy. Test of the refusals: `tools/spi-kbd/test-setup-media.sh`.

**Driver package and testsigning BCD** (the build VM stops at a password prompt, so both are made in Windows PE): attach the
EWDK ISO, the source ISO of `drivers/windows/WatariSpiHid/stage.sh`, a FAT32 raw disk holding an empty `watari-out.tag` and a
copy of the image's BCD named `bcd`, boot a winram image, press Shift+F10 and run `<source drive>:\build-pe.cmd`. The package
is in `\pkg`, the edited store is `\bcd`, the log `\build.log` ends with `BUILD-RESULT: OK`. Shut down with `wpeutil shutdown`.

**Rehearsed** in QEMU virt (HVF), 2026-12-28: the answer file ran, `drvload` succeeded with testsigning on, and a stand-in
device (`devgen /add /bus ROOT /hardwareid "ACPI\WBHI0001"`) bound to the driver and ended in Code 10, status 0xC0000182: it has
no resources and no `_DSD`, so the driver refused before touching anything. **[verified: run of 2026-12-28]** Not covered: the
real SSDT, the M1 firmware path and the RAM disk as the carrier of the answer file **[hypothesis]**.
