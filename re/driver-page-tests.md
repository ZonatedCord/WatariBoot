<!-- SPDX-License-Identifier: MIT -->
# Driver page tests (2b, 2a, 2c): what makes Setup leave the "load driver" page

Date 2026-11-29, branch `marco/driver-page`. Question from `docs/sessions/2026-11-24-marco-02.md` step 2: is the driver page shown because `sources\install.wim` is missing? Shots are under `$WATARI_DATA/logs/winram/<TAG>/` (the run scripts write there; `$WATARI_DATA` = `/Volumes/Arthur Fonzarelli/WatariBoot-data`). One QEMU at a time, every disk snapshot=on or read-only, no downloads.

## Results

| Test | Question | Result | Page reached | Time |
|---|---|---|---|---|
| 2b | RAM image + dummy `install.wim` (8 MB random bytes), as NVMe: does the driver page go away? | **FAIL** (page stays) | "Installa il driver per visualizzare l'hardware" | page at <= 180 s, unchanged at 375 s |
| 2b-ii | same with a small valid WIM | **skipped**: no WIM tool on the Mac without a download | | |
| 2a | full ISO as USB CD: first page, does it pass where the RAM image stops? | **PASS** | language page, then keyboard, install option, product key, image list (Home / Pro), then the Windows 11 requirements page | language page at 122-182 s |
| 2c | RAM disk with the 2b copy: same? | attempt 1 **FAIL** (no progress), attempt 2 **same as 2b** | driver page, identical | attempt 2: page between 245 and 365 s |

## 2b: install.wim dummy [verified: 2b/shot-0004.png, 2b/shot-0007.png]
- Copy `winram/ref-2b.img` of `winram.img` (cmp equal), attached with hdiutil, device checked (`/dev/disk9`, image-path = the copy, Protocol Disk Image), ESP mounted, `sources/install.wim` = 8 MiB of `/dev/urandom`, `.fseventsd`/`.Spotlight-V100` removed, unmounted and detached. macOS left a `sources/._install.wim` AppleDouble file (4 KiB, harmless).
- `run-winram-ref.sh` with `IMG=ref-2b.img TAG=2b` (stock EDK2, NVMe, snapshot=on): shot 2 black, shot 3 "Attendere" with a spinner, shot 4 and shot 7 the driver page. On-screen text: "Installa il driver per visualizzare l'hardware ... Manca un driver multimediale necessario per il computer. Potrebbe essere un driver DVD, USB o disco rigido. Se si dispone di un'unità flash CD, DVD o USB con il driver, inserirlo ora." Buttons "Indietro" and "Installa" are both grey.
- So a file named `install.wim` is not enough. Either Setup validates it (it is not a WIM) or the page is not about `install.wim` at all [hypothesis]. The 2b-ii test (valid small WIM) is what would separate the two; it was not possible here.
- Note: this page is not the language page. The RAM image goes from "Attendere" straight to the driver page; from the ISO the first page is the language one (2a). Setup is therefore not getting as far as language selection from the RAM image [verified: 2a/shot-0004.png vs 2b/shot-0004.png].

## 2a: full ISO as a CD [verified: 2a/shot-0004.png, shot-0101..0108]
- New script `el2/boot/run-iso-ref.sh` (ISO as `usb-storage` CD on xhci, bootindex=0, readonly; empty 64 GB qcow2 as NVMe with snapshot=on; space key tapped for "press any key" during the first 90 s). Nothing was written, no disk page was reached, no install started.
- Sequence (keys sent through the monitor, Return unless noted): language page "Seleziona le impostazioni della lingua" (Italiano / Italiano) [shot-0004]; keyboard page [shot-0101]; "Seleziona l'opzione di installazione" with "Installa Windows 11" and a checkbox "Accetto che tutto venga eliminato" that must be ticked (Tab, Space) before "Avanti" enables [shot-0102, 0104]; "Codice Product Key" (link "Non ho un codice Product Key" chosen with Tab, Return) [shot-0105]; "Selezione immagine" with "Windows 11 Home" and "Windows 11 Pro" [shot-0107]; then "Questo PC non soddisfa attualmente i requisiti di sistema di Windows 11": "Il PC deve supportare TPM 2.0." and "Il PC deve supportare l'avvio protetto." [shot-0108]. Stopped there.
- The driver page never appeared: Setup finds the install files on the ISO and reads `install.wim` (image list). The requirements page is a plain-QEMU artifact (no TPM, no Secure Boot) and the M1 has neither either, so it will come up on the M1 too [hypothesis]; the usual bypass is `HKLM\SYSTEM\Setup\LabConfig` values `BypassTPMCheck` and `BypassSecureBootCheck`, set by `autounattend.xml` (`RunSynchronous` in the `windowsPE` pass) [hypothesis, not tried].

## 2c: the same image as RAM disk [verified: 2c2/shot-0004.png; 2c/shot-0014.png]
- `el2/boot/run-winram.sh` accepts `IMG=` (no sidecar needed for the copy); firmware `build-m1/WATARI_M1_EFI-bgr8.fd` exists. Not rebuilt.
- Attempt 1 (`TAG=2c`, defaults: SMP=8, trap, no extra layer args): stuck on the Windows boot logo from 123 s to 806 s, panel unchanged [2c/shot-0014.png]. Stopped by the timeout (900 s).
- Attempt 2 (`TAG=2c2`, `WEL2_ARGS="wel2.vgicipa=m1 wel2.vmpidr=m1"`, SMP=8, the t16d-1 setup of `docs/sessions/2026-11-15-ralph-01.md`): `CPU_ON OK 7 ... UP 01234567` and the same driver page with the empty driver list [2c2/shot-0004.png], shot at 365 s. So with the correct M1 vGIC/MPIDR args the RAM-disk path behaves exactly like NVMe: Setup runs, the page is the same, and the dummy `install.wim` does not change it.
- What this does not show: whether Windows enumerates the RAM disk as a disk (the page has an empty list, but so does the NVMe run) [hypothesis only].

## Next step to pass the driver page [hypothesis]
1. The ISO test proves Setup passes the page when the install media is the CD with a real `sources\install.wim` plus the rest of `sources\`. The RAM image has only `boot.wim` and (after 2b) a fake WIM, so the missing piece is a real install source Setup can find, not a storage driver.
2. A real `install.wim` (7 GiB) cannot live in the 4 GB RAM disk. A smaller real WIM is possible but needs a tool to build it (wimlib or DISM, none available without a download; backup first): export a single edition (Pro) with LZMS "solid" compression, still about 3-4 GB, too large for the M1's free RAM.
3. Cheaper bench test first (only macOS built-ins): attach the ISO as a second read-only USB CD together with the RAM image on the NVMe/RAM-disk path (QEMU, `run-winram-ref.sh` plus the `-drive ... media=cdrom` of `run-iso-ref.sh`). If the driver page disappears with the RAM-image boot.wim and the ISO as install source, the hypothesis "Setup lacks an install source" is confirmed, and the plan reduces to USB mass storage on the M1 (step 6 of the session plan).
4. Independently, add `autounattend.xml` with the LabConfig bypass to the image for the requirements page.

## Files
- `el2/boot/run-iso-ref.sh` (new).
- Image copy `$WATARI_DATA/winram/ref-2b.img` (+ cache `ref-2b.img.rd`, `.rd.pad1m` if created); scratch disk `$WATARI_DATA/run/driver-page/scratch.qcow2`. Not in the repository. Originals untouched.
