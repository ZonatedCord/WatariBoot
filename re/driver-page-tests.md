<!-- SPDX-License-Identifier: MIT -->
# Driver page tests (2b, 2a, 2c): what makes Setup leave the "load driver" page

Date 2026-11-29, branch `marco/driver-page`. Question from `docs/sessions/2026-11-24-marco-02.md` step 2: is the driver page shown because `sources\install.wim` is missing? Shots are under `$WATARI_DATA/logs/winram/<TAG>/` (the run scripts write there; `$WATARI_DATA` = `/Volumes/Arthur Fonzarelli/WatariBoot-data`). One QEMU at a time, every disk snapshot=on or read-only, no downloads.

## Results

| Test | Question | Result | Page reached | Time |
|---|---|---|---|---|
| 2b | RAM image + dummy `install.wim` (8 MB random bytes, not a valid WIM), as NVMe via `run-winram-ref.sh` (plain QEMU, stock EDK2): does the driver page go away? | **FAIL** (page stays; whether a valid small WIM would change it is untested) | "Installa il driver per visualizzare l'hardware" | page at <= 180 s, unchanged at 375 s |
| 2b-ii | same with a small valid WIM | **skipped**: no WIM tool on the Mac without a download | | |
| 2a | full ISO as USB CD: first page, does it pass where the RAM image stops? | **PASS** | language page, then keyboard, install option, product key, image list (Home / Pro), then the Windows 11 requirements page | language page at 122-182 s |
| 2c | RAM disk with the 2b copy: same? | attempt 1 **FAIL** (no progress), attempt 2 **same as 2b** | driver page, identical | attempt 2: page appeared between about 125 and 245 s, still there at 365 s |

## 2b: install.wim dummy [verified: 2b/shot-0004.png, 2b/shot-0007.png]
- Copy `winram/ref-2b.img` of `winram.img` (cmp equal), attached with hdiutil, device checked (`/dev/disk9`, image-path = the copy, Protocol Disk Image), ESP mounted, `sources/install.wim` = 8 MiB of `/dev/urandom`, `.fseventsd`/`.Spotlight-V100` removed, unmounted and detached. macOS left a `sources/._install.wim` AppleDouble file (4 KiB, harmless).
- `run-winram-ref.sh` with `IMG=ref-2b.img TAG=2b` (stock EDK2, NVMe, snapshot=on): shot 2 black, shot 3 "Attendere" with a spinner, shot 4 and shot 7 the driver page. On-screen text: "Installa il driver per visualizzare l'hardware ... Manca un driver multimediale necessario per il computer. Potrebbe essere un driver DVD, USB o disco rigido. Se si dispone di un'unità flash CD, DVD o USB con il driver, inserirlo ora." Buttons "Indietro" and "Installa" are both grey.
- So a non-WIM file named `install.wim` (8 MB of random bytes) does not change the page; whether a valid small WIM would is untested (2b-ii skipped). Either Setup validates the file (it is not a WIM) or the page is not about `install.wim` at all [hypothesis]. The 2b-ii test (valid small WIM) is what would separate the two; it was not possible here.
- Note: this page is not the language page. The RAM image goes from "Attendere" straight to the driver page; from the ISO the first page is the language one (2a). Setup is therefore not getting as far as language selection from the RAM image [verified: 2a/shot-0004.png vs 2b/shot-0004.png].

## 2a: full ISO as a CD [verified: 2a/shot-0004.png, shot-0101..0108]
- New script `el2/boot/run-iso-ref.sh` (ISO as `usb-storage` CD on xhci, bootindex=0, readonly; empty 64 GB qcow2 as NVMe with snapshot=on; space key tapped for "press any key" during the first 90 s). Nothing was written, no disk page was reached, no install started.
- Sequence (keys sent through the monitor, Return unless noted): language page "Seleziona le impostazioni della lingua" (Italiano / Italiano) [shot-0004]; keyboard page [shot-0101]; "Seleziona l'opzione di installazione" with "Installa Windows 11" and a checkbox "Accetto che tutto venga eliminato" that must be ticked (Tab, Space) before "Avanti" enables [shot-0102, 0104]; "Codice Product Key" (link "Non ho un codice Product Key" chosen with Tab, Return) [shot-0105]; "Selezione immagine" with "Windows 11 Home" and "Windows 11 Pro" [shot-0107]; then "Questo PC non soddisfa attualmente i requisiti di sistema di Windows 11": "Il PC deve supportare TPM 2.0." and "Il PC deve supportare l'avvio protetto." [shot-0108]. Stopped there.
- The driver page never appeared: Setup finds the install files on the ISO and reads `install.wim` (image list) [verified: 2a/shot-0107.png]. The requirements page is a plain-QEMU artifact (no TPM, no Secure Boot) and the M1 has neither either, so it will come up on the M1 too [hypothesis]; the usual bypass is `HKLM\SYSTEM\Setup\LabConfig` values `BypassTPMCheck` and `BypassSecureBootCheck`, set by `autounattend.xml` (`RunSynchronous` in the `windowsPE` pass) [hypothesis, not tried].

## 2c: the same image as RAM disk [verified: 2c2/shot-0004.png; 2c/shot-0014.png]
- 2c uses `el2/boot/run-winram.sh` (the M1-shaped bench with the Watari EL2 layer, unlike 2b's plain QEMU) and needs `WEL2_ARGS="wel2.vgicipa=m1 wel2.vmpidr=m1"` to work. It accepts `IMG=` (no sidecar needed for the copy); firmware `build-m1/WATARI_M1_EFI-bgr8.fd` exists. Not rebuilt.
- Attempt 1 (`TAG=2c`, defaults: SMP=8, trap, no extra layer args): stuck on the Windows boot logo from 123 s to 806 s, panel unchanged [2c/shot-0014.png]. Stopped by the timeout (900 s).
- Attempt 2 (`TAG=2c2`, `WEL2_ARGS="wel2.vgicipa=m1 wel2.vmpidr=m1"`, SMP=8, the t16d-1 setup of `docs/sessions/2026-11-15-ralph-01.md`): `CPU_ON OK 7 ... UP 01234567` and the same driver page with the empty driver list [2c2/shot-0004.png], shot at 365 s. So with the correct M1 vGIC/MPIDR args the RAM-disk path behaves exactly like NVMe: Setup runs, the page is the same, and the dummy `install.wim` does not change it.
- What this does not show: whether Windows enumerates the RAM disk as a disk (the page has an empty list, but so does the NVMe run) [hypothesis only].

## Next step to pass the driver page [hypothesis]
1. The ISO test proves Setup passes the page when the install media is the CD with a real `sources\install.wim` plus the rest of `sources\`. The RAM image has only `boot.wim` and (after 2b) a fake WIM, so the likely missing piece is a real install source Setup can find, not a storage driver [hypothesis; T1 below supports it].
2. A real `install.wim` (7 GiB) cannot live in the 4 GB RAM disk. A smaller real WIM is possible but needs a tool to build it (wimlib or DISM, none available without a download; backup first): export a single edition (Pro) with LZMS "solid" compression, still about 3-4 GB, too large for the M1's free RAM.
3. Cheaper bench test first (only macOS built-ins): attach the ISO as a second read-only USB CD together with the RAM image on the NVMe/RAM-disk path (QEMU, `run-winram-ref.sh` plus the `-drive ... media=cdrom` of `run-iso-ref.sh`). If the driver page disappears with the RAM-image boot.wim and the ISO as install source, the hypothesis "Setup lacks an install source" is confirmed, and the plan reduces to USB mass storage on the M1 (step 6 of the session plan).
4. Independently, add `autounattend.xml` with the LabConfig bypass to the image for the requirements page.

## Files
- `el2/boot/run-iso-ref.sh` (new).
- Image copy `$WATARI_DATA/winram/ref-2b.img` (+ cache `ref-2b.img.rd`, `.rd.pad1m` if created); scratch disk `$WATARI_DATA/run/driver-page/scratch.qcow2`. Not in the repository. Originals untouched.

## T1/T2: ISO as install source next to the RAM image (2026-11-29, branch `marco/driver-page2`)
Both runs use `el2/boot/run-winram-ref.sh` (plain QEMU TCG, stock EDK2, original `winram.img` as NVMe with `snapshot=on`, `bootindex=0`), now with two env options: `EXTRA_CD=<iso>` (read-only USB CD on xhci, no bootindex) and `EXTRA_DISK=<file>` (read-only removable USB mass-storage disk, no bootindex). The ISO is only ever attached read-only; no disk page was reached, nothing installed. Shots under `$WATARI_DATA/logs/winram/<TAG>/`.

| Test | Extra device | Result | Page reached | Time |
|---|---|---|---|---|
| T1 | ISO as USB CD | **PASS**: the driver page does not appear | "Seleziona le impostazioni della lingua" (Italiano / Italiano, "Avanti" enabled) [verified: t1/shot-0004.png, unchanged in t1/shot-0007.png] | shot 4, about 180 s |
| T2 | ISO as USB mass-storage disk (removable) | **FAIL** | "Installa il driver per visualizzare l'hardware" [verified: t2/shot-0004.png, t2/shot-0006.png, identical] | shot 4, about 180 s, unchanged to 300+ s |

- Boot medium, both runs [verified: t1/serial.log, t2/serial.log]: the only boot option listed is `Boot0002: UEFI QEMU NVMe Ctrl watari0 1`; `[Bds]Booting UEFI QEMU NVMe Ctrl watari0 1`; bootmgr then opens `\EFI\BOOT\BOOTAA64.EFI`, `sources\boot.wim`, `boot.sdi` from that NVMe. WinPE came from the image, not the ISO.
- T1 confirms the hypothesis: with the same boot.wim-only image, adding the ISO as a CD that Windows can read as an install source makes Setup skip the driver page and reach the language page [verified: t1/shot-0004.png vs t2/shot-0004.png]. The driver page is therefore "no install source found", not a missing storage driver [hypothesis, strongly supported]. Which exact file Setup needed on the CD (`sources\install.wim`, `sources\boot.wim`, or other) was not isolated.
- T2: Windows did not use a raw ISO 9660 image presented as a USB disk as an install source (UDF/ISO 9660 are mounted by the CD-ROM driver only; a mass-storage disk needs a partition table with NTFS/FAT/exFAT) [hypothesis for the reason; the outcome is verified]. Stopped as instructed: no FAT/NTFS stick image was built (no tools). For the M1 a USB stick must carry a FAT32/NTFS volume with `sources\install.wim` (FAT32 needs the WIM split in <4 GiB `.swm` files) [hypothesis, untested].
- Next: a USB stick image (FAT/NTFS with the ISO contents) as `EXTRA_DISK` is the real M1-shaped test; needs a tool to build it (backup first).

## 2026-12-22: PASS, the driver page is gone (branch `marco/day7-driverpage`)

**Cause.** Windows Setup recognises install media by `sources\SetupHost.exe`: it looks on each drive for a file matching the one it runs from `X:\Sources`. Setup's own log on the failing image says `Module to hash is [X:\Sources\SetupHost.exe]`, `Drive [C] did not contain [C:\Sources\SetupHost.exe] at expected location`, `Unable to find media` [verified: `$WATARI_DATA/driverpage/d7i1-bt-setupact.log`]. A valid `install.wim` alone does not help.

**Fix.** `tools/m3a/build-winram-image.sh --setup-media` (off by default): GPT partition type *Microsoft basic data* instead of EFI System, `sources\SetupHost.exe` copied from the ISO, and a 2038-byte stub `sources\install.wim` written by `tools/m3a/make-stub-wim.py`. Nothing can be installed from this image.

Shots under `$WATARI_DATA/logs/winram/<TAG>/`. Times are host time, QEMU TCG.

| TAG | Image / bench | Result | Time |
|---|---|---|---|
| d7a1 | stub `install.wim`, ESP type, NVMe | stopped early (bench taken by another VM); driver page at 251 s | - |
| d7e1b | stub `install.wim`, **basic data** type, NVMe | driver page (`shot-0005.png`) | 251 s |
| d7i1 | same, Shift+F10 console | volume mounted as `C:`; `dism /Get-ImageInfo` reads the stub ("Windows 11 Pro", index 1); Setup log as above | - |
| d7f1 | plus `sources\SetupHost.exe`, NVMe | **PASS**: language page (`shot-0006.png`) | <= 317 s |
| d7m2 | the d7f1 image as **RAM disk**, M1-shaped bench, 8 cores (`UP 01234567`), RAM at 0x40000000, `RDPAD=1` | **PASS**: language page (`shot-0006-as8.png`) | <= 463 s |
| d7m3 | image built by `--setup-media`, RAM disk, **RAM at 0x8_0000_0000** (patched QEMU), 8 cores | **PASS**: language page (`shot-0006-as8.png`) | <= 460 s |

- **D answered:** Windows PE does see the NFIT RAM disk of `WatariM1RamDiskDxe` as a volume, since Setup finds its media there [verified on the bench: d7m2, d7m3; on the M1: hypothesis].
- Hypothesis A (a valid WIM): refuted as sufficient. C (WIM inside `boot.wim`): not needed, not run. The extra-disk control was not run.
- **ESP type:** a first DISM injection run could not find the volume on an ESP-typed image, which is consistent with Windows giving an ESP no drive letter [hypothesis]. Whether `SetupHost.exe` on an ESP-typed image would still fail, and whether the stub `install.wim` is needed next to `SetupHost.exe`, were not isolated.
- The DISM injector (`tools/m3a/inject-boot-wim.py`) failed its only run and has not run since the fixes it needs: it must assign a letter to the partition, and Windows PE on this VM has no COM1, so its success marker never arrives. It is **not** part of the result and was removed.
- The language page has its default button (`Avanti`) focused: going on needs one key press, or an answer file.
- **B, answer file** (`tools/m3a/winpe-answer/autounattend.xml`, `@INSTALLWIM@` = `C:\\sources\\install.wim`, at the root of a copy of the `--setup-media` image; NVMe only, not tried on the RAM disk): it is picked up with no input. With an empty `<ProductKey>` element Setup stops at "cannot validate the product key" [verified: `d7b1/shot-0007.png`]. Without the element it skips the language and keyboard pages and stops at **"Codice Product Key"**, which needs input (the link "Non ho un codice Product Key", or a key) [verified: `d7b2/shot-0008.png`]. The committed file is the second form. It is not part of the built image.
- **Image:** `$WATARI_DATA/driverpage/winram-setup-media.img`, 748683264 bytes (714 MiB; 715 MiB as padded RAM-disk range, under the 896 MiB cap), sha256 `ba017bfd033cbe5f77d24e244386be08badc4e3ee93307b703f7afedfc448a10`. It is 1 MiB larger than `winram.img`, so the padded range is `0x2cb00000` (was `0x2ca00000`). The loader's dry run has not been run with it.
- **Unknown for the M1:** everything above is QEMU. Not tried: this image on the hardware, and any input device.
