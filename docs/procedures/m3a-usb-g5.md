<!-- SPDX-License-Identifier: MIT -->
# G5 day: Windows writes to, and boots from, a USB disk on the M1 (G5a write proof, G5b first boot)

Status: **prepared, NOT runnable yet, never run on hardware.** Written for task **U-43** of `docs/design/watari-usb/G5-TASKS.md`. Almost every on-device step below is **blocked** (section 1). Nothing in this text approves a step: each step needs **Marco's written yes of the day, Marco present, and a backup** (G5-TASKS section B).
Facts are tagged **[verified: source]** or **[hypothesis]**. A bench result is "bench-consistent", never "works on the M1". Repository text is English; **talk to Marco in Italian.**

Sources: `docs/design/watari-usb/G5-ARCHITECTURE.md` (4.1 guard, 4.2 tag, 4.3 write rules, 2.7 boot path), `G5-PRD.md` (gates G5a-G5d), `G5-RISKS.md`, `G5-TEST-STRATEGY.md` (section 4), `G5-TASKS.md` (section B), `tools/usb-install/README.md`, `tools/m3a/README.md` (section "`--gate G5` and `--repeat N`"), `docs/procedures/m3a-day6.md` (sections 0, 0b, 4b, 5, 6, whose structure this follows).

## What this procedure covers, and what it never does
- **G5a:** the firmware (a test driver, no Windows) writes a seeded pattern into the scratch partition of a tagged stick; the stick is read on a Mac and the SHA-256 must be equal (three runs). First write to a disk and first measurement of the write-direction DMA coherency [verified: G5-PRD gate table, G5-RISKS 5].
- **G5b:** Windows, applied to the disk on the bench beforehand, boots from the USB disk, restarts once, is pushed again.
- **Not here:** G5c (apply from WinPE on the M1) and G5d (persistent use) have no step list; each needs a new decision [verified: G5-PRD].
- **Never, on this day or by any agent:** touch the internal NVMe, macOS or recovery; attach the data disk "Arthur Fonzarelli" (Q5-2 pending: the stricter rule stands, section 2 rule 3); attach a disk with data, with a Time Machine volume or with any APFS volume; write, erase, format, partition or blank any disk; run `write-image.py` with `--write`; download or install anything. **No runnable write, erase, format, `dd`, `diskutil eraseDisk`, partitioning or `write-image.py --write` command appears in this file.** Those are described in prose with `<target>` placeholders; **Marco types them himself** after reading the dry run (section 5).

## 1. What is not built yet (steps marked "blocked until ...")
| Needed | State | Blocks |
|---|---|---|
| Layer gate `wel2.usb.gate=G5` (U-35) | the loader passes it and the test layer accepts it (merged 2026-12-21 after the QEMU matrix: 47/47 in both configurations) [verified: `tools/m3a/README.md`, `docs/design/watari-usb/DESIGN-STATUS.md` U-35] | done |
| **A bundle with the G5-capable layer** | the bundler switches the chain layer to the test build (marker `WEL2-USB-G3-TEST-BUILD`) for a `--usbg3` firmware **and**, since issue 114, for a `--usbboot` firmware bundled with `WATARI_M1_USBBOOT_OK=1`; production firmware keeps the production layer [verified: `tools/m3a/build-m1-payload.sh`, `tools/m3a/test_fallback_guard.sh` section 3d] | step 6 on; **fixed (issue 114)** |
| Boot-source policy (U-34), USB stack in the `--usbboot` build | **done** (policy U-34; stack U-33b, 2026-12-21): the build carries `NonDiscoverablePciDeviceDxe`, `XhciDxe`, `UsbBusDxe` besides the guard, the guarded mass-storage driver and the SSDT driver; never `WatariUsbRoReadDxe` or the stock `UsbMassStorageDxe` [verified: `tools/check-m1-usbboot.sh`, `tools/test-usbboot-flavour.sh`] | done |
| DART bypass + DWC3 host init + xHCI registration in the `--usbboot` build (`WatariDartDxe`, G5-FR-7, task U-1) | **written** (2026-12-22): in `--usbboot` only; the firmware finds and uses the modelled xHCI on bench B (U-39), where the DART is already in bypass, so the DART step itself is not exercised; never run on hardware | G5a, G5b |
| Write-test driver and coherency probe (U-38) | **done, bench only** (QEMU bench B `g5-write-*`: no caches, our DWC3 model, so "bench-consistent" only) [verified: `tools/m1bench/run-usb-g5.sh`]; never run on hardware | G5a waits for Marco's go |
| Bench B guard cases (U-39), SSDT consuming the approval (U-40), interrupt rate (U-41) | U-39 and U-40 **done** (bench and host tests only); U-41: see `el2/boot/README.md` | G5b |
| Windows image: bench run for the boot-start set (U-30) and `make-image.sh` (U-31) | `tools/usb-install/make-image.sh` present; on bench A the image reaches the desktop over `usb-storage` and stops with 0x7B over `usb-uas` (F-52, cause not settled) | G5b disk |
| Prerequisites on hardware: G2, G3 (read-only, U-44), G4 with the `--usbboot` firmware | none has run on the M1; `_CCA`, `_CID` and the DMA type must be decided first (U-50) | the whole day |
| Q5-2 (Apple partitions), Q5-4 (`ERROR` watch, U-42), Q5-7 (bypass scope covers G5a/G5b), Q5-10 (G5a before G4) | open [verified: G5-PRD, G5-TASKS] | Marco's answers are part of the go |

What **can** be done today, with no device: sections 3 and 4 (build the scratch image on a file, check it, read the dry-run output on the bundle).

**Since issue 125** (bench only, see `docs/adr/draft-usb-boot-init-order.md`):
- The `--usbboot` firmware initialises the DWC3 in the U-Boot order (F-56). The loader's plan prints `USB init order: u-boot ...` and the firmware `USB: g5 init order=u-boot`; anything else is not this firmware. `WATARI_M1_USB_ORDER=g2` builds the old order, for a comparison only.
- On Marco's M1 the m1n1 proxy was on controller 0 on 2026-12-27, so the disk goes on controller 1: `--usb-ctl 1`. Check it again with G1 on the day. The SSDT follows the controller (`ctl 1`, base 0x502280000, GSIV 889).
- **Before Windows uses the stick**, record the coherency line with a patterned stick (known content written on a Mac, read back by the firmware and compared with it). The test build says `_CCA=1`, and neither Asahi's device tree nor the 2026-12-27 hashes prove coherent DMA (`docs/adr/draft-usb-boot-init-order.md`).

## 2. Rules for the whole day
1. **Backup first (absolute, `CLAUDE.md`).** Time Machine finished today, confirmed by Marco in chat, before any step. Nothing is downloaded or installed on any Mac. Ask: *"Marco, conferma che il backup Time Machine di oggi e' completato e verificato. Senza il tuo si', non parte niente."*
2. **Marco's written go of the day** naming G5a or G5b, and **a separate go for each jump and each disk write.** A go from another day does not carry over. Marco is present at every step.
3. **Which disks.** The M1 gets exactly **one** USB disk, attached **before** boot and never unplugged while the machine runs, **with one sole exception: G5b step 3** (unplug and replug after the held restart, before the re-push, only with Marco's go) [verified: G5-PRD standing rules]. It is a **disposable** stick or SSD, never the data disk "Arthur Fonzarelli", never a Time Machine or APFS disk (R5-1, R5-2). Windows may write to it, and an unclean stop may damage NTFS (R5-14): treat the whole disk as lost every time.
4. **One change per power cycle.** After any hang, reset or `FATAL`: photograph, power off (hold about 10 s), boot macOS once, then repeat the read-only G1 of the controller (`m3a-day6.md` step 2) before anything else. **No retry of a failed step the same day.**
5. **BOT-only device first** (a stick or an enclosure that does not use UAS) to remove one variable [verified: G5-ARCHITECTURE 2.4]. A low-power device or a self-powered SSD: no current is negotiated by us [hypothesis].
6. Photos and videos: the rules of `m3a-day6.md` section 0b apply unchanged (one folder on the host, name with the time, list and hash before any power-off). Step names: `g5a`, `g5b`.
7. No RAM post-mortem (`m1-dram-not-retained`): the evidence is the screen, the stopwatch video and the UART if present.

## 3. Build (Marco's Mac, before the day) -- U-34 (USB stack in the usbboot flavour) is done; blocked until the DART/DWC3/xHCI registration module (U-1) is in
```sh
source tools/env.sh
tools/build-edk2-m1.sh --usbboot          # --usbboot: no other test flag, no --bench, no --ramdisk; writes ...-usbboot.fd with usbboot=1 in its manifest
WATARI_M1_EFI="$WATARI_DATA/build-m1/WATARI_M1_EFI-usbboot.fd" WATARI_M1_USBBOOT_OK=1 \
  tools/m3a/build-m1-payload.sh "$WATARI_DATA/m3a-payload-g5"
( cd "$WATARI_DATA/m3a-payload-g5/bundle" && shasum -a 256 -c SHA256SUMS )
grep -E '^(usbboot|commit|dirty)=' "$WATARI_DATA/m3a-payload-g5/bundle/WATARI_M1_EFI.fd.build.txt"   # usbboot=1, dirty=0
```
- `--usbboot` and the bundler guard `WATARI_M1_USBBOOT_OK=1` [verified: `tools/build-edk2-m1.sh` usage line, `tools/m3a/build-m1-payload.sh` line 152]. Without the variable the bundler refuses a `usbboot=1` firmware on purpose. The exact firmware file name (a build tag adds a suffix) is **[check]** on the day.
- Bundle folder name `m3a-payload-g5` is this procedure's choice [hypothesis]; **never mix firmwares between bundles**. Record the firmware and `SHA256SUMS` hashes in the diary (`m3a-day6.md` section 0.4 style).
- Do not build or download on the day.

## 4. The scratch image (file only, no device) -- can be done today
```sh
python3 -I tools/usb-install/make-scratch-image.py --full --out "$WATARI_DATA/usb-g5/scratch.img"
python3 -I tools/usb-install/make-scratch-image.py --check "$WATARI_DATA/usb-g5/scratch.img"
```
- `--full` is the real-stick size (1603 MiB: data 63 MiB, tag 1 MiB, scratch 1536 MiB, sparse); `--out` refuses `/dev/*` paths and existing files; `--seed` defaults to `0x57415241` [verified: `make-scratch-image.py --help` and source]. Create the folder `usb-g5` by hand first; the tool does not.
- `--check` prints the verdict and exits 0 **only** for `DiskApproved` (it classifies with `wtag.py`; `wtag.py` has no command line of its own). Expected output: `DiskApproved (ok)` [verified: run on a 16 MiB scratch file, 2026-12-21].
- Run it twice into two files and compare `shasum -a 256`: the output is deterministic [verified: test `test_make_scratch_image.py`; hash equality **[check]** with `--full`].
- Note: this image has the data partition first (from LBA 2048), then the tag, then the scratch partition [verified: G5-ARCHITECTURE 4.2]. Its hash is not comparable with the bench stick of `tools/m1bench/usb-g3-stick.py`.
- The Windows disk image of G5b comes from `make-image.sh` (U-31): **blocked until U-30 and U-31**. It must also satisfy `--check` before it is written.

## 5. Writing the stick (Marco only, at his own keyboard, on the writing Mac)
**This is the step with the most dangerous failure** (R5-1: the wrong disk). Claude and every other agent never run it. Marco's Mac also holds the Time Machine disk and, normally, "Arthur Fonzarelli".

Preconditions, all true:
- The image is a copy on the **internal storage of the writing Mac**, and Arthur is **ejected** (images are built on Arthur; with Arthur attached the tool refuses "several external disks" anyway) [verified: G5-ARCHITECTURE 4.3, `write-image.py` rule `several-external`]. The copy is deleted afterwards and never enters the repository.
- **Exactly one external disk is attached: the target.** Unplug everything else, the Time Machine disk included.
- The target is **blank** or already carries a valid Watari tag (a stick written by this procedure before). Any other non-blank disk is refused **with no override**, whatever it holds. **Blanking a disk is Marco's own manual act outside this tool; no command for it is given here.** Remember that "blank" means only the first and last MiB were found zero: data further on may be recoverable and will be destroyed [verified: `BLANK_WARNING` in `write-image.py`].
- All volumes of the target are **unmounted by hand** (the tool refuses a mounted volume and never unmounts) [verified: `write-image.py` rule `mounted`]. Marco unmounts the whole target disk himself with `diskutil unmountDisk` on the target, typed after reading the next step; the disk number is not written in any runnable block.

**Step 5.1: identify the disk by eye (read-only commands).**
```sh
diskutil list external physical
diskutil info /dev/disk<N>
```
Replace `<N>` by hand, and **look again at every replug** (numbers change). Read the `info` output and write down, on paper: the media name (model), the size **in bytes**, the protocol (USB), "Internal: No", "Whole: Yes", the block size (512 bytes), the mount state. The tool decides these from `diskutil info -plist` keys (`WholeDisk`, `Internal`, `BusProtocol`, `DeviceBlockSize`, `TotalSize`, `MediaName`, `VirtualOrPhysical`), but **those key names are [hypothesis]: written from memory, never run against a real disk** [verified: comment in `write-image.py`]. So the operator's reading is the primary check: if any field is not what the paper note says, or the size is not a plausible size for the stick (about 2 GB for the scratch stick, never hundreds of GB), **stop**.

**Step 5.2: dry run (read-only).**
```sh
# DRY RUN ONLY: never add --write here
python3 -I tools/usb-install/write-image.py "$WATARI_DATA/usb-g5/scratch.img" /dev/rdisk<N>
```
(The path form is `/dev/diskN` or `/dev/rdiskN`; the tool reads through the `rdisk` node. Reading a raw device may need `sudo` [hypothesis]; the tool is still a dry run.) Without `--write` it only reads the target and prints, in this order [verified: `write-image.py`]:
`target accepted: blank (...)` or `target accepted: tagged (valid Watari tag)`, then `plan: N regions, M bytes to write, backup GPT at the last LBA of the target`, then `DRY RUN: nothing was written.` Exit 0. Anything else (`REFUSED [rule] ...`, exit 1) is the answer: **do not look for a way around it** (a refusal for `apple`, `foreign`, `untagged`, `internal`, `mounted`, `several-external`, `block-size`, `boot-disk` is final).

**Compare, by eye, before any write:** (a) `target accepted` says what you expect (a new stick: `blank`; a stick of a previous run: `tagged`); (b) `M bytes to write` is of the order of the image size, not of the disk size; (c) the target's identifier and size are the ones on the paper note. The dry run does not print the model or the byte size: they appear only in the confirmation prompt of the real run (next).

**Step 5.3: the real write (Marco types it, never pasted, never by an agent).** It is the same command as 5.2 with `--write` added. The tool then prints `TARGET <id> (device), <size> bytes, model: <name>`, the image size, the warning (blank) or the tag note, and asks you to type exactly `<size in bytes> <model>`. **Before typing, compare that TARGET line with the paper note from `diskutil info`: size in bytes and model must be identical.** If anything differs, press Return on an empty line (the mismatch refuses, nothing is written) and stop. It needs an interactive terminal, looks at the target again after the confirmation and refuses if it changed, writes through a byte allow-list, reads back by hash and re-classifies; success ends with `done: written, read back, hashes equal, target classifies as DiskApproved` [verified: `write-image.py`]. Exit 1 with `FAILED [verify]`: the stick is not trusted; rewrite it only after Marco looks.

**Step 5.4 (G5a only): snapshot, BEFORE the stick leaves this Mac and before it ever touches the M1.** It only reads: the node is opened `O_RDONLY`. `<N>` is replaced by hand after looking at `diskutil info` again. Reading a raw device may need `sudo` [hypothesis]. It reads the whole stick (minutes). Every run of G5a needs its own snapshot file (`run1`, `run2`, `run3`), and nothing may write to the stick between it and the check of 6.3: choose Ignore, never Initialize.
```sh
python3 -I tools/usb-install/verify-write-test.py snapshot /dev/rdisk<N> --device-read-only --out "$WATARI_DATA/usb-g5/g5a-run1-snapshot.json"
```
**Step 5.5: eject** the target (`diskutil eject` on the target, by hand), delete the image copy from the writing Mac, plug the stick into the M1's dock/port **before** the boot. If macOS on the M1 says the disk is not readable at that boot, choose **Ignore**, never Initialize [as `m3a-day6.md` 4b].

## 6. G5a: write proof on the tagged scratch stick -- built and bench-checked (U-38); **every step on the M1 waits for Marco's go of the day**
Prerequisites: G2, G3 and G4 passed on the M1 on earlier days with Marco's yes, the DMA type and `_CCA`/`_CID` decided (U-50); Q5-7 and Q5-10 answered (**if Marco answers Q5-10 that G5a comes before G4, the prerequisites change: G4 drops out of this list and G5a runs right after G3; record his answer**); sections 2 to 5 done; a **fresh power cycle** (power off, macOS once, m1n1 again).

**What the G5a firmware does.** It is the `--usbboot --usbwrite` TEST build (not the plain `--usbboot` one, which does not contain the write test and is used for G4 and G5b). After the guard approves the disk it writes a seeded pattern into the first 1 GiB of the one `WATARI-SCRATCH` partition (first half written back to memory before the write, second half with no cache maintenance: the write-direction coherency probe). The seed is new at every run (counter and disk GUID, for uniqueness only) and is on the screen; the region is read first and a sector already holding this run's pattern refuses the run. After the write it reads the region back, prints length, seed, both SHA-256 and PASS/FAIL, and **halts. It never boots an operating system.** **What the probe can show:** with the noncoherent DMA type EDK2 writes the source buffer back itself and invalidates the read buffer [verified: `NonDiscoverablePciDeviceIo.c`, `NonCoherentPciIoMap`/`Unmap`], so "dirty" equals "clean" and stale reads are masked; with the coherent type **a PASS does not prove coherency** (the lines may have been evicted before the DMA): only a FAIL is conclusive.

**6.1 Build and bundle (Marco's Mac, before the day; a folder of its own, never mixed with the G5b bundle):**
```sh
source tools/env.sh
WATARI_M1_USB_CID=<PNP0D10|PNP0D15> WATARI_M1_USB_CCA=<0|1> tools/build-edk2-m1.sh --usbboot --usbwrite   # values: Marco's decision (U-50); size 1024 MiB is the default; the pattern seed is chosen by the firmware at every run
WATARI_M1_EFI="$WATARI_DATA/build-m1/WATARI_M1_EFI-usbboot-usbwrite.fd" WATARI_M1_USBBOOT_OK=1 WATARI_M1_USBWRITE_OK=1 \
  tools/m3a/build-m1-payload.sh "$WATARI_DATA/m3a-payload-g5a"
grep -E '^(usbboot|usbwrite|usbwrite_mib|commit|dirty)=' "$WATARI_DATA/m3a-payload-g5a/bundle/WATARI_M1_EFI.fd.build.txt"   # usbboot=1, usbwrite=1, dirty=0
```
**6.2 On the M1 (waits for Marco's go; the snapshot of step 5.4 is already taken).**

**Copy the bundle to the host first:** `bundle/` of `$WATARI_DATA/m3a-payload-g5a` goes (AirDrop or stick) to `$HOSTDIR/work/m3a-payload-g5a` (as `m3a-day6.md` section 0.4), then `shasum -a 256 -c SHA256SUMS` again there.

Read-only preparation on the host (the dry run sends nothing; the D0 preview reads PMGR power state read-only over the proxy and is covered by Marco's go of the day):
```sh
cd "$HOSTDIR/work/m3a-payload-g5a"
grep -E '^(usbboot|usbwrite|commit|dirty|fd_sha256)=' WATARI_M1_EFI.fd.build.txt      # usbboot=1, usbwrite=1, dirty=0
shasum -a 256 -c SHA256SUMS
python3 watari-load.py --rung D2 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G5 --usb-ctl 1 --allow-usb-write --dry-run --args wel2.hold=1 | grep -E 'boot arguments|USB power'
python3 watari-load.py --rung D0 --edk2 WATARI_M1_EFI.fd --fb band --usb dma --gate G5 --usb-ctl 1 --allow-usb-write --args wel2.hold=1 --m1n1 "$HOSTDIR/work/m1n1-main"      # preview, never jumps
```
- `--usb dma --gate G5` needs a bundle whose layer is the test build **and** a firmware manifest with exactly one line `usbboot=1`; otherwise the loader exits 2 before anything is sent [verified: `tools/m3a/README.md`]. `--usb-ctl` is **1** on Marco's M1: the proxy was on controller 0 on 2026-12-27. The loader requires the option and refuses the controller that carries the proxy when m1n1 can tell it (`iodev_whoami`, never run on the M1). **G1 check of the day, before D2:** run the G1 table with the disk and the proxy cable plugged in and confirm that the disk is on controller 1 and the proxy on controller 0; if it is the other way round, move a cable rather than change the number, then repeat G1. Never decide from the loader's PASS (as G1b). Never type a `wel2.usb*` token by hand (refused).
- A `usbwrite=1` firmware is refused without `--allow-usb-write`, and that flag is refused with any other firmware, any other gate, or `--repeat` [verified: `tools/m3a/test_usb_load.py`].
- Dry run expected: `boot arguments: "... wel2.usb=dma wel2.usb.gate=G5 wel2.usb.ctl=1 wel2.usb.powered=0x7 wel2.hold=1"` [verified in form: README; exact line **[check]** at run]. D0 reads the PMGR power state of the blocks and exits 2 before sending anything if one is not ACTIVE.
- **The jump (`--rung D2 ... --go`, the same options plus `--go` and `--m1n1`) is not shown as a block**: with the G5 firmware it can write to a disk. Marco gives a "go" for the jump in chat, on a stopwatch video, and types it himself, once. `--repeat N` is **not** used in G5a.

What the screen must show, in order (lines as on the bench [verified: bench B `g5-write-*`; the panel rendering on the M1 is **[hypothesis]**]): `USB: dart verdict=...` (`can-set-bypass` or `already-bypass`), `USBWT: write-test firmware, no operating system is booted`, `USB: disk approved` (any other verdict, or `USB: disk REFUSED (<reason>)` followed by `USBWT: REFUSED`, is a stop: nothing was written), `USBWT: scratch lba <a>..<b>, writing 1073741824 bytes (2097152 sectors) seed 0x<this run>`, the `precheck n/total` lines before it, the two variants, `USBWT: write n/total` and `read n/total` progress, `length`, `expected sha256`, `read     sha256`, `read stale bytes cached=0 (0xAA 0) after-invalidate=0`, `verify on another machine: ... start lba <a>, sectors <n>`, `USBWT: PASS`, the `note:` line on coherency, `USBWT: done, halting`. **Write the seed down from the photo.** Photograph the whole block several times (at least four sharp photos). A `PASS` here is **not** the proof: reading back through the same controller can hide an error.

No SYNCHRONIZE CACHE command is sent: **wait at least one minute after `done, halting` before the power off** [hypothesis: the stick's own volatile cache].

**6.3 The proof, on another machine.** **Power off fully** (the bypass stays set until power off [hypothesis]), unplug the stick only then, move it to the writing Mac (Ignore, never Initialize) and run (read-only, `O_RDONLY`):
```sh
python3 -I tools/usb-install/verify-write-test.py check /dev/rdisk<N> --device-read-only --snapshot "$WATARI_DATA/usb-g5/g5a-run1-snapshot.json" --seed <the seed of the photo> --expect-sha <the expected sha256 of the photo> --sectors <the sectors of the photo>
```
Pass: `PASS: region equals the pattern, everything outside it is unchanged` (exit 0), in **three runs in total** (the first, then two repeats, each after a full power cycle and with a new snapshot) [G5-TEST-STRATEGY G5a-2, G5a-3]. A repeat on the same stick finds the previous run's pattern: the new seed, the firmware's precheck and the verifier (a region byte-identical to the snapshot is a FAIL) keep a write that stored nothing from passing, so rewriting the stick between runs is optional. A `MISMATCH` line names the first bad byte and its variant (clean or dirty). Result lines to record: verdict, both SHA-256, the stale counts, the Mac's output, DART `ERROR` pre/post.

**Abort (G5a):** a guard line other than approved; `USBWT: FAIL` or `USBWT: REFUSED`; DART `ERROR` set; checksum differs; SoC reset; a layer `FATAL`, `LAYER CRC BAD`, permission fault or `unhandled guest data abort`; the screen frozen. Photograph, **power off at once** (hold about 10 s), no retry today, no G5b [verified: G5-PRD gate table]. A mismatch means: the stick is not trusted, repeat G3 reads (G3 first, as `m3a-day6.md` 4b) before anything else.

## 7. G5b: first boot of Windows from the USB disk -- blocked until U-30, U-31, U-1 (bring-up + xHCI registration; the U-34 stack is done), U-39, U-40, U-41
Prerequisites: **G5a passed** (R5-5: no G5b before the write direction is proven); G4 passed; the bench image boots from USB (U-30) with no keyboard and no pointer (A4); the guard cases pass on bench B (U-39); the SSDT values `_CID` and `_CCA` come from measurement, not from the bench defaults (G5-ARCHITECTURE 2.3); the Windows disk is written as in section 5 (**a new disposable disk**, its image checked with `--check` before). Marco's separate go.

| # | Step | Expected | Abort |
|---|---|---|---|
| 1 | D0 preview as in section 6, then Marco's go, the jump with `wel2.hold=1` (Marco types it) | Windows starts; the panel holds at the first restart | bugcheck: **photograph the code**; `LAYER CRC BAD`; DART `ERROR`; no progress on the panel or the disk LED for **15 minutes** (R5-13); SoC reset |
| 2 | Let first boot run unattended (answer file, autologon); one Windows restart | lock screen or desktop; at most 2 restarts | as above |
| 3 | After the held restart: **unplug and replug the disk before** the host re-push (R5-10: VBUS may not return) | the disk is found again | disk not found: replug once, then stop |
| 4 | Re-push by hand with the same payload; then, only if Marco says so, once with `--repeat N` (N from 1 to 5, needs `--usb dma --gate G5` and rung D2; each push after the first needs m1n1 back on the proxy: a manual power cycle, [hypothesis: not exercised on a real device]) | same installation boots to the desktop | disk not found twice; a payload that differs between pushes is refused by the loader before sending [verified: README] |
| 5 | 30-minute soak with a file copy in Windows | no error | any corruption, a disk that disappears |
| 6 | Power off; take the disk to the bench; `chkdsk` on a **copy**, or in the bench VM | clean | anything else: record, do not repair on the original |

Photograph every screen (bugcheck codes, lock screen, the panel at the hold). The answers to record: did it reach the desktop; the VBUS question (step 3); the soak.
**Abort and next action (G5b):** hold the power button; take the disk to the bench and inspect **a copy**; **change one thing per attempt** [verified: G5-PRD]. A foreign disk ever approved, a checksum mismatch at G5a, or two unexplained SoC resets stop the whole G5 line [verified: G5-RISKS 6].

## 8. Abort rules (summary, all steps)
- **Wrong or extra disk on the M1 side, or a guard approval of a disk Marco did not intend:** power off at once, unplug, do not boot, record model and size (R5-2); the G5 line stops until Marco decides.
- **Time limit for G5a:** 15 minutes without progress on the panel (as G5b); then photograph and power off. **If m1n1 or the proxy is lost mid-run** (no reply, device gone): do not retry the loader; photograph the panel, power off (about 10 s), boot macOS once, G1 again before anything else.
- Stop at the first failed item. Any hang, reset, `FATAL`, `LAYER CRC BAD`, DART `ERROR`, guard line other than approved, or freeze: photograph, power off (about 10 s), no retry the same day, G1 again before anything else.
- `NOT HALTED` on a stop line, or the screen frozen while a disk is attached: **power off at once**, do not wait for the reset (stray DMA, R5-6).
- Nothing on the day may download or install; no command that erases or writes a disk is run by an agent.
- Unplanned: the loader exits 2 (a refusal) is a finding, not an obstacle. Do not work around it (no hand-written `wel2.usb*` token, no edited manifest, no other layer).

## 9. Commands in this file and the option each relies on
| Command | Option or behaviour relied on | Source |
|---|---|---|
| `tools/build-edk2-m1.sh --usbboot` | flag `--usbboot`; manifest `usbboot=1` | `tools/build-edk2-m1.sh` |
| `WATARI_M1_USBBOOT_OK=1 tools/m3a/build-m1-payload.sh <dir>` with `WATARI_M1_EFI=<file>` | guard variable, firmware path variable, positional DIR | `build-m1-payload.sh` |
| `make-scratch-image.py --full --out <file>` | `--full`, `--out` (no `/dev`, no existing file) | `--help` |
| `make-scratch-image.py --check <file>` | `--check`, exit 0 only for `DiskApproved` | `--help`, source |
| `diskutil list external physical`, `diskutil info /dev/disk<N>` | read-only | macOS `diskutil` |
| `write-image.py <image> /dev/rdisk<N>` | positional `image`, `target`; no `--write` = dry run | `--help`, source |
| `watari-load.py --rung D2 --edk2 <fd> --fb band --usb dma --gate G5 --usb-ctl 1 --dry-run --args wel2.hold=1` | `--usb dma`, `--gate G5`, `--usb-ctl`, `--dry-run`, `--args` | `--help`, README |
| `watari-load.py --rung D0 ... --m1n1 <dir>` | D0 = preview, never jumps | `--help` |
| `tools/build-edk2-m1.sh --usbboot --usbwrite`, `WATARI_M1_USBWRITE_OK=1` | write-test build and bundler guard | `tools/build-edk2-m1.sh`, `build-m1-payload.sh` |
| `verify-write-test.py snapshot/check ... --device-read-only` | opens the node `O_RDONLY`; writes only the snapshot file | the tool, `test_verify_write_test.py` (files only; **never run on a real device**: the raw-device size handling is **[hypothesis]**) |
| `watari-load.py ... --allow-usb-write` | required with a `usbwrite=1` firmware | `--help`, `test_usb_load.py` |
| `shasum -a 256 -c SHA256SUMS`, `grep` of the manifest | macOS tools | |

Prose only (Marco types): `diskutil unmountDisk`, `diskutil eject`, `write-image.py ... --write`, the D2 `--go` jump, `--repeat N`, any blanking.

## 10. End of day
Collect and zip as in `m3a-day6.md` section 6 (photos, `work/photos-manifest.txt`, the loader console logs without `prepared-fdt.dtb`, hashes of bundle, layer, firmware, image and stick, every power cycle with its time); store on Marco's Mac under `$WATARI_DATA/hw-photos/` and `hw-results/`; never commit photos or images. Any `rm` is run by hand. Diary `docs/sessions/`, `docs/STATUS.md`, new failures in `docs/FAILURES.md`, token counter, branch and PR (never push to `main`).
