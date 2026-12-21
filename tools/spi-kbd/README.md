# tools/spi-kbd

Host tools for the SPI keyboard subsystem (`docs/design/watari-spi-kbd/`). Build VM tools (`build-vm.sh`, `vm.py`,
`make-src-iso.sh`): see `BUILD-ENV.md`.

## make-setup-media.sh (K-14)

Prepares Windows PE / Setup media that loads `WatariSpiHid`. macOS built-ins only; nothing is installed or downloaded.

    tools/spi-kbd/make-setup-media.sh --driver <package dir> --out $WATARI_DATA/setup-media-n8 [--image IMG] [--bcd FILE] [--force] [--dry-run]

**Input:** a driver package folder with at least one `.sys`, `.inf` and `.cat` (built in the VM by K-13; the script fails
clearly if any is missing) and a winram image (default `$WATARI_DATA/winram/winram.img`, from `tools/m3a/build-winram-image.sh`).
The original image is only read.

**What it does:** (1) checks the inputs; (2) copies the image to `<out>/winram-spihid.img` (+ `.sha256`); (3) attaches the
copy and mounts its FAT32 partition; (4) puts the package into `\watari-drivers\WatariSpiHid\`; (5) writes
`\autounattend.xml` at the root of the copy: a `windowsPE` pass with `Microsoft-Windows-PnpCustomizationsWinPE`
`DriverPaths` (candidate drive letters C: to H:, because the RAM disk letter in WinPE is not known **[hypothesis]**);
the same text is in `<out>/WatariSpiHid-unattend-fragment.xml` for merging into `tools/autounattend/autounattend.xml`;
(6) copies the image's BCD stores to `<out>/bcd-from-image/`; (7) detaches, writes `dism-fallback.cmd` and `NEXT-STEPS.txt`.
Whether Setup reads `\autounattend.xml` from the RAM disk is also a **[hypothesis]** (S11 checks it).

**BCD `testsigning` (not doable on the Mac):** macOS has no BCD editor and none is installed. In the build VM, on a copy of
`bcd-from-image/bcd-efi`:

    bcdedit /store <path>\bcd-efi /set {default} testsigning on
    bcdedit /store <path>\bcd-efi /enum all

then back on the Mac: re-run with `--bcd <edited file> --force`; it replaces `\efi\microsoft\boot\bcd` on the copy.
This is the deviation from the winram design's unchanged BCD (Q-8 / R-10).

**DISM fallback (second option, inside the VM only):** if Setup does not load the driver from the answer file,
`dism-fallback.cmd <copy of boot.wim> <driver folder>` mounts index 1 (WinPE) and 2 (Setup), runs `dism /Add-Driver`,
and commits. Then put that `boot.wim` into a copy of the image. Never edit the original `boot.wim`.

**Output** goes under `$WATARI_DATA` only (the script refuses folders inside the repo); it contains Microsoft boot
files, never commit it. Removal: `tools/uninstall-watari.sh` (listed in `docs/INSTALLED.md`, N-8).

**Left for the bench (S10-S12) and the VM:** the real driver package, the BCD edit, the DISM run, and the check that
PE loads the driver; none is done by this script.
