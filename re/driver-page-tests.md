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

## 2026-12-22: valid WIM, answer file, WIM inside boot.wim (branch `marco/day7-driverpage`, partial)

The bench was needed for another VM, so only one run was started and it was stopped early. **No hypothesis is decided.** `$WATARI_DATA/driverpage/` holds the work files.

| Test | Question | State |
|---|---|---|
| A1 | stub WIM (`tools/m3a/make-stub-wim.py`, 2038 bytes, one empty image) as `sources\install.wim` on the RAM image (`driverpage/ram-stubwim.img`, NVMe, `run-winram-ref.sh`) | **interrupted, repeat**. Provisional: driver page at 251 s [`logs/winram/d7a1/shot-0005.png`]. The stub has not been validated by DISM, so this says nothing yet about "a valid WIM" |
| A-control | extra disk `driverpage/ctl-bootwim-as-install.img` with a copy of `boot.wim` as `sources\install.wim` (run with `EXTRA_DISK=`) | image built, not run |
| B | answer file `tools/m3a/winpe-answer/autounattend.xml` (InstallFrom; no DiskConfiguration, no InstallTo) | written, not run |
| C / C+B | WIM (and answer file) inside `boot.wim` image 2: `tools/m3a/inject-boot-wim.py --in winram.img --payload driverpage/payload-c` (or `payload-cb`) `--out NEW.img` | written, **never run**: the injector is untested |
| D | does Windows PE see the NFIT RAM disk as a volume? Same injector with `--payload tools/m3a/winpe-diag`, then boot the result with `run-winram.sh` (`WEL2_ARGS="wel2.vgicipa=m1 wel2.vmpidr=m1"`) and read the screenshot; the diagnostic needs no keyboard | written, not run |

- The firmware side of D is in place: `WatariM1RamDiskDxe` registers a `gEfiVirtualDiskGuid` disk in Reserved memory, so `RamDiskDxe` publishes an NFIT and the NVDIMM SSDT [verified: driver source; `re/m3b-winram-bench.md` r14]. Whether Windows PE turns that into a volume is **unknown** [hypothesis]. If it does not, only files inside `boot.wim` (X:) are reachable on the M1, and test C is the only route.
- Suggested order when the bench is free: inject the diagnostic (D, decisive), A1 repeat, A-control, C, C+B. `dism /Get-ImageInfo` on the stub (in the diagnostic shell or added to `watari-diag.cmd`) would settle whether the stub is a valid WIM.
